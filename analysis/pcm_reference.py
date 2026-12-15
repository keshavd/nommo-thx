#!/usr/bin/env python3
"""Create PCM probes and compare recordings from the same THX configuration."""

import argparse
import array
import hashlib
import json
import math
from pathlib import Path
import struct
import sys


RATE = 48000
FLOAT_SUBTYPE = bytes.fromhex("0300000000001000800000aa00389b71")
LAYOUTS = {2: 0x3, 6: 0x3F, 8: 0x63F}


def load_profile(path):
    with path.open("rb") as stream:
        payload = stream.read()
    profile = json.loads(payload)
    if not isinstance(profile, dict):
        raise ValueError("expected a THX configuration object")
    name = profile.get("deviceName")
    if not isinstance(name, str) or not name or profile.get("THXSignalFlowSchemaVersion") != 2:
        raise ValueError("expected a named THX signal-flow schema 2 configuration")
    for name_of_section in ("SpeakerPath", "HeadphonePath"):
        if not isinstance(profile.get(name_of_section), dict):
            raise ValueError(f"missing section {name_of_section}")
    return {"device_name": name, "schema": 2, "sha256": hashlib.sha256(payload).hexdigest()}


def write_wav(path, samples, channels):
    if sys.byteorder != "little":
        samples = samples[:]
        samples.byteswap()
    fmt = struct.pack("<HHIIHHHHI", 0xFFFE, channels, RATE, RATE * channels * 4,
                      channels * 4, 32, 22, 32, LAYOUTS[channels]) + FLOAT_SUBTYPE
    payload = samples.tobytes()
    with path.open("xb") as stream:
        stream.write(b"RIFF" + struct.pack("<I", 32 + len(fmt) + len(payload)) + b"WAVE")
        stream.write(b"fmt " + struct.pack("<I", len(fmt)) + fmt)
        stream.write(b"fact" + struct.pack("<II", 4, len(samples) // channels))
        stream.write(b"data" + struct.pack("<I", len(payload)) + payload)


def read_wav(path):
    payload = path.read_bytes()
    if len(payload) < 12 or payload[:4] != b"RIFF" or payload[8:12] != b"WAVE":
        raise ValueError(f"{path}: expected little-endian RIFF WAVE")
    end = struct.unpack_from("<I", payload, 4)[0] + 8
    if end != len(payload):
        raise ValueError(f"{path}: RIFF length differs from the file length")
    offset = 12
    fmt = data = None
    while offset + 8 <= end:
        tag, length = struct.unpack_from("<4sI", payload, offset)
        start = offset + 8
        stop = start + length
        offset = stop + (length & 1)
        if offset > end:
            raise ValueError(f"{path}: truncated WAV chunk")
        if tag == b"fmt ":
            fmt = payload[start:stop]
        elif tag == b"data":
            data = memoryview(payload)[start:stop]
    if offset != end or fmt is None or len(fmt) < 16 or data is None:
        raise ValueError(f"{path}: missing WAV format or sample data")
    kind, channels, rate, bytes_per_second, stride, bits = struct.unpack_from("<HHIIHH", fmt)
    mask = LAYOUTS.get(channels, 0) if channels == 2 else 0
    if kind == 0xFFFE and len(fmt) >= 40:
        extension_size, valid_bits, mask = struct.unpack_from("<HHI", fmt, 16)
        if extension_size >= 22 and valid_bits == 32 and fmt[24:40] == FLOAT_SUBTYPE:
            kind = 3
    if (kind != 3 or channels not in LAYOUTS or rate != RATE or bits != 32 or stride != 4 * channels
            or bytes_per_second != rate * stride or not len(data) or len(data) % stride):
        raise ValueError(f"{path}: expected nonempty {RATE} Hz IEEE float32 PCM with whole frames")
    samples = array.array("f")
    samples.frombytes(data)
    if sys.byteorder != "little":
        samples.byteswap()
    if not all(map(math.isfinite, samples)):
        raise ValueError(f"{path}: nonfinite sample")
    return channels, mask, samples


def make_probes(destination, channels):
    destination.mkdir(parents=True, exist_ok=False)
    silence = array.array("f", [0.0]) * (RATE * channels)
    write_wav(destination / "silence.wav", silence, channels)

    samples = silence * (channels + 1)
    for channel in range(channels):
        frame = RATE // 2 + channel * RATE
        samples[frame * channels + channel] = 0.25
    write_wav(destination / "channel-impulses.wav", samples, channels)

    # Separate signed levels and a quiet interval expose gain and state changes.
    samples = silence * 3
    seed = 0x6BC1
    for frame in range(2 * RATE):
        gain = 0.20 if frame < RATE // 2 else 0.0 if frame < RATE else 0.05
        for channel in range(channels):
            seed = (1664525 * seed + 1013904223) & 0xFFFFFFFF
            samples[frame * channels + channel] = gain * (2 * (seed >> 16) / 65535 - 1)
    write_wav(destination / "level-and-state.wav", samples, channels)


def compare(reference_path, candidate_path, absolute_limit, rms_limit):
    channels, mask, reference = read_wav(reference_path)
    other_channels, other_mask, candidate = read_wav(candidate_path)
    if (channels, mask, len(reference)) != (other_channels, other_mask, len(candidate)):
        raise ValueError("sample format, channel mask, and frame count must match the reference")
    frames = len(reference) // channels
    comparisons = []
    for channel in range(channels):
        peak = squares = 0.0
        first = None
        for frame, sample in enumerate(range(channel, len(reference), channels)):
            error = abs(reference[sample] - candidate[sample])
            peak = max(peak, error)
            squares += error * error
            if first is None and error > absolute_limit:
                first = frame
        rms = math.sqrt(squares / frames)
        comparisons.append({"channel": channel, "peak_error": peak, "rms_error": rms,
                            "first_over_absolute_limit": first,
                            "within_limits": first is None and rms <= rms_limit})
    return {"frames": frames, "sample_rate": RATE, "channel_mask": hex(mask),
            "channels": comparisons, "within_limits": all(row["within_limits"] for row in comparisons)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    fixtures = commands.add_parser("fixtures", help="write unprocessed 48 kHz test inputs")
    fixtures.add_argument("profile", type=Path)
    fixtures.add_argument("directory", type=Path)
    fixtures.add_argument("--channels", type=int, choices=LAYOUTS, default=8)
    comparison = commands.add_parser("compare", help="compare two rendered WAV files without realignment")
    comparison.add_argument("profile", type=Path)
    comparison.add_argument("reference", type=Path)
    comparison.add_argument("candidate", type=Path)
    comparison.add_argument("--absolute", type=float, required=True)
    comparison.add_argument("--rms", type=float, required=True)
    args = parser.parse_args()
    try:
        profile = load_profile(args.profile)
        if args.command == "fixtures":
            make_probes(args.directory, args.channels)
            (args.directory / "manifest.json").write_text(json.dumps(
                {"profile": profile, "sample_rate": RATE, "channels": args.channels,
                 "channel_mask": hex(LAYOUTS[args.channels])}, indent=2) + "\n", encoding="utf-8")
        else:
            if not all(math.isfinite(limit) and limit >= 0 for limit in (args.absolute, args.rms)):
                raise ValueError("comparison limits must be nonnegative and finite")
            result = compare(args.reference, args.candidate, args.absolute, args.rms)
            print(json.dumps({"profile": profile, **result}, indent=2))
            return 0 if result["within_limits"] else 2
    except (OSError, ValueError) as exc:
        parser.exit(1, f"{exc}\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())

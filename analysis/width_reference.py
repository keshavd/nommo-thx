#!/usr/bin/env python3
"""Render THX speaker modes 13–15 using native C++ and locally sourced THX tuning."""

import argparse
import array
import hashlib
import json
import math
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

import pefile

from pcm_reference import LAYOUTS, RATE, load_profile, read_wav, write_wav
from windows_reference import DLL_SHA256


PHASE_BANKS = (0x5307C0, 0x530850)


def normalize(section):
    if len(section) != 6 or not all(map(math.isfinite, section)) or not section[3]:
        raise ValueError("invalid second-order section coefficients")
    b0, b1, b2, a0, a1, a2 = section
    return (b0 / a0, b1 / a0, b2 / a0, 1.0, a1 / a0, a2 / a0)


def width_tuning(dll, profile, mode):
    raw = dll.read_bytes()
    if hashlib.sha256(raw).hexdigest() != DLL_SHA256:
        raise ValueError("unexpected render DLL digest for the phase bank offsets")
    load_profile(profile)
    signal_flow = json.loads(profile.read_bytes())
    settings = signal_flow["WidthExpansion"]
    low = settings["lpf"]["coeffsPerBiQuad"]
    high = settings["hpf"]["coeffsPerBiQuad"]
    if settings["fs"] != RATE or len(low) != 2 or len(high) != 2:
        raise ValueError("mode 13 expects two low-pass and two high-pass sections at 48 kHz")
    image = pefile.PE(data=raw)
    phase = [struct.unpack("<6d", image.get_data(bank + section * 48, 48))
             for section in range(3) for bank in PHASE_BANKS]
    magnitude = 10 ** (settings["attenuationdB"] / 20)
    if not math.isfinite(magnitude):
        raise ValueError("invalid width expansion attenuation")
    tuning = struct.pack("<d", magnitude) + b"".join(
        struct.pack("<6d", *normalize(section)) for section in low + high + phase)
    if mode != 13:
        version = 11 if mode == 14 else 9
        crosstalk = signal_flow[f"crosstalkV{version}"]
        stages = crosstalk["filter1"]["coeffsPerBiQuad"]
        delay = math.floor(crosstalk["delaySeconds"] * crosstalk["fs"] + 0.5)
        if crosstalk["fs"] != RATE or not 1 <= delay <= RATE or len(stages) > 32:
            raise ValueError("invalid crosstalk tuning for 48 kHz")
        tuning += struct.pack("<IfII", version, crosstalk["attenuationdB"], delay, len(stages))
        tuning += b"".join(struct.pack("<6d", *normalize(section)) for section in stages)
    return tuning


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("native_probe", "dll", "profile", "input", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--block", type=int, default=512)
    parser.add_argument("--mode", type=int, choices=(13, 14, 15), default=13)
    parser.add_argument("--tuning-output", type=Path, help="save prepared tuning for a local native host")
    args = parser.parse_args()
    if sys.byteorder != "little":
        parser.error("the mode 13 probe protocol requires a little-endian host")
    try:
        if not 1 <= args.block <= 16384:
            raise ValueError("block length is outside the probe's buffer limits")
        channels, mask, samples = read_wav(args.input)
        if (channels, mask) != (2, LAYOUTS[2]):
            raise ValueError("mode 13 requires standard stereo PCM")
        if args.output.exists():
            raise ValueError("the output file already exists")
        if args.tuning_output and (args.tuning_output.exists() or args.tuning_output.resolve() == args.output.resolve()):
            raise ValueError("the tuning output needs a distinct, unused path")
        tuning = width_tuning(args.dll, args.profile, args.mode)
        with tempfile.TemporaryDirectory(prefix="thx-mode13-") as temp:
            settings, raw_input, raw_output = (Path(temp) / name for name in ("tuning", "input", "output"))
            settings.write_bytes(tuning)
            raw_input.write_bytes(samples.tobytes())
            subprocess.run([args.native_probe.resolve(), settings, raw_input, raw_output,
                            str(args.block), str(args.mode)], check=True)
            output = array.array("f")
            output.frombytes(raw_output.read_bytes())
            if len(samples) != len(output) or not all(map(math.isfinite, output)):
                raise ValueError("native output contains unexpected samples")
            write_wav(args.output, output, 2)
        if args.tuning_output:
            with args.tuning_output.open("xb") as output_file:
                output_file.write(tuning)
    except (OSError, ValueError, KeyError, OverflowError, subprocess.SubprocessError) as error:
        parser.exit(1, f"{error}\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())

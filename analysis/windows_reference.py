#!/usr/bin/env python3
"""Run the original x64 DLL offline with a Windows reference executable."""

import argparse
import array
import hashlib
import math
from pathlib import Path
import subprocess
import sys
import tempfile

from pcm_reference import LAYOUTS, load_profile, read_wav, write_wav


DLL_SHA256 = "b99004edb03da489749f684c108825644cf7f06d9660312df2a3129838f13856"
LAYOUT_TO_CICP = {
    (2, LAYOUTS[2]): (2, (0, 1)),
    (6, LAYOUTS[6]): (6, (0, 1, 2, 3, 4, 5)),
    (6, 0x60F): (6, (0, 1, 2, 3, 4, 5)),
    (8, LAYOUTS[8]): (12, (0, 1, 2, 3, 6, 7, 4, 5)),
}


def read_cicp_wav(path):
    channels, mask, samples = read_wav(path)
    layout = LAYOUT_TO_CICP.get((channels, mask))
    if layout is None:
        raise ValueError("expected stereo PCM or supported 5.1/7.1 PCM")
    cicp, order = layout
    if order != tuple(range(channels)):
        cicp_samples = array.array("f", [0.0]) * len(samples)
        for index, source in enumerate(order):
            cicp_samples[index::channels] = samples[source::channels]
        samples = cicp_samples
    return channels, cicp, samples


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runner", type=Path, help="compiled Win64 reference executable")
    parser.add_argument("dll", type=Path)
    parser.add_argument("profile", type=Path)
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--mode", type=int, choices=(11, 13, 14, 15), default=13)
    parser.add_argument("--block", type=int, default=512)
    parser.add_argument("--quaternion", type=float, nargs=4, metavar=("X", "Y", "Z", "W"),
                        help="mode 11 head rotation in the engine's JPL quaternion argument order")
    parser.add_argument("--pose-block", type=int, default=0, help="zero-based block for the rotation")
    parser.add_argument("--wine", help="Wine executable or launcher on the host, with a Z: root mapping")
    args = parser.parse_args()
    if not args.wine and sys.platform != "win32":
        parser.error("supply --wine to run the x64 reference outside Windows")
    if sys.byteorder != "little":
        parser.error("the reference protocol requires little-endian PCM")
    try:
        if not 1 <= args.block <= 16384:
            raise ValueError("block length is outside the reference runner's buffer limits")
        if args.quaternion is not None:
            norm = math.hypot(*args.quaternion)
            if args.mode != 11 or not math.isclose(norm, 1.0, rel_tol=1e-6):
                raise ValueError("head rotation requires mode 11 and a unit quaternion")
        elif args.pose_block:
            raise ValueError("pose block requires a quaternion")
        if hashlib.sha256(args.dll.read_bytes()).hexdigest() != DLL_SHA256:
            raise ValueError("unknown render DLL digest for the version-specific Win64 call sites")
        load_profile(args.profile)
        if args.profile.name.lower() != "thx_spatial.conf.json":
            raise ValueError("the original engine looks for thx_spatial.conf.json in the supplied directory")
        channels, cicp, samples = read_cicp_wav(args.input)
        if channels != 2 and args.mode != 11:
            raise ValueError("expected stereo PCM or supported 5.1/7.1 PCM for mode 11")
        if not 0 <= args.pose_block < (len(samples) // channels + args.block - 1) // args.block:
            raise ValueError("pose block must occur within the source PCM")
        if args.output.exists():
            raise ValueError("the output file already exists")

        def windows_path(path):
            resolved = str(path.resolve())
            return "Z:" + resolved.replace("/", "\\") if args.wine and sys.platform != "win32" else resolved

        with tempfile.TemporaryDirectory(prefix="thx-spatial-reference-") as temp:
            raw_input, raw_output = (Path(temp) / name for name in ("input.raw", "output.raw"))
            raw_input.write_bytes(samples.tobytes())
            command = ([args.wine] if args.wine else []) + [str(args.runner.resolve())]
            command += [windows_path(path) for path in (args.dll, args.profile.parent, raw_input, raw_output)]
            command += [str(args.mode), str(args.block), str(cicp)]
            if args.quaternion is not None:
                command += [str(args.pose_block), *(str(component) for component in args.quaternion)]
            subprocess.run(command, check=True)
            data = raw_output.read_bytes()
            if len(data) != len(samples) // channels * 2 * samples.itemsize:
                raise ValueError("the reference executable produced an unexpected sample count")
            result = array.array("f")
            result.frombytes(data)
            if not all(map(math.isfinite, result)):
                raise ValueError("the original engine produced a nonfinite sample")
            write_wav(args.output, result, 2)
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        parser.exit(1, f"{error}\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())

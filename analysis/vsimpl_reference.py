#!/usr/bin/env python3
"""Render the native cached mode 11 path with locally prepared THX assets."""

import argparse
import array
import math
from pathlib import Path
import subprocess
import sys
import tempfile

from pcm_reference import write_wav
from windows_reference import read_cicp_wav


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("native_probe", type=Path)
    parser.add_argument("assets", type=Path, help="directory containing directions.bin, filters.bin, and the room cache")
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--quaternion", type=float, nargs=4, metavar=("X", "Y", "Z", "W"))
    parser.add_argument("--pose-block", type=int, default=0)
    args = parser.parse_args()
    if sys.byteorder != "little":
        parser.error("the cached mode 11 probe requires a little-endian host")

    try:
        channels, cicp, samples = read_cicp_wav(args.input)
        frames = len(samples) // channels
        if not 0 <= args.pose_block < (frames + 511) // 512:
            raise ValueError("pose block must occur within the source PCM")
        if args.quaternion is not None:
            if not math.isclose(math.hypot(*args.quaternion), 1.0, rel_tol=1e-6):
                raise ValueError("head rotation requires a unit quaternion")
        elif args.pose_block:
            raise ValueError("pose block requires a quaternion")
        if args.output.exists():
            raise ValueError("the output file already exists")

        with tempfile.TemporaryDirectory(prefix="thx-vsimpl-") as temp:
            source, result = (Path(temp) / name for name in ("input.raw", "output.raw"))
            source.write_bytes(samples.tobytes())
            command = [args.native_probe.resolve(), "--render", args.assets / "directions.bin",
                       args.assets / "filters.bin", args.assets / f"room-{cicp}.bin", str(cicp), source, result]
            if args.quaternion is not None:
                command += [str(args.pose_block), *(str(value) for value in args.quaternion)]
            subprocess.run(command, check=True)
            output = array.array("f")
            output.frombytes(result.read_bytes())
            if len(output) != 2 * frames or not all(map(math.isfinite, output)):
                raise ValueError("native output contains unexpected samples")
            write_wav(args.output, output, 2)
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        parser.exit(1, f"{error}\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())

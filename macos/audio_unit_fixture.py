"""Build artificial assets for the Audio Unit lifecycle and channel routing test."""

import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def make_assets(path):
    dimensions = struct.pack("<3I", 836, 256, 6)
    geometry = memoryview(bytes(360 * 180 * 6 * 2 + 836 * 8 * 2 + 4))
    with (path / "directions.bin").open("wb") as stream:
        stream.write(dimensions)
        stream.write(geometry)
    taps = struct.pack("<f", .5) + bytes(255 * 4) + struct.pack("<f", -.25) + bytes(255 * 4)
    with (path / "filters.bin").open("wb") as stream:
        stream.write(dimensions)
        stream.write((taps + bytes(2048 * 4)) * 836)
    for channels, cicp in ((2, 2), (6, 6), (8, 12)):
        header = struct.pack("<8s6I2f", b"THXROOM1", 512, 48000, cicp, channels, 1, 1, 1.0, 1.0)
        emitters = b"".join(struct.pack("<4f", float(index + 1) / 8, 1, 0, 0) for index in range(channels))
        (path / f"room-{cicp}.bin").write_bytes(header + emitters + bytes(4 + 2048 * 4))


def main():
    executable, bundle = map(lambda value: Path(value).resolve(), sys.argv[1:])
    with tempfile.TemporaryDirectory(prefix="nommo-au-test-") as folder:
        assets = Path(folder) / "Library/Application Support/Nommo THX"
        assets.mkdir(parents=True)
        make_assets(assets)
        subprocess.run([executable, bundle], env={**os.environ, "HOME": folder}, check=True)


if __name__ == "__main__":
    main()

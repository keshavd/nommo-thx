#!/usr/bin/env python3
"""Inventory the embedded THX v3.2.6.0 HRTF container header."""

import argparse
import hashlib
import json
from pathlib import Path
import struct

import pefile

from windows_reference import DLL_SHA256


ASSET_RVA = 0x61C9E0
ASSET_SIZE_RVA = 0x5310D0


def inspect(path):
    raw = path.read_bytes()
    if hashlib.sha256(raw).hexdigest() != DLL_SHA256:
        raise ValueError("unexpected DLL digest for the HRTF container RVAs")
    image = pefile.PE(data=raw)
    size, = struct.unpack("<I", image.get_data(ASSET_SIZE_RVA, 4))
    asset = image.get_data(ASSET_RVA, size)
    if len(asset) != size or len(asset) < 64 or asset[:8] != b"TFBCwdz1":
        raise ValueError("invalid embedded HRTF container header")
    count, = struct.unpack_from("<I", asset, 8)
    header_size = 64 + count * 16
    if not 1 <= count <= 16 or header_size > size:
        raise ValueError("invalid embedded HRTF container directory")

    payloads = []
    for i in range(count):
        rate, offset, bytes_ = struct.unpack_from("<3I", asset, 64 + i * 16)
        if not rate or not bytes_ or not header_size <= offset <= size - bytes_:
            raise ValueError("invalid embedded HRTF section bounds")
        payloads.append({"sample_rate_hz": rate, "offset": offset, "bytes": bytes_})
    return {"container": "TFBCwdz1", "rva": hex(ASSET_RVA), "bytes": size,
            "payloads": payloads}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dll", type=Path)
    args = parser.parse_args()
    try:
        print(json.dumps(inspect(args.dll), indent=2))
    except (OSError, ValueError, pefile.PEFormatError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()

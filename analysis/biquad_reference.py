#!/usr/bin/env python3
"""Compare an identified second-order section in v3.2.6.0 against native C++."""

import argparse
import hashlib
import json
from pathlib import Path
import random
import struct
import subprocess
import sys

import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_64
from unicorn.x86_const import (UC_X86_REG_RCX, UC_X86_REG_RSP, UC_X86_REG_XMM0,
                               UC_X86_REG_XMM1)

from pcm_reference import load_profile


DLL_SHA256 = "b99004edb03da489749f684c108825644cf7f06d9660312df2a3129838f13856"
SECTION_RVA = 0x3BA8E0
WORKSPACE = 0x20000000
RETURN = WORKSPACE + 0xFF0
STACK = WORKSPACE + 0x1F00
STATE = WORKSPACE + 0x80


class OriginalSection:
    def __init__(self, image, base, coefficients):
        self.cpu = Uc(UC_ARCH_X86, UC_MODE_64)
        self.cpu.mem_map(base, (len(image) + 4095) & ~4095)
        self.cpu.mem_write(base, image)
        self.cpu.mem_map(WORKSPACE, 0x2000)
        self.cpu.mem_write(WORKSPACE, struct.pack("<3Q", WORKSPACE + 0x20, WORKSPACE + 0x40, STATE))
        self.cpu.mem_write(WORKSPACE + 0x20, struct.pack("<3d", *coefficients[:3]))
        self.cpu.mem_write(WORKSPACE + 0x40, struct.pack("<3d", *coefficients[3:]))
        self.cpu.mem_write(STACK, struct.pack("<Q", RETURN))
        self.entry = base + SECTION_RVA

    def process(self, value):
        self.cpu.reg_write(UC_X86_REG_RCX, WORKSPACE)
        self.cpu.reg_write(UC_X86_REG_RSP, STACK)
        self.cpu.reg_write(UC_X86_REG_XMM1, struct.unpack("<Q", struct.pack("<d", value))[0])
        self.cpu.emu_start(self.entry, RETURN, count=64)
        output = self.cpu.reg_read(UC_X86_REG_XMM0) & ((1 << 64) - 1)
        return struct.pack("<Q", output), self.cpu.mem_read(STATE + 8, 16)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dll", type=Path)
    parser.add_argument("profile", type=Path)
    parser.add_argument("native_probe", type=Path)
    args = parser.parse_args()
    if sys.byteorder != "little":
        parser.error("the probe protocol requires a little-endian machine")
    binary = args.dll.read_bytes()
    if hashlib.sha256(binary).hexdigest() != DLL_SHA256:
        parser.error("unexpected library digest for this function RVA")
    metadata = load_profile(args.profile)
    profile = json.loads(args.profile.read_bytes())
    image = pefile.PE(data=binary)
    mapped = image.get_memory_mapped_image()
    base = image.OPTIONAL_HEADER.ImageBase
    eligible = [row for stage, filters in (("WidthExpansion", ("lpf", "hpf")),
                ("crosstalkV9", ("filter1", "filter2")), ("crosstalkV11", ("filter1", "filter2")))
                for name in filters for row in profile[stage][name]["coeffsPerBiQuad"]]
    if not eligible or any(len(row) != 6 or row[3] != 1 for row in eligible):
        parser.error("expected normalized [b0,b1,b2,a0,a1,a2] sections")
    rng = random.Random(6246)
    frames = [(0.0, 0.0), (0.25, -0.125)] + [(0.0, 0.0)] * 254
    frames += [(rng.uniform(-0.5, 0.5), rng.uniform(-0.5, 0.5)) for _ in range(768)]

    for index, left_coefficients in enumerate(eligible):
        right_coefficients = eligible[(index + 3) % len(eligible)]
        lanes = [OriginalSection(mapped, base, row) for row in (left_coefficients, right_coefficients)]
        coeff_bytes = struct.pack("<12d", *left_coefficients, *right_coefficients)
        inputs = b"".join(struct.pack("<2d", *frame) for frame in frames)
        native = subprocess.run([args.native_probe.resolve()], input=coeff_bytes + inputs,
                                stdout=subprocess.PIPE, check=True).stdout
        if len(native) != len(frames) * 48:
            raise ValueError("unexpected length from native probe")
        for frame_index, (left, right) in enumerate(frames):
            left_output, left_state = lanes[0].process(left)
            right_output, right_state = lanes[1].process(right)
            expected = left_output + right_output + left_state + right_state
            start = frame_index * 48
            if expected != native[start:start + 48]:
                raise ValueError(f"section pair {index}, frame {frame_index}: output or state differs")
    print(json.dumps({"profile": metadata, "rva": hex(SECTION_RVA), "pairs": len(eligible),
                      "frames_per_pair": len(frames), "bit_exact_output_and_state": True}, indent=2))


if __name__ == "__main__":
    main()

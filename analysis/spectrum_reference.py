#!/usr/bin/env python3
"""Compare the original VSImpl2019 complex accumulation kernel with native C++."""

import argparse
import hashlib
from pathlib import Path
import random
import struct
import subprocess

import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_64
from unicorn.x86_const import (UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RCX,
                               UC_X86_REG_RDX, UC_X86_REG_RIP, UC_X86_REG_RSP)

from windows_reference import DLL_SHA256


KERNEL_RVA = 0x24B930
WORKSPACE = 0x20000000
RETURN = WORKSPACE + 0x800
STACK = WORKSPACE + 0x1008
INPUT = WORKSPACE + 0x2000


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dll", type=Path)
    parser.add_argument("native_probe", type=Path)
    args = parser.parse_args()
    raw = args.dll.read_bytes()
    if hashlib.sha256(raw).hexdigest() != DLL_SHA256:
        parser.error("unexpected library digest for the VSImpl2019 kernel RVA")
    pe = pefile.PE(data=raw)
    image = pe.get_memory_mapped_image()
    base = pe.OPTIONAL_HEADER.ImageBase
    cpu = Uc(UC_ARCH_X86, UC_MODE_64)
    cpu.mem_map(base, (len(image) + 4095) & ~4095)
    cpu.mem_write(base, image)
    cpu.mem_map(WORKSPACE, 0x10000)
    cpu.mem_write(STACK, struct.pack("<Q", RETURN))
    rng = random.Random(2019)
    tests = 0
    for bins in (4, 16, 64, 256, 512, 1024):
        for case in range(5):
            if case == 0:
                values = [0.0, -0.0, 1.0, -1.0] * (bins // 2 * 3)
            else:
                values = [rng.uniform(-8, 8) * 2 ** (-case * 9) for _ in range(bins * 6)]
            arrays = struct.pack(f"<{bins * 6}f", *values)
            signal, filter_, accumulator = (INPUT + bins * 8 * i + case * 4 for i in range(3))
            cpu.mem_write(signal, arrays)
            for reg, value in ((UC_X86_REG_RCX, signal), (UC_X86_REG_RDX, filter_),
                               (UC_X86_REG_R8, accumulator), (UC_X86_REG_R9, bins),
                               (UC_X86_REG_RSP, STACK)):
                cpu.reg_write(reg, value)
            cpu.emu_start(base + KERNEL_RVA, RETURN, count=bins * 24 + 100)
            if cpu.reg_read(UC_X86_REG_RIP) != RETURN:
                raise ValueError("the original spectrum kernel did not return")
            expected = cpu.mem_read(accumulator, bins * 8)
            native = subprocess.run([args.native_probe.resolve()], input=struct.pack("<I", bins) + arrays,
                                    stdout=subprocess.PIPE, check=True).stdout
            if native != expected:
                raise ValueError(f"complex product mismatch at {bins} bins, case {case}")
            tests += 1
    print(f"{tests} cases matched original RVA {KERNEL_RVA:#x} bit for bit")


if __name__ == "__main__":
    main()

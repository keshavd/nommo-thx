#!/usr/bin/env python3
"""Prepare local mode 11 assets with the licensed original THX engine."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

from pcm_reference import load_profile
from windows_reference import DLL_SHA256


PROFILE_SHA256 = "dca31bfc186acef508fd1776eafb596dcbed8c33ea80f76f8711ec6fa69730e6"


def prepare(runner, dll, profile, output, wine):
    if hashlib.sha256(dll.read_bytes()).hexdigest() != DLL_SHA256:
        raise ValueError("expected the original THX v3.2.6.0 catalog DLL")
    metadata = load_profile(profile)
    if profile.name.lower() != "thx_spatial.conf.json" or metadata["sha256"] != PROFILE_SHA256:
        raise ValueError("expected the catalog generic THX profile named thx_spatial.conf.json")
    if output.exists():
        raise ValueError(f"output directory already exists: {output}")
    output.parent.mkdir(parents=True, exist_ok=True)
    prefix = ([wine] if wine else []) + [str(runner.resolve())]

    def native_path(path):
        resolved = str(path.resolve())
        return "Z:" + resolved.replace("/", "\\") if wine and sys.platform != "win32" else resolved

    with tempfile.TemporaryDirectory(prefix="nommo-thx-", dir=output.parent) as temporary:
        working = Path(temporary)
        destination = working / "prepared"
        destination.mkdir()
        invocation = prefix + [native_path(dll), native_path(profile.parent)]
        subprocess.run(invocation + [native_path(destination / "directions.bin"),
                       native_path(destination / "filters.bin"), native_path(working / "direct.bin")], check=True)
        for layout in (2, 6, 12):
            subprocess.run(invocation + [native_path(destination / f"room-{layout}.bin"), str(layout)], check=True)
        files = {path.name: hashlib.sha256(path.read_bytes()).hexdigest() for path in sorted(destination.glob("*.bin"))}
        (destination / "provenance.json").write_text(
            json.dumps({"profile": metadata, "dll_sha256": DLL_SHA256, "assets": files}, indent=2) + "\n",
            encoding="utf-8")
        destination.rename(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runner", type=Path, help="compiled x64 thx_windows_hrtf_reference.exe")
    parser.add_argument("dll", type=Path)
    parser.add_argument("profile", type=Path)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--wine")
    args = parser.parse_args()
    if sys.platform != "win32" and not args.wine:
        parser.error("use Windows or supply --wine for local asset preparation")
    try:
        prepare(args.runner, args.dll, args.profile, args.destination, args.wine)
    except (OSError, ValueError, subprocess.SubprocessError) as issue:
        parser.exit(1, f"{issue}\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""Inventory Windows PE metadata without loading or executing the binaries."""

import argparse
import hashlib
import json
from pathlib import Path
from uuid import UUID

import pefile


def text(value):
    return value.decode("utf-8", errors="replace") if value else None


def inspect(path, root):
    contents = path.read_bytes()
    pe = pefile.PE(data=contents)
    result = {
        "path": path.relative_to(root).as_posix(),
        "sha256": hashlib.sha256(contents).hexdigest(),
        "bytes": len(contents),
        "machine": pefile.MACHINE_TYPE.get(pe.FILE_HEADER.Machine, hex(pe.FILE_HEADER.Machine)),
        "pe_format": {0x10B: "PE32", 0x20B: "PE32+"}.get(pe.OPTIONAL_HEADER.Magic),
        "version": {},
        "imports": {},
        "delay_imports": {},
        "exports": [],
        "exported_clsids": {},
    }
    for category, attribute in (("imports", "DIRECTORY_ENTRY_IMPORT"),
                                ("delay_imports", "DIRECTORY_ENTRY_DELAY_IMPORT")):
        for library in getattr(pe, attribute, ()):
            result[category][text(library.dll)] = [
                text(symbol.name) if symbol.name else f"ordinal {symbol.ordinal}"
                for symbol in library.imports
            ]
    for group in getattr(pe, "FileInfo", ()):
        for entry in group:
            for table in getattr(entry, "StringTable", ()):
                for name in (b"FileVersion", b"ProductVersion", b"CompanyName", b"OriginalFilename"):
                    if name in table.entries:
                        result["version"][text(name)] = text(table.entries[name])
    for symbol in getattr(getattr(pe, "DIRECTORY_ENTRY_EXPORT", None), "symbols", ()):
        name = text(symbol.name)
        result["exports"].append({
            "name": name,
            "ordinal": symbol.ordinal,
            "rva": hex(symbol.address),
            "forwarder": text(symbol.forwarder),
        })
        if name and name.startswith("CLSID_") and not symbol.forwarder:
            raw = pe.get_data(symbol.address, 16)
            if len(raw) == 16:
                result["exported_clsids"][name] = str(UUID(bytes_le=raw))
    pe.close()
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path, help="directory containing extracted vendor files")
    parser.add_argument("paths", nargs="+", help="paths relative to the root")
    args = parser.parse_args()
    try:
        result = [inspect(args.root / path, args.root) for path in args.paths]
    except (OSError, pefile.PEFormatError) as exc:
        parser.exit(1, f"{exc}\n")
    print(json.dumps(result, indent=2, sort_keys=True))


if __name__ == "__main__":
    main()

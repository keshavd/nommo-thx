#!/usr/bin/env python3
"""List every unresolved edge and imported dependency in a Ghidra trace."""

import argparse
from collections import Counter
import json
from pathlib import Path


def audit(nodes, roots):
    pending = list(roots)
    visited = set()
    unresolved = []
    imports = Counter()
    internal_edges = 0
    while pending:
        address = pending.pop()
        if address in visited:
            continue
        visited.add(address)
        for edge in nodes[address]["edges"]:
            if edge["kind"] == "function" and edge["to"] in nodes:
                pending.append(edge["to"])
                internal_edges += 1
            elif edge["kind"] == "external":
                imports[edge.get("name", edge["to"])] += 1
            else:
                unresolved.append({"function": address, **edge})
    unresolved.sort(key=lambda edge: (int(edge["site"], 16), edge.get("to", "")))
    return {"roots": roots, "functions": len(visited), "internal_edges": internal_edges,
            "import_edges": sum(imports.values()), "unresolved_edges": len(unresolved),
            "imports": dict(sorted(imports.items())), "unresolved": unresolved}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("graphs", type=Path, nargs="+")
    parser.add_argument("--root", action="append", help="limit the audit to a root RVA")
    args = parser.parse_args()
    graphs = [json.loads(path.read_text(encoding="utf-8")) for path in args.graphs]
    if len({(graph["program"], graph["image_base"], graph["language"]) for graph in graphs}) != 1:
        parser.error("trace graphs must describe the same binary")
    nodes = {node["entry"]: node for graph in graphs for node in graph["nodes"]}
    roots = args.root or list(dict.fromkeys(root for graph in graphs for root in graph["roots"]))
    for root in roots:
        if root not in nodes:
            parser.error(f"no traced function at {root}")
    print(json.dumps(audit(nodes, roots), indent=2))


if __name__ == "__main__":
    main()

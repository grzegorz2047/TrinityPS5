#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""walks.py RUN [LIMIT...]: how many values the walks from loop header phis visited, over all shaders of a run of the driver "checked"."""
import collections, pathlib, sys
rows = []
for p in pathlib.Path(sys.argv[1]).glob("*.err"):
    for line in p.read_text().splitlines():
        if " walks: " not in line:
            continue
        name, rest = line.split(" walks: ")
        first, *kinds = rest.split(" | ")
        row = {"name": name, "clears": int(first.split()[1])}
        for k in kinds:
            kind, walks, visited, cut, most, *bins = k.split()
            row[kind] = dict(walks=int(walks), visited=int(visited), cut=int(cut), most=int(most), bins={int(a): int(b) for a, b in (x.split(":") for x in bins)})
        rows.append(row)
print(f"{len(rows)} shaders with walks or clears")
for kind in ("bits", "bound"):
    have = sorted((r for r in rows if r[kind]["walks"]), key=lambda r: -r[kind]["most"])
    bins = collections.Counter()
    for r in have:
        bins.update(r[kind]["bins"])
    print(f"  {kind}: {sum(r[kind]['walks'] for r in have)} walks in {len(have)} shaders, {sum(r[kind]['visited'] for r in have)} values visited, {sum(r[kind]['cut'] for r in have)} walks that needed a set")
    print("    walks of less than 2^i values:", ", ".join(f"{i}: {n}" for i, n in sorted(bins.items())))
    for limit in map(int, sys.argv[2:] or (256, 512, 1024, 2048, 4096, 8192)):
        print(f"    longest walk above {limit}: {sum(r[kind]['most'] > limit for r in have)} shaders")
    for r in have[:12]:
        print(f"    {r['name']}: longest {r[kind]['most']}, {r[kind]['walks']} walks, {r[kind]['visited']} values, table emptied {r['clears']} times")

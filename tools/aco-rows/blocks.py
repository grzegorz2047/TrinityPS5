#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""blocks.py OUT GPU PREFIX: which block is the largest in a compile, before and after the patch."""
import pathlib, re, statistics, subprocess, sys

out, gpu = pathlib.Path(sys.argv[1]), sys.argv[2]
skip = re.compile(r"malloc|calloc|realloc|operator new|allocat|std::|ralloc|resize|grow|monotonic|__gnu|^\?\?")


def read(variant):
    text = (out / "out" / f"{sys.argv[3]}_{variant}" / f"{gpu}.err").read_text(errors="replace")
    rows = [(m[0], int(m[1]), int(m[2]), m[3].split()) for m in re.findall(r"^meter (\S+) peak (\d+) block (\d+)((?: [0-9a-f]+)*)$", text, re.M)]
    pcs = sorted({pc for r in rows for pc in r[3]})
    names = {}
    if pcs:
        lines = subprocess.run(["addr2line", "-Cfe", out / f"{variant}.so", *pcs], capture_output=True, text=True, check=True).stdout.splitlines()
        names = dict(zip(pcs, lines[::2]))
    shaders = {}
    for name, peak, size, stack in rows:
        path = [re.sub(r"\(.*", "", names[pc].replace("(anonymous namespace)::", "")) for pc in stack]
        owner = " < ".join([f for f in path if not skip.search(f)][:3]) or "?"
        shaders.setdefault(name, (peak, []))[1].append((size, owner))
    return {n: (p, sorted(b, reverse=True)) for n, (p, b) in shaders.items()}


old, new = read("base"), read("new")
both = sorted(set(old) & set(new), key=lambda n: old[n][0])
if not both:
    sys.exit("no measurements")
print(f"  {len(both)} pipelines with a block of 256 KiB or more. Peak, new / old: median "
      f"{statistics.median(new[n][0] / old[n][0] for n in both):.2f}, least {min(new[n][0] / old[n][0] for n in both):.2f}, most {max(new[n][0] / old[n][0] for n in both):.2f}")
for n in both[-6:] + both[:-6][::-max(1, len(both) // 6)]:
    for word, (peak, blocks) in (("old", old[n]), ("new", new[n])):
        print(f"  {n:22} {word} peak {peak / 2**20:7.1f} MiB  largest: " + ", ".join(f"{s / 2**20:.2f} {o}" for s, o in blocks))

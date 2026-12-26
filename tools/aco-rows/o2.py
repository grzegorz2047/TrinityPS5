#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""o2.py DIR: compare the files of several runs, byte for byte, and say in which part they differ."""
import collections, pathlib, struct, sys
sys.path.insert(0, str(pathlib.Path(__file__).parent))
from cachefile import parse, spans

root, bad = pathlib.Path(sys.argv[1]), 0
PAD = range(644, 648)  # the end of struct radv_shader_binary, after total_size


def is_shader(d):
    # total_size, the last member, is the size of the whole object
    return len(d) > 672 and struct.unpack_from("<I", d, 640)[0] == len(d)


for gpu in ("gfx1013", "navi10", "navi21", "navi31", "vega10", "polaris10"):
    for a, b in (("b1", "b2"), ("b1", "b3"), ("n1", "n2"), ("b1", "n1"), ("b2", "n2"), ("b3", "n3")):
        files = sorted(p.name for p in (root / a / gpu).iterdir())
        assert files == sorted(p.name for p in (root / b / gpu).iterdir())
        differ, where, other, shaders, examples = 0, collections.Counter(), 0, 0, []
        for f in files:
            pa, pb = root / a / gpu / f, root / b / gpu / f
            (ha, oa), (hb, ob) = parse(pa), parse(pb)
            differ += pa.read_bytes() != pb.read_bytes()
            da, db = {(k, key): d for k, key, d in oa}, {(k, key): d for k, key, d in ob}
            if ha != hb or da.keys() != db.keys():
                other += 1; examples.append(f"{f}: header or keys"); continue
            if [o[1] for o in oa] != [o[1] for o in ob]:
                where["order"] += 1
            for k in da:
                x, y = da[k], db[k]
                shaders += is_shader(x)
                if x == y:
                    continue
                s = spans(x, y)
                if is_shader(x) and len(x) == len(y) and all(lo in PAD and hi in PAD for lo, hi in s):
                    where["padding"] += 1
                    if len(examples) < 2:
                        examples.append(f"{f}: {x[644:648].hex()} | {y[644:648].hex()}")
                else:
                    other += 1; examples.append(f"{f}: sizes {len(x)} {len(y)} at {s[:4]}")
        bad += other
        print(f"{gpu:9} {a} {b}: {differ:3} of {len(files)} files differ; {shaders} shaders, only padding {where['padding']}, order {where['order']}, ANYTHING ELSE {other}  {examples[:3] if other else examples[:1]}")
sys.exit(bool(bad))

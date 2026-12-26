#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""pm4.py PLAIN SPLIT: the state of the GPU at every draw and dispatch, from the words of the submissions.
Each submission starts from nothing, as on the PS5. Say where the split run differs from the plain one."""
import collections, struct, sys

SET = {0x68: ("config", 0x8000), 0x69: ("ctx", 0x28000), 0x76: ("sh", 0xB000), 0x79: ("uconfig", 0x30000),
       0x7A: ("uconfig", 0x30000), 0x9B: ("sh", 0xB000)}
WORK = {0x15: "dispatch", 0x16: "dispatch_ind", 0x24: "draw_ind", 0x25: "draw_index_ind", 0x27: "draw_index_2", 0x2C: "draw_ind_multi",
        0x2D: "draw_auto", 0x35: "draw_index_offset_2", 0x38: "draw_index_ind_multi"}
KEEP = {0x20: "predication", 0x26: "index_base", 0x13: "index_size", 0x2F: "instances", 0x2A: "index_type"}


def run(path):
    d = open(path, "rb").read(); at = 0; preds = []; work = []; parts = 0; other = collections.Counter()
    while at < len(d):
        n, = struct.unpack_from("<I", d, at); w = struct.unpack_from(f"<{n}I", d, at + 4); at += 4 + 4 * n
        points = {}
        while True:
            v, *m = struct.unpack_from("<5I", d, at); at += 20
            if not v: break
            points[v] = ("points to", *map(hex, m))
        parts += 1; st = {}; i = 0
        while i < n:
            h = w[i]; t = h >> 30
            if t == 2 or h == 0xFFFF1000:
                i += 1; continue
            assert t == 3, (parts, i, hex(h))
            op, c = h >> 8 & 0xFF, (h >> 16 & 0x3FFF) + 1; body = w[i + 1:i + 1 + c]; i += 1 + c
            if op in SET:
                kind, base = SET[op]
                for k, v in enumerate(body[1:]):
                    st[kind, base + 4 * ((body[0] & 0xFFFF) + k)] = points.get(v, v) if kind == "sh" else v
            elif op == 0x11:
                st["base", body[0]] = body[1:]
            elif op == 0x20 and body[1] | body[2]:
                # The place differs; its number in the order of appearance must not.
                if body[1:] not in preds: preds.append(body[1:])
                st["predication", 0] = body[0], "predicate", preds.index(body[1:])
            elif op in KEEP:
                st[KEEP[op], 0] = body
            elif op == 0x9F:  # LOAD_CONTEXT_REG_INDEX: from memory
                st["ctx", 0x28000 + 4 * (body[2] & 0xFFFF)] = ("load", body[0], body[1], body[3], "predicated" if h & 1 else "always")
            elif op == 0x51:  # CONTEXT_REG_RMW
                k = ("ctx", 0x28000 + 4 * body[0]); st[k] = (st.get(k, 0) & ~body[1] | body[2] & body[1]) if isinstance(st.get(k, 0), int) else ("rmw", *body)
            elif op in WORK:
                dis = op in (0x15, 0x16)
                seen = {k: v for k, v in st.items() if (k[0] == "sh" and k[1] >= 0xB800) == dis or k[0] not in ("sh",) and not dis or k[0] == "predication"}
                if dis:
                    seen = {k: v for k, v in seen.items() if k[0] in ("sh", "predication", "base")}
                work.append((WORK[op], h & 1, h >> 1 & 1, body, seen, parts))
            else:
                other[hex(op)] += 1
    return work, parts, other


def main():
    (a, pa, oa), (b, pb, ob) = run(sys.argv[1]), run(sys.argv[2])
    verbose = "-v" in sys.argv
    print(f"plain: {len(a)} draws and dispatches in {pa} submission(s); split: {len(b)} in {pb}")
    bad = 0
    if [x[0] for x in a] != [x[0] for x in b]:
        print("DIFFERENT WORK"); return 1
    changed, missing, extra = collections.Counter(), collections.defaultdict(list), collections.Counter()
    for n, (x, y) in enumerate(zip(a, b)):
        if x[1:4] != y[1:4]:
            bad += 1; print("DIFFERENT PACKET", n, x[:4], y[:4])
        for k, v in x[4].items():
            if k not in y[4]: missing[k].append((n, v))
            elif y[4][k] != v:
                # A clear color or depth that the split run loads back from the image instead.
                w = y[4][k]; bad += not (k[0] == "ctx" and isinstance(v, int) and isinstance(w, tuple) and w[0] == "load" and w[-1] == "always")
                changed[k, v if not isinstance(v, int) else hex(v), y[4][k] if not isinstance(y[4][k], int) else hex(y[4][k])] += 1
        for k in y[4]:
            if k not in x[4]: extra[k] += 1
        px, py = x[4].get(("predication", 0)), y[4].get(("predication", 0))
        if x[1] and px != py:
            bad += 1; print("PREDICATE LOST", n, x[0], px, py)
    f = lambda k: f"{k[0]}:{k[1]:#x}" if isinstance(k[1], int) else str(k)
    print("changed values:", len(changed)); [print("  ", f(k), v, "->", w, "x", c) for (k, v, w), c in list(changed.items())[:40]]
    print("not set after a split:", len(missing)); [print("  ", f(k), "at", [m[0] for m in v][:12], "values", sorted({hex(m[1]) if isinstance(m[1], int) else str(m[1]) for m in v})[:4]) for k, v in sorted(missing.items(), key=str)[:60]]
    # What earlier work left behind and no later packet sets again would be reset on the console.
    bad += len(missing)
    print("set only in the split run:", [f(k) for k in extra][:20])
    if verbose: print(oa, ob)
    return bool(bad)


sys.exit(main())

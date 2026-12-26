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


# The user data of each stage of shaders, and where the number of them in use is.
USER = {0xB030: 0xB02C, 0xB130: 0xB12C, 0xB230: 0xB22C, 0xB430: 0xB42C, 0xB900: 0xB84C}


def user_data(reg):
    """The register that counts the user data of the stage reg belongs to, and which one reg is."""
    return next(((rsrc2, (reg - at) // 4) for at, rsrc2 in USER.items() if at <= reg < at + 128), None)


def used(k, st, op, body):
    """Whether the draw or dispatch op reads k at all, by the state st of the plain run. In doubt it does."""
    get = lambda kind, reg, none=0: v if isinstance(v := st.get((kind, reg), none), int) else none
    kind, reg = k
    if kind == "index_type": return "index" in op
    if kind in ("index_base", "index_size"): return "index" in op and op != "draw_index_2"  # which holds both itself
    if kind == "base": return "ind_" in op + "_"  # the place of the arguments
    if kind == "instances": return "ind_" not in op + "_"
    stages = get("ctx", 0x28B54); ngg = stages >> 13 & 1
    if kind == "sh":
        # The first vertex and instance, which an indirect draw takes from its arguments and writes itself.
        if op.startswith("draw") and "ind_" in op + "_" and (reg - 0xB000) // 4 in (body[1] & 0xFFFF, body[2] & 0xFFFF): return False
        if u := user_data(reg):
            rsrc2 = get("sh", u[0], -1)
            if rsrc2 >= 0 and u[1] >= (rsrc2 >> 1 & 31 | (rsrc2 >> 27 & 1) << 5 if u[0] != 0xB84C else rsrc2 >> 1 & 31): return False
        if 0xB100 <= reg < 0xB200: return bool(stages >> 6 & 3) and not ngg  # VS without NGG
        if 0xB200 <= reg < 0xB400: return bool(ngg or stages >> 3 & 7)  # GS and ES
        if 0xB400 <= reg < 0xB600: return bool(stages & 7)  # HS and LS
    if kind == "ctx":
        if reg == 0x2840C: return "index" in op and get("uconfig", 0x3092C, 1) & 1 == 1  # primitive restart
        if 0x28644 <= reg < 0x286C4:  # the inputs of the pixel shader
            n = get("ctx", 0x286D8, 32); return (reg - 0x28644) // 4 < (n & 63) + (n >> 9 & 31)
        # Where the depth and stencil target is and how large, with neither of the two on (no format).
        if reg in (0x28008, 0x28014, 0x2801C, 0x28028, 0x2802C, 0x2803C, 0x28ABC, *range(0x28048, 0x28058, 4), *range(0x28068, 0x2807C, 4)):
            return get("ctx", 0x28040, 1) & 3 != 0 or get("ctx", 0x28044, 1) & 1 != 0
        if reg in (0x28708, 0x287FC, 0x28B4C): return bool(ngg)
        if reg in (0x28A44, 0x28B90): return bool(ngg or stages >> 5 & 1)
        if reg == 0x28A40: return not ngg
        if 0x28AD0 <= reg < 0x28B10: return get("ctx", 0x28B94) & 15 != 0  # transform feedback
    return True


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
                    st[kind, base + 4 * ((body[0] & 0xFFFF) + k)] = points.get(v, v) if kind == "sh" and user_data(base + 4 * ((body[0] & 0xFFFF) + k)) else v
            elif op == 0x11:
                st["base", body[0]] = body[1:]
            elif op == 0x20 and body[1] | body[2]:
                # The place differs; its number in the order of appearance must not.
                if body[1:] not in preds: preds.append(body[1:])
                st["predication", 0] = body[0], "predicate", preds.index(body[1:])
            elif op in KEEP:
                st[KEEP[op], 0] = body
                if op == 0x20: del st["predication", 0]  # no predicate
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


def same():
    """pm4.py --same OLD NEW: two drivers that did not split. Their places in memory may differ."""
    (a, pa, _), (b, pb, _) = run(sys.argv[2]), run(sys.argv[3]); moved = collections.Counter(); bad = [x[0] for x in a] != [x[0] for x in b]
    # Bases of color and depth targets, in units of 256 bytes.
    base256 = {0x28014, *range(0x28048, 0x28078, 4)} | {r + 0x3C * i for i in range(8) for r in (0x28C60, 0x28C7C, 0x28C84, 0x28C94)}
    def eq(v, w, unit=4096):
        if isinstance(v, str) and v[:2] == "0x": v, w = int(v, 16), int(w, 16)
        if isinstance(v, tuple) and isinstance(w, tuple): return len(v) == len(w) and all([eq(p, q) for p, q in zip(v, w)])
        if v == w: return True
        if not isinstance(v, int) or not isinstance(w, int): return False
        moved[w - v & 0xFFFFFFFF] += 1; return (w - v) % unit == 0
    for n, (x, y) in enumerate(zip(a, b)):
        for k in x[4].keys() | y[4].keys():
            if k not in x[4] or k not in y[4] or not eq(x[4][k], y[4][k], 16 if k[0] == "ctx" and k[1] in base256 else 4096):
                bad += 1; print("  differs at", n, x[0], k, x[4].get(k), y[4].get(k))
    size = [sum(struct.unpack_from("<I", open(p, "rb").read(4))) for p in sys.argv[2:4]]
    print(f"{len(a)} draws and dispatches, {bad} differences, words of the first submission {size}, moved by {[hex(m) for m in moved]}")
    return bool(bad or len(moved) > 12)


def main():
    (a, pa, oa), (b, pb, ob) = run(sys.argv[1]), run(sys.argv[2])
    verbose = "-v" in sys.argv
    print(f"plain: {len(a)} draws and dispatches in {pa} submission(s); split: {len(b)} in {pb}")
    bad = 0
    if [x[0] for x in a] != [x[0] for x in b]:
        print("DIFFERENT WORK"); return 1
    changed, missing, extra, unread = collections.Counter(), collections.defaultdict(list), collections.Counter(), collections.Counter()
    for n, (x, y) in enumerate(zip(a, b)):
        if x[1:4] != y[1:4]:
            bad += 1; print("DIFFERENT PACKET", n, x[:4], y[:4])
        for k, v in x[4].items():
            if k not in y[4] and not used(k, x[4], x[0], x[3]): unread[k] += 1
            elif k not in y[4]: missing[k].append((n, v))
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
    print("left over from earlier work and not read by the draw:", len(unread), "registers,", sum(unread.values()), "times")
    # What the draw reads and no packet of its own submission sets would be at its reset value on the console.
    bad += len(missing)
    print("set only in the split run:", [f(k) for k in extra][:20])
    if verbose: print(oa, ob)
    return bool(bad)


sys.exit(same() if sys.argv[1] == "--same" else main())

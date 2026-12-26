#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""compare.py WORK A B [--expect-difference|--expect-one|--information]: compare the results of two drivers for the picked shaders."""
import collections, pathlib, statistics, struct, sys
sys.path.insert(0, str(pathlib.Path(__file__).parent.parent / "aco-rows"))
from cachefile import parse, spans

SIZE_AT, PAD = 640, 644  # struct radv_shader_binary: total_size, then four unused bytes


def clean(d):
    """A shader binary without its unused bytes; None if it is none."""
    if len(d) > 672 and struct.unpack_from("<I", d, SIZE_AT)[0] == len(d):
        return d[:PAD] + bytes(4) + d[PAD + 4:]
    return None


def pieces(path):
    """(name, bytes) of all in a file; the binaries cleaned."""
    raw = path.read_bytes()
    if path.name.endswith(".comp.bin"):
        header, objects = parse(path)
        yield "header", header
        for i, (kind, key, data) in enumerate(sorted(objects)):
            yield f"key {i}", bytes(key)
            c = clean(data)
            yield (f"code {i}", c) if c else (f"object {i}", data)
        return
    # A shader object: id, metadata, then for each binary a 1, its hash (32 bytes), its size, itself.
    at, rest, i = 0, bytearray(), 0
    while at < len(raw):
        if at + 37 * 4 < len(raw) and struct.unpack_from("<I", raw, at)[0] == 1:
            size = struct.unpack_from("<I", raw, at + 36)[0]
            c = clean(raw[at + 40:at + 40 + size]) if at + 40 + size <= len(raw) else None
            if c:
                yield f"code {i}", c
                i, at = i + 1, at + 40 + size
                rest += b"+"
                continue
        rest += raw[at:at + 4]
        at += 4
    yield "rest", bytes(rest)


def results(work, run):
    out = {}
    for p in (work / run).glob("*.log"):
        for line in p.read_text().splitlines():
            n, how, *more = line.split()
            out[n] = (how, more)
    return out


def main():
    work, a, b = pathlib.Path(sys.argv[1]), sys.argv[2], sys.argv[3]
    ra, rb = results(work, a), results(work, b)
    names = (work / "picked").read_text().split()
    count, bad, kinds, codes, padding, size = collections.Counter(), [], set(), 0, 0, 0
    for n in names:
        ha, hb = ra.get(n, ("missing", [])), rb.get(n, ("missing", []))
        if ha[0] != "ok" or hb[0] != "ok":
            same = ha[0] == hb[0] and ha[1] == hb[1] and ha[0] != "missing"
            count[f"{ha[0]} {ha[1][0]} in both" if same else "MISSING" if "missing" in (ha[0], hb[0]) else "FAILS IN ONE"] += 1
            if not same:
                bad.append(f"{n}: {ha} {hb}")
            continue
        fa, fb = work / a / f"{n}.bin", work / b / f"{n}.bin"
        pa, pb = list(pieces(fa)), list(pieces(fb))
        found = sum(k.startswith("code") for k, _ in pa)
        if not found:
            count["NO CODE FOUND"] += 1; bad.append(f"{n}: no machine code in the result")
            continue
        codes += found
        size += sum(len(d) for k, d in pa if k.startswith("code"))
        if pa == pb:
            count["same"] += 1
            padding += fa.read_bytes() != fb.read_bytes()
        else:
            count["DIFFERENT"] += 1
            kinds.add(n.rsplit(".", 1)[1] == "comp")
            what = [k for k, _ in pa] != [k for k, _ in pb] and "other parts" or "; ".join(
                f"{k}: {len(x)} and {len(y)} bytes, {len(spans(x, y))} places, first {spans(x, y)[:3]}" for (k, x), (_, y) in zip(pa, pb) if x != y)
            bad.append(f"{n}: {what}")
    print(f"{a} and {b}: {len(names)} shaders;", ", ".join(f"{k} {v}" for k, v in sorted(count.items())),
          f"; {codes} binaries, {size} bytes; {padding} with only the unused bytes different")
    both = [n for n in names if ra.get(n, ("",))[0] == "ok" == rb.get(n, ("",))[0]]
    if both:
        for i, what, unit in ((0, "time", 1000), (1, "heap", 1 << 20)):
            x, y = [[float(r[n][1][i]) / unit for n in both] for r in (ra, rb)]
            r = sorted(q / p for p, q in zip(x, y) if p > (0.02 if i == 0 else 1))
            print(f"  {what}: sum {sum(x):.1f} and {sum(y):.1f}, largest {max(x):.2f} and {max(y):.2f} {'s' if i == 0 else 'MiB'}"
                  + (f"; second / first: median {statistics.median(r):.3f}, {r[0]:.3f} to {r[-1]:.3f} ({len(r)} shaders)" if r else ""))
        stages = collections.Counter(n.rsplit(".", 1)[1] for n in both)
        print("  compiled:", ", ".join(f"{v} {k}" for k, v in sorted(stages.items())))
    for line in bad[:12]:
        print("   ", line[:400])
    if "--information" in sys.argv:
        return 0
    enough = count["same"] >= 0.95 * len(names)
    if not enough and not any(a.startswith("--expect") for a in sys.argv):
        print("  TOO FEW COMPARED")
    wrong = bool(bad) or not enough
    expected = 2 if "--expect-difference" in sys.argv else 1 if "--expect-one" in sys.argv else 0
    if expected:
        # 2: in both kinds of files, for they are read in two ways.
        wrong = len(kinds) < expected
        print("  NOT NOTICED" if wrong else "  noticed")
    return wrong


sys.exit(main())

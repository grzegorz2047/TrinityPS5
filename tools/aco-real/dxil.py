#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""dxil.py extract OUT DIR...: write each DXIL container in the files of DIR to OUT, equal ones once.
dxil.py pick DXIL SPV COUNT EXTRA: choose COUNT shaders over all sizes, the EXTRA largest and the EXTRA with
the most blocks; prints their names. SPV holds the translations."""
import collections, hashlib, os, pathlib, struct, sys

STAGES = {0: "frag", 1: "vert", 5: "comp"}  # the kinds of DXIL that GFX1013 has as they are


def containers(raw):
    at = raw.find(b"DXBC")
    while at >= 0:
        if len(raw) >= at + 32:
            size, parts = struct.unpack_from("<II", raw, at + 24)
            if 32 + 4 * parts <= size <= len(raw) - at and parts < 64:
                yield raw[at:at + size]
                at += size - 4
        at = raw.find(b"DXBC", at + 4)


def stage(c):
    for i in range(struct.unpack_from("<I", c, 28)[0]):
        at = struct.unpack_from("<I", c, 32 + 4 * i)[0]
        if c[at:at + 4] == b"DXIL":
            return struct.unpack_from("<I", c, at + 8)[0] >> 16
    return None


def extract(out, folders):
    # Of several versions of one shader (the same name up to the stage) the newest file counts.
    newest = {}
    files = 0
    for folder in folders:
        for where, _, names in os.walk(folder):
            for n in names:
                p = os.path.join(where, n)
                parts = n.rsplit(".", 1)[0].split("_")
                key = tuple(parts[:2]) if len(parts) > 2 and len(parts[0]) == 16 else p
                t = os.path.getmtime(p)
                files += 1
                if key not in newest or t > newest[key][0]:
                    newest[key] = (t, p)
    out = pathlib.Path(out)
    out.mkdir(parents=True, exist_ok=True)
    count = collections.Counter()
    for _, p in newest.values():
        for c in containers(pathlib.Path(p).read_bytes()):
            kind = STAGES.get(stage(c))
            if not kind:
                count["another stage"] += 1
                continue
            f = out / f"{hashlib.sha256(c).hexdigest()[:16]}.{kind}"
            count["twice" if f.exists() else kind] += 1
            f.write_bytes(c)
    print(f"{files} files, {len(newest)} shaders by name;", ", ".join(f"{k}: {n}" for k, n in sorted(count.items())))


def labels(path):
    words = memoryview(path.read_bytes()).cast("I")
    at, n = 5, 0
    while at < len(words):
        n += words[at] & 0xffff == 248
        at += max(words[at] >> 16, 1)
    return n


def pick(dxil, spv, count, extra):
    size = {p.name: p.stat().st_size for p in pathlib.Path(dxil).iterdir()}
    names = sorted((p.name[:-4] for p in pathlib.Path(spv).glob("*.spv")), key=lambda n: (size[n], n))
    blocks = {n: labels(pathlib.Path(spv) / f"{n}.spv") for n in names}
    chosen = set(names[-extra:]) | set(sorted(names, key=lambda n: (blocks[n], n))[-extra:])
    count = min(count, len(names))
    chosen |= {names[i * (len(names) - 1) // max(count - 1, 1)] for i in range(count)}
    for n in sorted(chosen):
        print(n)
    print(f"picked {len(chosen)} of {len(names)}; DXIL {size[names[0]]} to {size[names[-1]]} bytes, "
          f"blocks up to {max(blocks.values())}", file=sys.stderr)


if __name__ == "__main__":
    if sys.argv[1] == "extract":
        extract(sys.argv[2], sys.argv[3:])
    else:
        pick(sys.argv[2], sys.argv[3], int(sys.argv[4]), int(sys.argv[5]))

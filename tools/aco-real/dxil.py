#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""dxil.py extract OUT DIR...: write each DXIL container in the files of DIR to OUT, equal ones once.
dxil.py translate KIT DXIL WORK JOBS [NAMES]: translate the shaders into WORK/spv. Without the file NAMES all of them,
one after the other, and only the number of blocks of each is kept (WORK/blocks): all at once would fill the memory.
dxil.py pick DXIL WORK COUNT EXTRA [NAME...]: choose COUNT shaders over all sizes, the EXTRA largest, the EXTRA with the
most blocks, and those named; prints their names."""
import collections, concurrent.futures, hashlib, os, pathlib, struct, subprocess, sys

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


# As vkd3d-proton does for this driver, as far as the tool has it.
OPTIONS = """--bindless --ssbo-uav --ssbo-srv --ssbo-rtas --uav-counter-force-ssbo --enable-shader-demote
--enable-shader-i8-dot --typed-uav-read-without-format --min-precision-native-16bit""".split()
LABEL = struct.pack("<I", 2 << 16 | 248)


def translate(kit, dxil, work, jobs, names=None):
    kit, dxil, work = map(pathlib.Path, (kit, dxil, work))
    (work / "spv").mkdir(exist_ok=True)
    todo = pathlib.Path(names).read_text().split() if names else sorted(p.name for p in dxil.iterdir())
    import resource
    most = 2 << 30

    def one(n):
        out = work / "spv" / f"{n}.spv"
        try:
            r = subprocess.run([kit / "dxil-spirv", dxil / n, "--output", out, *OPTIONS], timeout=300, stdout=subprocess.DEVNULL,
                               stderr=subprocess.PIPE, env={**os.environ, "LD_LIBRARY_PATH": str(kit / "lib")},
                               preexec_fn=lambda: resource.setrlimit(resource.RLIMIT_DATA, (most, most)))
            why = r.stderr.decode(errors="replace").strip()[:200].replace("\n", " ") if r.returncode else ""
            ok = r.returncode == 0 and out.stat().st_size > 20
        except subprocess.TimeoutExpired:
            ok, why, r = False, "too slow", None
        if not ok:
            out.unlink(missing_ok=True)
            return n, None, f"{r.returncode if r else 'time'} {why}"
        blocks = out.read_bytes().count(LABEL)
        if not names:
            out.unlink()
        return n, blocks, ""

    with concurrent.futures.ThreadPoolExecutor(int(jobs)) as pool:
        done = list(pool.map(one, todo))
    lost = [(n, why) for n, blocks, why in done if blocks is None]
    if not names:
        (work / "blocks").write_text("".join(f"{n} {b}\n" for n, b, _ in done if b is not None))
        (work / "untranslated").write_text("".join(f"{n} {why}\n" for n, why in lost))
    kinds = collections.Counter(why for _, why in lost)
    print(f"translated {len(done) - len(lost)} of {len(done)}; not translated {len(lost)}, the largest of them has "
          f"{max(((dxil / n).stat().st_size for n, _ in lost), default=0)} bytes")
    for why, count in kinds.most_common(4):
        print(f"  {count}: {why}")
    return len(lost) == len(done) or bool(names and lost)


def pick(dxil, work, count, extra, *named):
    size = {p.name: p.stat().st_size for p in pathlib.Path(dxil).iterdir()}
    blocks = {n: int(b) for n, b in (line.split() for line in (pathlib.Path(work) / "blocks").read_text().splitlines())}
    names = sorted(blocks, key=lambda n: (size[n], n))
    assert not set(named) - set(names), "a named shader is not there"
    chosen = set(names[-extra:]) | set(sorted(names, key=lambda n: (blocks[n], n))[-extra:]) | set(named)
    count = min(count, len(names))
    chosen |= {names[i * (len(names) - 1) // max(count - 1, 1)] for i in range(count)}
    for n in sorted(chosen):
        print(n)
    print(f"picked {len(chosen)} of {len(names)}; DXIL {size[names[0]]} to {size[names[-1]]} bytes, "
          f"blocks up to {max(blocks.values())}", file=sys.stderr)


if __name__ == "__main__":
    if sys.argv[1] == "extract":
        extract(sys.argv[2], sys.argv[3:])
    elif sys.argv[1] == "translate":
        sys.exit(translate(*sys.argv[2:]))
    else:
        pick(sys.argv[2], sys.argv[3], int(sys.argv[4]), int(sys.argv[5]), *sys.argv[6:])

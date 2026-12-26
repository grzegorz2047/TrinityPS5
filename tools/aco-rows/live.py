#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""live.py apply MESA NAME...: experiments on the memory of ACO's live sets. live.py table OUT."""
import collections, pathlib, re, subprocess, sys

EDITS = {
    # insert() takes the other set by value. The copy lands in the memory of that set, which for
    # live-in sets is kept to the end of the compile.
    "ref": [("aco_util.h", "bool insert(const IDSet other)", "bool insert(const IDSet& other)")],
    # Buffers stop doubling at 4 MiB.
    "cap": [("aco_util.h", """      size_t total_size = buffer->data_size + sizeof(Buffer);
      do {
         total_size *= 2;
      } while (total_size - sizeof(Buffer) < size);
      Buffer* next = buffer;""", """      size_t total_size = MIN2((buffer->data_size + sizeof(Buffer)) * 2, (size_t)4 << 20);
      while (total_size - sizeof(Buffer) < size)
         total_size *= 2;
      Buffer* next = buffer;""")],
    # Nothing reads the live sets after register allocation, except for debug output before this.
    "early": [("aco_interface.cpp", "   validate(program.get());\n\n   /* Optimization */\n   if (!options->optimisations_disabled && !(debug_flags & DEBUG_NO_OPT)) {\n      optimize_postRA",
               "   validate(program.get());\n\n   program->live.live_in.clear();\n   program->live.memory.release();\n\n   /* Optimization */\n   if (!options->optimisations_disabled && !(debug_flags & DEBUG_NO_OPT)) {\n      optimize_postRA")],
}
if sys.argv[1] == "apply":
    for name in sys.argv[3:]:
        for file, old, new in EDITS[name]:
            p = pathlib.Path(sys.argv[2]) / "src/amd/compiler" / file
            t = p.read_text()
            assert t.count(old) == 1, (name, t.count(old))
            p.write_text(t.replace(old, new))
    sys.exit()

out = pathlib.Path(sys.argv[2])
skip = re.compile(r"alloc|std::|operator|_Rb|^\?\?|set_rehash|grow|resize")


def names(so, pcs):
    r = subprocess.run(["addr2line", "-Cfe", so, *pcs], capture_output=True, text=True, check=True).stdout.splitlines()[::2] if pcs else []
    return [re.sub(r"\(.*", "", n.replace("(anonymous namespace)::", "")) for n in r]


variants = ["base", "new", "ref", "cap", "early", "all"]
data = collections.defaultdict(dict)
for v in variants:
    text = "".join(p.read_text(errors="replace") for p in (out / "m").glob(f"{v}.*.err"))
    for name, peak, block, pcs in re.findall(r"^meter (\S+) peak (\d+) block (\d+)(.*)$", text, re.M):
        e = data[name].setdefault(v, [int(peak), [], "", None])
        e[1].append((int(block), pcs.split()))
    for name, pcs in re.findall(r"^atpeak (\S+)(.*)$", text, re.M):
        if v in data[name]:
            data[name][v][2] = pcs.split()
    for p in (out / "t").glob(f"{v}.*.err"):
        for name, ms in re.findall(r"^time (\S+) ([\d.]+)$", p.read_text(), re.M):
            if v in data[name]:
                e = data[name][v]; e[3] = min(e[3] or 1e9, float(ms))
for name in sorted(data, key=lambda n: data[n]["new"][0], reverse=True)[:9]:
    print(name)
    for v in variants:
        peak, blocks, at, ms = data[name][v]
        size, pcs = max(blocks)
        own = lambda pcs: " < ".join([n for n in names(out / f"{v}.so", pcs) if not skip.search(n)][:2])
        print(f"  {v:6} peak {peak / 2**20:6.1f} MiB ({100 * peak / data[name]['new'][0]:3.0f} % of new)  time {ms or 0:8.0f} ms  largest {size / 2**20:6.2f} MiB {own(pcs)}; peak in {own(at)}")
for v in variants:
    r = sorted(e[v][0] / e["new"][0] for e in data.values() if v in e and "new" in e)
    t = [sum(e[x][3] or 0 for e in data.values() if x in e) for x in (v, "new")]
    print(f"{v:6} peak against new: median {r[len(r) // 2]:.2f}, {r[0]:.2f} to {r[-1]:.2f} ({len(r)} shaders); time {t[0] / t[1]:.3f}")

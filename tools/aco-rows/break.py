#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""break.py NEW.cpp DIR writes the variants of run.sh: one that counts, six with one fault each, and one
that fills each array with nonsense first (old_nonsense: the same for DIR/base.cpp).
break.py --table LOG sums up what the counting one wrote."""
import pathlib, re, sys

if sys.argv[1] == "--table":
    rows = sorted({tuple(map(int, m)) for m in re.findall(r"arrays (\d+) blocks (\d+)", pathlib.Path(sys.argv[2]).read_text(errors="replace"))}, key=lambda r: r[::-1])
    if not rows:
        sys.exit("no counts")
    low = 0
    for high in (10, 100, 300, 1000, 3000, 10**9):
        part = [r for r in rows if low < r[1] <= high]
        if part:
            a, b = max(part)[0], max(r[1] for r in part)
            print(f"  up to {b:5} blocks: at most {a:4} arrays at once, {a * 4:5} KiB in place of up to {b * 4:6} KiB ({len(part)} sizes)")
        low = high
    sys.exit()

text, out = pathlib.Path(sys.argv[1]).read_text(), pathlib.Path(sys.argv[2])


def write(name, old, new):
    assert text.count(old) == 1, (name, text.count(old))
    (out / f"{name}.cpp").write_text(text.replace(old, new))


write("rows", "   Idx_array& regs(unsigned block_index)\n", """   ~pr_opt_ctx()
   {
      size_t arrays = free_arrays.size();
      for (auto& a : instr_idx_by_regs)
         arrays += a != nullptr;
      fprintf(stderr, "arrays %zu blocks %zu\\n", arrays, instr_idx_by_regs.size());
   }

   Idx_array& regs(unsigned block_index)
""")
# "Written later in this block" for all registers: wrong wherever it is not replaced before a read.
fill = "std::fill({0}.begin(), {0}.end(), Idx{{block->index, 1u << 30}});\n\n"
start = "      if (block->linear_preds.empty()) {\n"
write("nonsense", start, "      " + fill.format("regs(block->index)") + start)
new, text = text, (out / "base.cpp").read_text()
write("old_nonsense", start, "      " + fill.format("instr_idx_by_regs[block->index]") + start)
text = new
for kind in ("logical", "linear"):
    write(f"no_{kind}", f"         for (uint32_t pred : block.{kind}_preds)\n            last_reader[pred] = std::max(last_reader[pred], block.index);\n", "")
write("one_early", "last_reader[block_index] <= current_block->index)", "last_reader[block_index] <= current_block->index + 1)")
# Faults in what an array holds, not in how long it lives.
write("first_pred", "for (unsigned i = 1; i < num_preds; ++i) {\n         unsigned pred", "for (unsigned i = 1; i < 1; ++i) {\n         unsigned pred")
write("no_merge", "      /* Mark overwritten if it doesn't match with other predecessors. */\n",
      "      std::fill_n(regs(block_index).begin() + min_reg, num_regs, overwritten_untrackable);\n")
write("loop_header", "         std::fill(regs(block->index).begin(), regs(block->index).end(), overwritten_untrackable);\n",
      "         std::fill(regs(block->index).begin(), regs(block->index).end(), not_written_yet);\n")

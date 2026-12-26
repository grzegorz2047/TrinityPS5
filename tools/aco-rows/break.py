#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""break.py NEW.cpp DIR writes the variants of run.sh: one that counts, one that also keeps all
arrays as the old code did and compares each new one with them (shadow, and with faults shadow_*), six with one fault each, and one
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
# The old code next to the new one: "shadow" keeps the array of every block to the end, works out what
# a block starts with from those, as the old reset_block() did, and compares all 512 entries.
SHADOW = """   std::vector<Idx_array> shadow = std::vector<Idx_array>(program->blocks.size());
   unsigned long compared = 0;

   ~pr_opt_ctx() { fprintf(stderr, "shadow: %lu arrays of %zu blocks are the same\\n", compared, shadow.size()); }

   void shadow_check(Block* block)
   {
      Idx_array& old = shadow[block->index];
      std::fill(old.begin(), old.end(), not_written_yet);
      auto merge = [&](const Block::edge_vec& preds, unsigned min_reg, unsigned num_regs)
      {
         for (unsigned reg = min_reg; reg < min_reg + num_regs; reg++) {
            old[reg] = shadow[preds[0]][reg];
            for (uint32_t pred : preds) {
               if (old[reg] != shadow[pred][reg])
                  old[reg] = overwritten_untrackable;
            }
         }
      };
      if (!block->linear_preds.empty() && (block->kind & block_kind_loop_header)) {
         std::fill(old.begin(), old.end(), overwritten_untrackable);
      } else if (!block->linear_preds.empty()) {
         merge(block->linear_preds, 0, max_sgpr_cnt);
         merge(block->linear_preds, 251, 3);
         if (!block->logical_preds.empty())
            merge(block->logical_preds, min_vgpr, max_vgpr_cnt);
      }
      for (unsigned reg = 0; reg < old.size(); reg++) {
         if (!(old[reg] == regs(block->index)[reg])) {
            fprintf(stderr, "shadow: block %u register %u differs\\n", block->index, reg);
            abort();
         }
      }
      compared++;
   }

"""
FAULTS = {
    "shadow": [],
    "shadow_first_pred": [("for (unsigned i = 1; i < num_preds; ++i) {\n         unsigned pred", "for (unsigned i = 1; i < 1; ++i) {\n         unsigned pred")],
    "shadow_loop_header": [("         std::fill(regs(block->index).begin(), regs(block->index).end(), overwritten_untrackable);\n",
                            "         std::fill(regs(block->index).begin(), regs(block->index).end(), not_written_yet);\n")],
    "shadow_leftovers": [("         std::fill(regs(block->index).begin() + max_sgpr_cnt, regs(block->index).begin() + 251,\n                   not_written_yet);\n", "")],
}
for name, faults in FAULTS.items():
    changed = text
    for old, new in [("   Idx_array& regs(unsigned block_index)\n", SHADOW + "   Idx_array& regs(unsigned block_index)\n"),
                     ("   void finish_block()\n   {\n", "   void finish_block()\n   {\n      shadow[current_block->index] = regs(current_block->index);\n"),
                     ("ctx.reset_block(&block);\n", "ctx.reset_block(&block);\n      ctx.shadow_check(&block);\n"), *faults]:
        assert changed.count(old) == 1, (name, old, changed.count(old))
        changed = changed.replace(old, new)
    (out / f"{name}.cpp").write_text(changed)
# Faults in what an array holds, not in how long it lives.
write("first_pred", "for (unsigned i = 1; i < num_preds; ++i) {\n         unsigned pred", "for (unsigned i = 1; i < 1; ++i) {\n         unsigned pred")
write("no_merge", "      /* Mark overwritten if it doesn't match with other predecessors. */\n",
      "      std::fill_n(regs(block_index).begin() + min_reg, num_regs, overwritten_untrackable);\n")
write("loop_header", "         std::fill(regs(block->index).begin(), regs(block->index).end(), overwritten_untrackable);\n",
      "         std::fill(regs(block->index).begin(), regs(block->index).end(), not_written_yet);\n")

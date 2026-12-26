#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""model.py MESA: for the test only. The PC model of the PS5 driver writes what it would submit to the file
RADV_TEST_DUMP, and RADV_TEST_SPLIT says where a split is due: "never", "draw", "stamp" or nothing (as shipped)."""
import pathlib, sys
root = pathlib.Path(sys.argv[1]) / "src/amd/vulkan"
def sub(f, a, b, n=1):
    p = root / f; t = p.read_text(); assert t.count(a) >= 1, (f, a); p.write_text(t.replace(a, b, n))
sub("winsys/ps5/radv_ps5_platform.c", """   (void)words;
   (void)count;
   /* Nothing runs the words on a PC; the submission completes at once. */
""", """   const char *const dump = getenv("RADV_TEST_DUMP");
   FILE *const f = dump ? fopen(dump, "ab") : NULL;
   if (f) {
      fwrite(&count, 4, 1, f);
      fwrite(words, 4, count, f);
      fclose(f);
   }
   /* Nothing runs the words on a PC; the submission completes at once. */
""")
sub("winsys/ps5/radv_ps5_cs.c", """static bool
radv_ps5_cs_split_due(struct ac_cmdbuf *base)
{
   struct radv_ps5_cs *const cs = radv_ps5_cs(base);
""", """int radv_test_at_stamp;

static bool
radv_ps5_cs_split_due(struct ac_cmdbuf *base)
{
   struct radv_ps5_cs *const cs = radv_ps5_cs(base);
   const char *const where = getenv("RADV_TEST_SPLIT");
   if (where)
      return cs->status == VK_SUCCESS && !strcmp(where, radv_test_at_stamp ? "stamp" : "draw");
""")
q = root / "radv_query.c"
if "   radv_split_cmd_stream_if_due(cmd_buffer);\n" in q.read_text():
    sub("radv_query.c", "   radv_split_cmd_stream_if_due(cmd_buffer);\n",
        "   extern int radv_test_at_stamp;\n   radv_test_at_stamp = 1;\n   radv_split_cmd_stream_if_due(cmd_buffer);\n   radv_test_at_stamp = 0;\n")
# Both kinds of line for every submission.
c = root / "winsys/ps5/radv_ps5_cs.c"
if "RADV_PS5_STATS_NS" in c.read_text():
    sub("winsys/ps5/radv_ps5_cs.c", "#define RADV_PS5_SLOW_SUBMIT_NS (INT64_C(50)", '#define RADV_PS5_SLOW_SUBMIT_NS (INT64_C(50) * !getenv("RADV_TEST_LINES")')
    sub("winsys/ps5/radv_ps5_cs.c", "#define RADV_PS5_STATS_NS (INT64_C(60)", '#define RADV_PS5_STATS_NS (INT64_C(60) * !getenv("RADV_TEST_LINES")')

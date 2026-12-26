#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""device.py MESA: add a simulated GFX1013 to Mesa's list, a copy of navi10 with another revision."""
import pathlib, sys
p = pathlib.Path(sys.argv[1]) / "src/amd/common/amdgpu_devices.c"
t = p.read_text()
start = t.index('   {\n      .name = "navi10"'); end = t.index("\n   },\n", start) + len("\n   },\n")
new = t[start:end]
for old, repl in (('"navi10"', '"gfx1013"'), ("CHIP_NAVI10", "CHIP_GFX1013"), (".external_rev = 0x03", ".external_rev = 0x82"), ("0xa010a", "0xa0103")):
    assert old in new, old
    new = new.replace(old, repl)
if '"gfx1013"' not in t:
    p.write_text(t[:end] + new + t[end:])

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

# The fork calls these from the common code, but builds their file (geometry shaders as compute) only
# for the console. No shader here has that stage. Then the real "wanted" says no and there is nothing
# to destroy; if another one is called all the same, the program stops.
import re
root = pathlib.Path(sys.argv[1]) / "src/amd/vulkan"
names = re.findall(r"^(?!static|typedef|#| )[\w *]*?\b(radv_gs_compute_\w+)\s*\(", (root / "radv_gs_compute.h").read_text(), re.M)
names += re.findall(r"^(?:[\w *]+)\n(radv_gs_compute_\w+)\s*\(", (root / "radv_gs_compute.h").read_text(), re.M)
assert names
(root / "gs_compute_stubs.c").write_text("#include <stdio.h>\n#include <stdlib.h>\n" + "".join(
    f'void {n}(void);\nvoid {n}(void)\n{{\n   fprintf(stderr, "{n} is not in this build\\n");\n   abort();\n}}\n' for n in sorted(set(names) - {"radv_gs_compute_wanted", "radv_gs_compute_deferred_vs_destroy"}))
    + "_Bool radv_gs_compute_wanted(void);\n_Bool radv_gs_compute_wanted(void)\n{\n   return 0;\n}\n"
    + "void radv_gs_compute_deferred_vs_destroy(void *, void *);\nvoid radv_gs_compute_deferred_vs_destroy(void *device, void *vs)\n{\n   if (vs)\n      abort();\n}\n")
m = root / "meson.build"; t = m.read_text()
if "gs_compute_stubs" not in t:
    assert t.count("if with_radv_ps5\n") >= 1
    m.write_text(t.replace("if with_radv_ps5\n", "if not with_radv_ps5\n  libradv_files += files('gs_compute_stubs.c')\nendif\nif with_radv_ps5\n", 1))

# libdrm asks the kernel for this bit, and the simulated kernel does not know it. It only matters for
# sparse buffers, which the test has none of, and it is the same for all drivers that are compared.
g = pathlib.Path(sys.argv[1]) / "src/amd/common/ac_gpu_info.c"; t = g.read_text()
call = "      r = ac_drm_query_sw_info(dev, amdgpu_sw_info_address_prt_wa_control_bit, &info->address_prt_wa_control_bit);\n"
if call in t:
    g.write_text(t.replace(call, "      info->address_prt_wa_control_bit = 47;\n      r = 0;\n"))
else:
    assert "address_prt_wa_control_bit = 47" in t

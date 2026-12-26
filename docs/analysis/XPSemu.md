# XPSemu: analysis for TrinityPS5

Repository: `XPSemu` (local clone), commit `eb2704be` (2026-11-16), shallow clone, README says "Alpha 3.6".
Paths are relative to the repository. Marks: **[code]** read in source, **[docs]** stated by the project's documents or comments (measurements in comments count as docs), **[inferred]** my conclusion.
Nothing was built or run. The sibling report is `OGBox.md`.

## 0. Short answer

- The QEMU tree is **legacy**. Since version 3 the program is another PS5 port of **hakuX**, with the guest's x86 code running natively. [docs `README.md:18-24`; code `tools/build.sh`, `ps5/src/cpu_ps5.c:1-22`]
- `core/` is a full copy of hakuX with XPSemu's changes in place. `ps5/src/` is the console back end (internal name "XOG"). `ps5/ui/` is the dashboard. [code]
- The build script for the current program is `tools/build.sh`. It compiles hakuX's own source lists without its FEX JIT, plus `ps5/src`, `ps5/ui`, `ps5/framegen`. No QEMU source is in that list. [code `tools/build.sh`, function `list_sources`]
- `ps5/build-title.sh`, `ps5/compat/`, `ps5/XPSEMU-CHANGES.diff` and `ps5/default-xemu.toml` belong to the old QEMU/xemu port. [code `ps5/build-title.sh:23-41`]
- So XPSemu and OGBox are siblings: same core, same CPU method, same driver family. The differences are in memory layout, GPU device use, structure and maturity.

## 1. What it does, direction, maturity

- Direction: original Xbox and its arcade derivative -> PS5 title. [docs `README.md`]
- Before 3.0 it translated guest code with QEMU's TCG; the README calls that slow. [docs `README.md:22`]
- Kernel, GPU, sound: hakuX's own C kernel, HLE renderer and xemu's sound chip. [docs `README.md:24`]
- Arcade support is wider than in upstream hakuX: base board, JVS, drive boards, card readers in `core/native/dev/chihiro/`. The README lists eight playable titles. [code; docs]
- Features: internal resolution 1x-10x, MSAA, ambient occlusion, movie upscaling, frame generation (optical and neural), texture upscaling, save states, trainers, patches. [docs `README.md`; code "patch N" comments in `core/hw/xbox/hle/vk/back.c`]
- Labelled "Alpha". One squashed commit is visible, so no history. Comments number the changes up to about 363 ("patch 363"). [code `core/hw/xbox/hle/vk/back.c:2183`]

## 2. Licence

- README: "GPL-3.0". [docs `README.md:166`] New console files say **GPL-3.0-or-later** in their headers. [code, e.g. `ps5/src/cpu_ps5.c:4`, `ps5/wbwriter/wbwriter.c:3`]
- hakuX: **GPL-3.0-or-later**. [docs `core/LICENSE:1-4`]
- The MCPX sound core is mixed per file: LGPL-2.1-or-later, GPL-2.0-or-later, BSD-3. `vp/svf.h` names "GPL" without a version while xemu's header says GPLv2. [docs `core/LICENSE:17-39`]
- Arcade: DES from MAME, BSD-3. Other parts follow an LGPL-2.1-or-later fork "as a reference". [docs `licenses/LICENSES.md`, `README.md:144`]
- Write helper and haptics are adapted from another GPL-3.0-or-later project. [docs `ps5/include/wbwriter_proto.h:11-16`]
- MihawkGen frame generation: GPL-3.0-or-later. [docs `licenses/MihawkGen.txt:3-8`]
- libchdr BSD-3; curl, mbedTLS, imgui, glslang, volk permissive. [docs `licenses/LICENSES.md`]
- The legacy QEMU tree contains files with other GPL-2 terms. They are not in the current build list, so they do not matter as long as nothing is taken from there. [code `tools/build.sh`; inferred]
- **No section 7(b) attribution terms**, unlike OGBox. Plain GPL-3.0 duties. [code: none found in the files read]

## 3. Start on the console, process model

- Home-screen title `PPSA97358`, fake-signed `eboot.bin`, `sce_module/libc.prx`, `wbwriter.elf` and `imports.txt` beside it. The same script can build a test title with another id. Needs a jailbroken console. [code `tools/build.sh`]
- **One eboot, two roles.** Started without a job it is only the dashboard, "nothing of the emulator running". Choosing a game writes `launch.txt` and restarts the title, which then boots the core. [code `ps5/src/main_ps5.c:1248-1254`, `:999`]
- Leaving a game: drain pending writes (up to 30 s), wait for the GPU to be idle, then `sceSystemServiceLoadExec` back to the dashboard. The reason is passed in a small text file. [code `ps5/src/main_ps5.c:665-698`]
- When the guest starts another of its programs, the title restarts too. There is no in-place switch as in OGBox. [code `ps5/src/main_ps5.c:1350-1360`]
- Helper process: `wbwriter.elf`, sent once at start to a loopback payload loader, for file writes only. If it is absent, writes stay in the title. [code `ps5/src/wbwriter_client.c:1-20,167-173`]
- `xpsemu-tools/` is a separate daemon that gives the title extended rights. Not described further here.

## 4. Executable and direct memory

### param.json
- **No `kernel` key at all**, so default flexible memory. The old port's comment puts that at about 400 MiB in total. [code `ps5/sce_sys/param.json`; docs `ps5/compat/mmap.c:16`]
- `attribute3 = 524352` declares 120 Hz; the build script writes it. [code `tools/build.sh`, `ps5/sce_sys/param.json`]

### Guest RAM
- Guest address = host address. The free parts below 4 GiB are reserved with `sceKernelReserveVirtualRange`; RAM is one direct-memory object mapped fixed into the reservation. [code `ps5/src/vmhost_ps5.c:1-5,250-303,359`]
- Unmapping keeps the reservation. [code `ps5/src/vmhost_ps5.c:375`]
- **Host RAM is three times the guest's**: 64 MiB for the title plus 128 MiB backing for its virtual memory, 192 MiB in all. For the arcade board with 128 MiB it is 384 MiB. [code `core/native/core/vm.c:57-60`; arcade size `ps5/src/main_ps5.c:1030`]
- On failure the size and error are logged and the boot fails. [code `ps5/src/vmhost_ps5.c:301-308`]

### 4 KiB guest pages on 16 KiB host pages
- Physical memory has two parts: the low part is exact to 4 KiB and reached through the fixed windows; the upper part backs virtual memory in whole 16 KiB blocks. Contiguous memory therefore never has to push virtual pages away. [docs + code `ps5/src/vmblocks_ps5.inc:1-15`]
- Protection follows the block, and may only over-report writes, never miss one. [docs `ps5/src/vmblocks_ps5.inc:16-20`]
- Blocks that cannot be mapped coherently are "soft": each access is emulated. After 64 accesses in 100 ms a block gets a "shadow" copy with a hash per page, written back later; up to 4096 of them. [code `ps5/src/vmblocks_ps5.inc:36-52,256-291`]
- Refused protection changes ("once its memory map is too split up") are detected. The pages then count as always changed and are opened again. [code `ps5/src/vmblocks_ps5.inc:150-166`]

### Address 0x80000000
- Same collision as in OGBox: the generated `libc.prx` sits where the Xbox kernel window must be. Its text is execute-only; a data read ended the title with no signal. [docs `ps5/src/vmhost_ps5.c:7-17`]
- Guest RAM is mapped over its text, its data is copied to a shadow and the pointers are rewritten. If that fails, a hole stays in the window and those pages are never handed out. [code `ps5/src/vmhost_ps5.c:30-49,141,171-193`]
- The eboot is linked at `0x3000000000`. [code `tools/build.sh`, the `ps5-pie.ld` line]

### Executable memory
- Guest pages are read+write+execute direct memory. A write-tracked page becomes read-only **without** execute; running code from it faults and the page is opened. [code `ps5/src/vmhost_ps5.c:382-398`]
- No JIT anywhere in the current program; the sound DSP is interpreted. [code `tools/build.sh` source list; inferred]
- The old port shows the other method: `sceKernelJitCreateSharedMemory` with `sceKernelJitMapSharedMemory`, and a flexible RWX fallback. It also keeps large plain maps in direct memory because the flexible pool is small. [code `ps5/compat/mmap.c:5-46`]

### GPU memory
- Owned by RADV. HLE pools on top: 32 MiB upload arena (64 without BC support, 128 for the arcade board or a flagged title) and 16 MiB readback buffer. [code `core/hw/xbox/hle/vk/back.c:3177-3178`]

## 5. GPU

- Path: push buffer -> hakuX HLE -> Vulkan (volk) -> static RADV. AGC only as import stubs. [code `tools/build.sh`, `stub libSceAgc`]
- **One Vulkan device in a game.** The HLE device also owns the swapchain and presents itself. [code `core/hw/xbox/hle/vk/vkdev.c:716,728`, `swapchain.c:823-829,2049`]
- The dashboard has its own instance and device, but in another life of the process. [code `ps5/ui/vk_ui.cc:85,113`; inferred]
- One queue, taken with a lock. Submit is `vkQueueSubmit2`, sync by timeline semaphores, a watch thread reports completions. [code `core/hw/xbox/hle/vk/back.c:867-911`, `swapchain.c:2028-2062`, `timeline.c:314-330`]
- Surface through `VK_KHR_display`; the driver reports one 3840x2160 mode. [code `ps5/src/display_ps5.c:1-55`]
- 120 Hz only when the title asks: the driver's question to the system is intercepted by a link wrap. [code `ps5/src/display_ps5.c:9-22`]
- Guest RAM is **not imported**; the code says a direct-memory import "comes later". Everything goes through the upload arena. OGBox already has that import as an option. [code `core/hw/xbox/hle/vk/guest_ram.c`, `hle_vk_guest_ram_init`, `__PROSPERO__` branch]
- A full arena was seen to block the decoder for 850 ms in one title, hence the larger arena there. [docs `core/hw/xbox/hle/vk/back.c:3177`]

## 6. Shaders

- NV2A combiners and vertex programs -> GLSL -> glslang at run time -> SPIR-V -> RADV/ACO. [code `core/hw/xbox/hle/shader/`]
- SPIR-V files `hle_spirv/<fnv64 of the GLSL>-<stage>.spv`, with source length and a second hash. [docs `core/hw/xbox/hle/vk/pcache.c:3-5`]
- Pipeline blob `hle_pipeline_cache/<title id>.bin`, written at most once a minute from a copy, on a worker, because saving the live cache blocked lookups for 0.2-0.8 s. [docs `pcache.c:6-20`]
- One blob for 45 titles had grown to 515 MB. That is a warning for any shared cache. [docs `pcache.c:19-22`]
- Pipeline record per title: 8192 newest kept, 6 threads prebuild at start, 2 workers during play, queue of 1024. [code `core/hw/xbox/hle/vk/pipeasync.c:31-40`]
- Mesa's own disk cache is enabled too, limited to 1 GiB. [code `ps5/src/main_ps5.c:1244-1245`]
- Mesa switches its disk cache off when effective and real user ids differ, so `geteuid`/`getegid` are wrapped. [docs + code `ps5/src/libc_ps5.c:146-151`]

## 7. CPU

- Native 32-bit compatibility mode on one host thread. [docs `ps5/src/cpu_ps5.c:1-22`]
- Measured on the console, a useful set for the design [docs `ps5/src/cpu_ps5.c:6-11`, `ps5/src/sites_ps5.inc:4`, `ps5/include/xog_ps5.h:19-24`]:

| Event | Cost |
|---|---|
| 32-bit code against 64-bit code | 1.000x |
| ud2 or page-fault trap | about 5 us |
| int3, cli, int n | about 11 us |
| far-call gate | 0.062 us |
| system `clock_gettime` | 880 ns |
| reading the TSC | 23 ns |

- Kernel calls use the gate. Entry and exit are in `ps5/src/cpu_ps5_asm.S:43-112`, return by `fxrstor64` and `iretq`. [code]
- Hot trapping instructions become gate stubs after 8 hits: device access, rdtsc, cli, sti, pushfd, popfd, in, out, soft blocks. Only an instruction that has already trapped is changed. [code + docs `ps5/src/sites_ps5.inc:1-28`]
- `rdtsc` and `cpuid` are the exception: they are found by a code sweep and replaced beforehand. A wrong match writes into data, so there are per-title corrections. [docs `ps5/src/cpu_ps5.c:383-393,524,565-573`]
- TLS: `sysarch(AMD64_SET_GSBASE)` for the guest, `fs` stays the host's. A guest that loads `fs` is repaired at every gate entry and signal. [code `ps5/src/cpu_ps5.c:103-114,2604-2611`, `cpu_ps5_asm.S:66`]
- Interrupts: a `SIGUSR2` kick. Alternate stack 8 MiB, touched beforehand because the console cannot write a signal frame on untouched memory. [code `ps5/src/cpu_ps5.c:43,132,2195`]
- The guest FPU state lies inside the signal context; its place is found by a self-check at start. [docs `ps5/src/cpu_ps5.c:13-16`]
- Threads: three whole cores for guest CPU, decoder and renderer, taken from the top of the allowed mask; the rest share what is left. Round-robin scheduling, sound at 690, background at 730. [code `ps5/src/cpu_ps5.c:2505-2540`, `ps5/src/libc_ps5.c:158-215`]
- Mesa's threads block all signals, and a fault there would end the process silently, so `pthread_sigmask` is wrapped to keep fault signals open. [code `ps5/src/libc_ps5.c:232-246`]

## 8. Audio, input, storage

- Sound: 48 kHz 16-bit stereo, 256 samples per blocking `sceAudioOutOutput`, fed from a ring. [code `ps5/src/apu_out_ps5.c:1-25`]
- Rumble through the pad's audio-driven actuators, 48 kHz stereo signal per player. [docs `ps5/src/haptics_ps5.c:1-14`]
- Input: up to 4 pads, own button layout, a mouse for light-gun titles. [code `ps5/src/padmap_ps5.c`, `main_ps5.c:38-90`]
- Data under one folder on internal storage: games, caches in `hle/`, saves in a folder-based hard disk. USB is also scanned for games. [code `ps5/src/main_ps5.c:30-31`; docs `README.md`]
- Disc formats: XISO, split, CCI, CSO, CHD, folders, arcade images. [code `ps5/src/cci_ps5.c:1-7`, `chd_ps5.c`, `chihiro_ps5.c`]
- Write helper: 32-byte requests with up to 1 MiB data, 16-byte replies, strictly one after the other; 1024 handles. [code `ps5/include/wbwriter_proto.h:18-42`, `ps5/wbwriter/wbwriter.c:40`]
- Measured: helper about 123-127 MB/s past 1 GB while the title was held to about 25 MB/s. [docs `ps5/wbwriter/wbwriter.c:7-9`]
- Nagle's algorithm had to be disabled on the loopback socket; it stalled small replies for 40-200 ms. [docs `ps5/src/wbwriter_client.c:176-183`]

## 9. Packaging, logs, tests, CI

- `tools/build.sh` is complete in content but tied to the author's machine: fixed paths in the home folder for core, dependencies, an older xemu checkout and the output. It needs rework before anyone else can build. [code `tools/build.sh`]
- It writes `imports.txt`, and the title reports at start which imports the console left empty. [code `tools/build.sh`, `ps5/src/main_ps5.c:501-520`]
- Logging: lock-free ring of 1024 slots, one writer thread, full ring drops and counts. The guest CPU thread never waits for a log line. [code `ps5/src/log_ps5.c:1-40`]
- Diagnostics: freeze probe with guest and host samples, sampling profiler at 1000 Hz, trace of who called `exit`. [code `ps5/src/cpu_ps5.c:2271-2382`, `ps5/src/prof_ps5.c:1-5`, `libc_ps5.c:248-262`]
- Tests: `core/tests` comes with hakuX, `tests/` with QEMU. No tests for `ps5/src`. [code]
- CI: only the inherited xemu workflows; none mentions the PS5. [code `.github/workflows/`]

## 10. Reusable for a common runtime

All GPL-3.0-or-later unless noted.

| Piece | Where | Value |
|---|---|---|
| Cost table for traps and gate | section 7 | Design numbers, also for the Wine guest; facts, no licence issue |
| 4 KiB on 16 KiB scheme with soft and shadow blocks | `ps5/src/vmblocks_ps5.inc` | The best documented version of this problem; relevant to the Xbox 360 guest as well |
| Non-blocking log ring | `ps5/src/log_ps5.c` | Shared log service |
| libc gaps and wraps | `ps5/src/libc_ps5.c` | List of what the console's libc lacks or breaks: `pthread_once`, `strdup`, ids, signal masks |
| Import report at start | `tools/build.sh`, `main_ps5.c:501` | Catches null imports |
| Write helper | `ps5/wbwriter/` | Simpler than OGBox's, no pipelining |
| Haptics | `ps5/src/haptics_ps5.c` | Shared input service |
| Single device presenting itself | `core/hw/xbox/hle/vk/swapchain.c` | Shows the port works with one device |

## 11. Losses against native

- CPU: none for plain code (1.000x). Loss only at traps, 5-11 us each, until a site is patched. At 10,000 traps a second that would be 50-110 ms per second. [docs; last figure is arithmetic]
- Memory: 192 MiB for a 64 MiB guest, against 128 MiB in OGBox. Small beside the 12 GB limit. [code]
- GPU: all guest data is copied through the arena; no zero-copy path. [code]
- No extra frame copy between devices, an advantage over OGBox's default. [code; inferred]
- Every program switch inside a title costs a full restart. [code]
- No total memory figure and no general frame-rate table found.

## 12. Surprises, and what a design must not assume

1. The largest part of the tree (QEMU) is dead weight for the current program. Reading the top-level folders gives a wrong picture.
2. Per-title fixes are compiled into the CPU back end, some by fixed address, and are switched by an `XOG_FIX` variable. OGBox keeps such things in data files and modules. [code `ps5/src/cpu_ps5.c:1058-1119,1214-1226`]
3. Changes to hakuX are made in place without a base revision in what I read, so following upstream means a manual three-way comparison. [inferred]
4. `pthread_once` does nothing on the console, and a missing import links but jumps to address 0. [docs `ps5/src/libc_ps5.c:3-7`]
5. Short system calls are expensive: 880 ns for a clock read. A shared runtime needs one common TSC clock.
6. Shared caches need a size policy per title.

## 13. Comparison and recommendation

| | OGBox | XPSemu |
|---|---|---|
| Base | hakuX, pinned revision plus one patch | hakuX copy, edited in place |
| CPU | native 32-bit, gate, MMIO stubs | the same; stubs after 8 hits, more kinds of site |
| Guest RAM on host | 128 MiB | 192 MiB |
| Flexible memory | asks for 1 GiB | default |
| Vulkan devices in a game | two, optionally one | one |
| Guest RAM import | optional, vertex arrays | none |
| Switch between guest programs | in place, under 1 s | title restart |
| Sound DSP | JIT, interpreter as fallback | interpreter |
| Seam to the front end | narrow C header | UI and core linked closely |
| Build | complete, scripted | tied to one machine |
| Tests, CI | 16 PC suites in CI | none for the port |
| Licence | GPL-3.0-or-later + 7(b) attribution | GPL-3.0-or-later |
| State | 1.1.6, 2026-12-26 | Alpha 3.6, 2026-11-16 |

**Recommendation: OGBox as the original-Xbox guest.** Reasons: the core seam, the tracked upstream base, the reproducible build, tests, in-place program switching and newer fixes. [inferred from the table]
Use XPSemu as the second reference, above all for the page scheme, the cost table and the single-device presenter.
If the 7(b) attribution terms are not acceptable, the alternative is hakuX itself plus XPSemu's `ps5/src`, at the price of a new build and more maintenance.
In either case the guest needs its own process, because it occupies the low 4 GiB. A shared runtime can offer it the driver build, storage, logs, input and launcher, not a shared address space.

# TrinityX360: analysis for a common PS5 runtime

Marks: **[code]** read in code, **[docs]** stated by the project's documents, **[inferred]** my conclusion.
Paths without a prefix are in the local clone. **R:** = the release tag `v1.0.10` of the same GitHub repository, read remotely and read-only.
"The patch" = `patches/canary/xbox360ps5.patch`; its line numbers are lines of the patch file.
Nothing was built or run. Titles are called title A, B, ...

**Read this first: the local clone is not the shipped code.** It is `main` at `b2bc2c38b61f368d8334adea3904058c7760cd98` (2026-12-14, shallow). README says `main` holds the landing page and older C++ (v0.5.7-fix.1) "not used by the releases" (`README.md:376`) **[docs]**. The released v1.0.10 is assembled on another branch by `tools/source-1.0.2/assemble.py`, from pinned source drops plus about 300 patch files (`README.md:374-391`) **[docs]**. The architecture below comes from the clone; where v1.0.10 differs and I checked it, that is said.

## 1. What it is, direction, maturity, version

- An Xbox 360 emulator for the PS5: Xenia Canary's core (PowerPC JIT, guest kernel, Xenos GPU) with a native PS5 platform layer, a launcher and RADV as the Vulkan driver **[code]**.
- Core pin: `xenia_canary` `b083312b8b18e07e6e410b82104191f126722794`. An older original-Xenia core `95a5c3ee` is also pinned (`deps.json`) **[code]**.
- Fork of PS5X360 by BrinooTk, renamed TrinityX360 from v1.0.6 (`docs/CREDITS.md`) **[docs]**.
- Mature for this scene: public releases, dozens of titles tried, per-title presets, about 200 host checks at v1.0.10 **[docs]**. The project does not promise a locked frame rate (`docs/COMPATIBILITY.md:27`).
- How upstream is changed:
  - `tools/prepare_canary.py` checks out the pin and applies one patch of 7,821 lines over about 75 files **[code]**.
  - `tools/prepare.py` serves the old core: it generates overlay copies by exact-text replacement and aborts unless an anchor matches exactly once **[code]**.
  - No Mesa patches are in this repository. Mesa is taken at a pin of the PS5 fork **[code]**.

## 2. Licence

- Repository as a whole: **GPL-3.0** (`LICENSE`, `README.md:441`). The README and credits say "GPL-3.0" with no "or later" and no "only" **[docs]**. I found no project-wide statement that settles it; treat it as GPL-3.0 without a later-version grant **[inferred]**.
- The released `eboot.bin` is GPL-3.0 because it links wolfSSL and ps5-framegen, both GPL-3.0-**or-later** (`README.md:429-430`) **[docs]**.
- File headers in `src`, `platform`, `include`, `native`, `tools`: 102 times MIT, 4 times BSD-3-Clause, no GPL SPDX line **[code]**. The original PS5X360 code keeps MIT (`licenses/PS5X360-MIT.txt`).
- Third party: Xenia BSD-3-Clause; Mesa mostly MIT; FFmpeg and mspack LGPL-2.1; Capstone, glslang, fmt, Dear ImGui, xxHash, Snappy and others under their notices in `licenses/`. The PS5_Vulkan recipe and the native runtime are GPL-3 (`licenses/PS5-VULKAN-GPL-3.txt`, `licenses/NATIVE-RUNTIME-GPL-3.txt`). v1.0.10 adds LGPL-2.1 helper clients **[docs]**.
- Consequences **[inferred, not legal advice]**:
  - The MIT and BSD platform files on `main` can go into a common host under any compatible licence, with their notices.
  - Fixes made after the move to GPL-3.0 need a per-file check before reuse outside GPL-3.0. Some new v1.0.10 headers still say MIT.
  - GPL-3.0 and GPL-2.0-**only** code cannot be combined in one linked program. If UCL is GPL-2.0-only, the two guests need separate programs. Check UCL's exact grant; I did not.

## 3. How it starts on the console

- A normal fake-signed homebrew app: `eboot.bin` plus `libc.prx`, started from the home screen. Needs a jailbroken console with a homebrew mounting setup (`README.md:141`) **[docs]**.
- `main()` (`src/canary_game_main.cpp:768`): crash handlers first (`:775`), storage folder, network log (`:806`), settings, session logs (`:877`), web settings page (`:900`), window, launcher (`:933`), then `Emulator::Setup` (`:1010`) and `LaunchPath` (`:1392`) **[code]**.
- **One process runs one title.** Going back to the launcher replaces the process: `sceSystemServiceLoadExec("/app0/eboot.bin")` (`:1269`, `:1724`; title switch `src/title_switch.cpp:49`). Exit is LoadExec `"exit"` (`:1711`, `:1744`) **[code]**. State crosses the restart in small files such as `launch-once.txt` (`:815`, `:1357`).
- A title can be passed as `argv[1]` (`:904`) or in `/app0/assets/game.txt` (`:912`) **[code]**. v1.0.10 has `--rom <path>` and `--exit-after-game` for forwarders **[docs, R:]**. That is already close to a guest launch contract.

## 4. Executable memory and direct memory

Main file: `platform/ps5/memory_ps5.cpp` (324 lines, MIT).

- Measured facts in its header (`:2-8`, FW 13.60) **[docs, in code]**: anonymous `mmap`, even with no access, is charged to a **448 MiB** flexible budget; so everything is direct memory in reserved ranges. Execute permission is given only by a protection change after mapping. Kernel pages are 16 KiB, guest pages 4 KiB, so a host page gets the union of its four guest pages.
- Allocation: `sceKernelAllocateDirectMemory` over the whole physical range (`:123`), then reserve (`:87-119`) and map (`:132`). Memory type 12, read/write 3, fixed flag 0x10 (`:41`). Units are 16 KiB pages and 64 KiB alignment (`:37`) **[code]**.
- Nothing asks for 2 MiB alignment, so the mappings probably use 16 KiB page-table entries **[inferred]**. For a host whose page tables are a limit, this is the first thing to change.
- "Anywhere" allocations go to `0x14_0000_0000`-`0x20_0000_0000` (`:45`) **[code]**.
- **Guest memory:** one object of `0x11FFFFFFF` bytes (4.5 GiB) with several views at `0x10_0000_0000` (`docs/FUNCIONOU.md:52`) **[docs]**. On `main` it is fully backed and zeroed at start (`:212-218`) **[code]**.
- **v1.0.10 (fix 263)** backs only offsets that some view reaches: 2800 MiB instead of 4608 MiB. Free direct memory at device creation at 2x rose from 5787 to 7595 MiB **[docs, R:]**.
- **JIT:** generated code at `0x4000_0000`, just under 256 MiB (patch `:1408-1410`). The indirection table moves by -0x3000_0000 to `0x5000_0000` because `libc.prx` sits at `0x8000_0000` (patch `:1400`; `docs/FUNCIONOU.md`) **[code/docs]**. The table spans about 512 MiB. Writable and executable at once is reported as supported (`:210`).
- `AllocFixed` backs its whole range at once, even for a reserve (`:252-270`) **[code]**. The code cache is one fully backed 256 MiB view. Table plus code may therefore hold up to about 768 MiB **[inferred]**. Fix 263's text says both still behave this way in v1.0.10 **[docs, R:]**.
- Decommit zeroes and closes the pages but keeps the physical memory; only release returns it (`:272-301`) **[code]**.
- Owner and limits: one process-wide mutex and two maps (`:58-60`). No budget, no callback, no pressure signal. Failure returns null and writes a limited number of debug lines (`:65-72`, `:125`) **[code]**.
- Kernel keys in `param.json`: none in v1.0.10; only `downloadDataSize` 256 is notable (`R:sce_sys/param.json:14`) **[code, R:]**.
- Each thread gets a 2 MiB stack from direct memory whatever size is asked (patch `:1198`) **[docs, in code]**.

## 5. How it drives the GPU

- Only through the Vulkan API and `VK_KHR_display`; there is no direct PS5 graphics call in the emulator **[code]**. The driver contains the queue, submission and VideoOut code.
- **One contact point:** `platform/ps5/radv_dispatch.cpp` declares `vk_icdGetInstanceProcAddr` and hands every function out through `RadvLoaderProc`; Canary's instance loader uses that (patch `:7100`) **[code]**.
- Display: `CreateDisplaySurface` picks the display mode nearest to the request (`platform/ps5/vulkan_platform.cpp:85-190`). `main` asks 1920x1080 (`src/canary_game_main.cpp:611`); v1.0.10 asks 3840x2160 **[code; docs, R:]**.
- Submission: Canary's command processor on one "GPU Commands" thread, one graphics/compute queue, fences through a completion timeline **[code]**. v1.0.10 has an optional worker that replays and submits chunks of a frame (fix 134) **[docs, R:]**.
- Optional driver-side threaded recording: `RADV_THREADED_RECORDING=1` (`src/canary_game_main.cpp:848`) **[code]**.
- Guest physical memory is mirrored into a 512 MiB Vulkan buffer. Changes are found with page protection and faults, tracked per host page (patch `:2000-2660`) **[code]**.

## 6. Shader path

- Xenos microcode -> Canary's SPIR-V translator -> RADV (NIR, ACO) -> GPU code. No LLVM and no SPIRV-Tools validator at run time **[code]**.
- Two caches per title: Canary's shader storage, keyed by title id, and a `VkPipelineCache` blob **[code]**.
- The blob is size-checked (at most 256 MiB) and written to a temporary file, then renamed (`include/xbox360ps5/cache_io.hpp`; patch `:3153-3194`) **[code]**.
- `main` saves at shutdown. v1.0.10 also makes a checkpoint on leaving, waiting up to 30 s (fixes 07, 173) **[docs, R:]**.
- Location: `/app0/cache` if writable, otherwise the small title image `/download0` (`src/canary_game_main.cpp:960-970`) **[code]**.
- Pipelines are built by worker threads with placeholders meanwhile. If readback is on, the renderer waits for the real pipeline **[code]**.
- The driver's build id is its Mesa commit (`-Dradv-build-id`, `tools/build-radv.sh` in PS5_Vulkan) **[code, remote]**. So any driver change, a new patch included, most likely makes every stored pipeline blob useless once **[inferred]**. Canary's own shader storage stays valid and can rebuild them.

## 7. CPU, threads, signals

- PowerPC to x86-64 JIT; the host CPU is x86-64, so only guest code is translated **[code]**.
- Placement: a title has CPUs 0-12, default priority 700, range 256-767. The GPU command thread is pinned to CPU 2 and all other threads are kept off its core (`platform/ps5/thread_place.cpp:4`, `:26-41`, `:83`) **[code]**. This is a policy for the whole process. Guest affinity requests are ignored.
- No futex: `std::mutex`, or optional spinning locks. A wait on several objects uses a process-wide condition (patch `:935-1386`) **[code]**.
- Signals: process-wide SIGSEGV and SIGILL handlers for write watches and JIT (`platform/ps5/exception_handler.cpp:119-120`), forwarding to the previous handler (`:38`). Crash signals and a SIGUSR2 sampler are in `platform/ps5/crash_report.cpp:230`, `:285` **[code]**.
- The PS5 signal context has 48 extra bytes before the registers (`docs/FUNCIONOU.md`) **[docs]**.
- TLS is emulated through pthread keys; key order mattered at thread exit (`docs/FUNCIONOU.md`) **[docs]**.

## 8. Audio, input, storage, saves

- **Audio:** each guest voice client has its own thread and its own `sceAudioOutOpen` port: main port, system user, 256 samples, 48 kHz, 16-bit stereo, with 5.1 mixed down. The blocking output call is the clock (`platform/ps5/canary_audio.cpp:47`, `:137`) **[code]**. XMA is decoded with FFmpeg.
- **Input:** `NativePad` (`src/canary_game_main.cpp:657`) reads up to 4 pads from the UI loop and pushes samples into `DualSenseInput`; rumble goes back through a callback (`:1008-1020`) **[code]**. This is a clean seam: a host can push the same samples.
- **Storage:** state in `/download0/xbox360ps5` (`:769`); titles from `/app0/assets/roms`, `/data/xbox360` and USB folders (`include/xbox360ps5/game_paths.hpp:20`) **[code]**. v1.0.10 adds network shares through a separate helper process **[docs, R:]**.
- **Saves:** `/data/homebrew/PPSA50011/saves`, then `/app0/saves` (`:999-1002`) **[code]**. The release uses title id PPSA83600 **[code, R:]**.
- **Write throttle:** the release notes report that writes slow to about 2 MB/s after roughly 1.5 GB in one app session **[docs, R:]**. A common host with shared caches and logs shares that allowance too if it runs in one process **[inferred]**.

## 9. Packaging, deploy, logs, crash reports, tests, CI

- Packages: `.ffpkg` made with UFS2Tool, `.ffpfsc` and zip; a content installer for Windows **[docs]**.
- Deploy: `tools/console.py` swaps the eboot and fetches logs **[code]**.
- **Logs:** boot log, a log per session (`/data/homebrew/PPSA50011/logs`, then `/app0/logs`, then `/download0`; `src/canary_game_main.cpp:877-878`), a live TCP stream on port 9100 (`:806`), and a 30-second performance summary **[code]**.
- **Crash report:** in-process: signal, registers, stack offsets, guest PowerPC state and a memory map (`platform/ps5/crash_report.cpp`) **[code]**.
- **Autolog** (`native/autolog`, `server/autolog`): a separate GPL-3.0-or-later ELF, loaded once per boot. It reads finished session logs and sends excerpts over HTTPS to the **original developer's** relay, which posts to a private chat channel (`native/autolog/README.md`) **[docs]**.
  - It reads the original app's folder, so it does not see TrinityX360's logs (`README.md:465`) **[docs]**.
  - Do not reuse it as is: it reports to a third party, and its submission credential can be recovered from the binary, as its own README says. The queue, retry and opt-out-file design is reusable.
- **Tests and CI:** host CTest suites, a headless PC runner and build workflows on `main`; v1.0.10 runs about 200 host checks per push and builds draft releases **[docs]**. No automatic console tests **[inferred]**.

## 10. Reusable for a common runtime

| Piece | Where | Licence | Use |
| --- | --- | --- | --- |
| Direct-memory layer with write watches | `platform/ps5/memory_ps5.cpp` | MIT | Base for a host memory manager; add budget, 2 MiB pieces, owners |
| Reachable-offsets backing | R: fix 263 | check file | Same idea for every guest with sparse address maps |
| Thread placement | `platform/ps5/thread_place.cpp` | MIT | Host-level CPU policy |
| Fault and crash handlers | `platform/ps5/exception_handler.cpp`, `crash_report.cpp` | MIT | One host handler with a per-guest range table |
| Display surface choice | `platform/ps5/vulkan_platform.cpp` | BSD-3-Clause | Shared present code |
| Driver entry seam | `platform/ps5/radv_dispatch.cpp` | MIT | Replace by the host's loader |
| Pad and audio backends | `src/canary_game_main.cpp:657`, `platform/ps5/canary_audio.cpp` | MIT | Host services |
| Atomic cache write | `include/xbox360ps5/cache_io.hpp` | MIT | All caches |
| Session log, TCP log, web settings | `platform/ps5/net_log.cpp`, `web_settings.cpp` | MIT | Common logging and remote settings |
| Launcher, option table, presets | `src/launcher.cpp` (2,209 lines) | MIT | Good UI base, but tied to Canary's ImGui drawer and title-id reading |

All are the `main` versions. The v1.0.10 versions are better tested, and their licence must be checked per file.

## 11. Where time and memory go

Numbers are the project's own, from different scenes and builds. `docs/evidence` has no gameplay performance: M1-M5 are decoder and CPU cases, M6 ran on a software Vulkan driver, and M7 and M8 say they were not tested on hardware **[docs]**.

- **Memory:** 1808 MiB went to guest address gaps until v1.0.10. Title A's lowest free memory while driving at 2x rose from 2174 to 3828 MiB **[docs, R:]**.
- **Frame rate at v1.0.10 [docs, R:]:** title A at 2x stands at 44-46 (was 40-41) and drives at 47-51. Title B at 1x runs about 25-32 (was about 20).
- **Global lock:** the GPU thread spent about 41 % of its samples waiting for one recursive mutex in title C, 18-24 % in title D and 12-15 % in title E (fix 55) **[docs, R:]**.
- **Write watches:** a page rewritten every frame costs a fault and two protection changes per frame, each about 40 microseconds on the console (patch `:2081-2084`) **[docs, in code]**. Marking ranges valid cost 248 ms per second in title E (fix 74) **[docs, R:]**.
- **Draws and uploads:** 275-631 and 80-251 ms per second of the GPU thread (fix 55) **[docs, R:]**. Title A issues about 257,000 draws a second at about 1.9 microseconds each (fix 268) **[docs, R:]**.
- **Replay of recorded commands:** 92-147 ms per second in two titles (fix 134) **[docs, R:]**.
- **Fence waits:** the driver sleeps in 1 ms steps; spinning saved about 1.35 ms a frame in one heavy scene (v1.0.9 notes) **[docs, R:]**.

The load is mainly **CPU-bound on one GPU command thread**, not shader-bound **[inferred]**. TrinityXSX's memory-first driver patches would not by themselves make it faster.

## 12. Surprises, and what a design must not assume

1. The clone's `main` is not the product. Fork from the assembled v1.0.10 tree.
2. A guest does not return. Teardown is process replacement, so destructors and driver shutdown are little exercised.
3. Freeing is not automatic: decommitted guest memory stays allocated.
4. Low addresses are taken: `0x4000_0000`-`0x7000_0000` for the JIT and `0x8000_0000` for `libc.prx`. A Windows guest in the same process also wants low addresses.
5. "Emulator" does not mean light on memory: 2.8 GiB guest memory, a 512 MiB GPU mirror and possibly 768 MiB for the JIT, before textures and the driver.
6. One audio port per guest voice client; the host must not assume one port per guest.
7. Rest mode with a homebrew app open can freeze the console, seen with two different apps (fix 242) **[docs, R:]**. This is a host-level concern.

## Can it use the SAME driver binary as TrinityXSX?

**Not today. One shared `libvulkan.prx` looks feasible, because both drivers are close relatives.**

| | TrinityX360 v1.0.10 | TrinityXSX |
| --- | --- | --- |
| Mesa base | 26.2.0 | 26.2.0 |
| Mesa pin | mihawk-99 `7b59ef27` (2026-10-04) | mpereiraesaa `01d70579` (2026-10-09), `pins.env:46` |
| PS5_Vulkan | mihawk-99 `fde9e379` | mpereiraesaa `27f6d617`, `pins.env:44` |
| Payload SDK | mihawk-99 `b83202be` | same fork, `88d6e41e`, 78 commits newer, `pins.env:48` |
| Extra Mesa patches | none | 21 in `patches/ps5-mesa` |
| Link form | static archive inside `eboot.bin` (`tools/build-canary-game.sh:63-78` on `main`) | `libvulkan.prx` (`tools/build-radv-ps5.sh`) |

Sources: `R:tools/build-radv-platform.sh:14-19`, TrinityXSX `pins.env`, GitHub commit lists **[code]**. The local clone still names older pins (`tools/build-radv-platform.sh:8-11`).

- **Ancestry:** both forks contain the same state of 2026-09-28 (`22d1375f` in one, `b79e9848` in the other: same title and time, different ids after a history rewrite) **[code, remote; "same content" inferred]**.
- **Only in TrinityX360's line:** a submission timing line, CLFLUSHOPT flushing, the suspend point on its own thread, **threaded recording**, and VideoOut work (flip pacing, 119.88 Hz, one mode per buffer size).
- **Only in TrinityXSX's line:** VideoOut scaling of smaller swapchains, CPU frames, swapchain takeover, two zink fixes and a disk-cache fix. Its patches add CLFLUSHOPT, multi-piece buffers, process-wide memory accounting, mesh/NGG fixes, sparse page-table work and small-buffer packing.
- **Real overlap:** both lines rewrite `src/vulkan/wsi/wsi_common_videoout.c`, so that file needs a manual merge. The threaded layer touches `radv_device.c` and `radv_cmd_buffer.h`; TrinityXSX has no such patch **[code]**. Both sides change the PS5 winsys, so expect conflicts there too **[inferred]**.
- **Build recipes** use the same Mesa options in the parts I compared **[code, remote]**.

Steps: (1) one Mesa branch from the common state with both lines and the 21 patches; (2) one SDK pin; (3) build it as the prx; (4) TrinityX360 loads the prx and passes its `vk_icdGetInstanceProcAddr` to `RadvLoaderProc`; (5) drop the static archive, its link wraps and `resolve-mesa-weaks.py` where only the driver needed them; (6) run both guests' known titles, since the mesh, sparse and packing patches were never tested with Xenia.

One file on disk does not mean one copy in memory. Two processes still have separate driver heaps, devices and shader arenas **[inferred]**.

## Turning it into a guest

**Recommended: a separate process per guest, with a shared launcher, driver file, conventions and services.** The program already runs one title per process and restarts between titles, so this fits what exists.

1. **Entry:** make `--rom <path> --exit-after-game` the contract. Add a config file path, a result file (exit reason, crash id) and "return to host" instead of LoadExec to its own eboot.
2. **Launcher split:** divide `src/canary_game_main.cpp` (1,746 lines) into a launcher part and a `RunTitle(config, services)` part. The common launcher takes over library, covers, options and presets.
3. **Driver:** load the shared prx through `RadvLoaderProc`.
4. **Memory:** route `CreateObject`, `AllocFixed` and the release calls through a host allocator with a budget, an owner tag and 2 MiB pieces; add a pressure callback to texture and cache code; back the JIT table on demand.
5. **Paths:** replace fixed `/app0`, `/download0` and `/data/homebrew/PPSA50011` paths (about 50 lines in `src`, `platform` and `include`) with roots given by the host.
6. **Logs:** one sink interface behind the session log, TCP log and crash report. Ports 9100 and the web page must be per guest or owned by the host.
7. **Caches:** key pipeline blobs by driver build id and title, so guests and driver updates cannot mix them.

**What blocks an in-process guest** (one eboot hosting several guests):

| Blocker | Evidence | Effort |
| --- | --- | --- |
| No teardown; restart by LoadExec | `src/canary_game_main.cpp:1269,1711,1724,1744` | High |
| Process-wide state: settings variables, one emulator, one global lock, function statics | Canary core and the patch | High |
| Fixed low JIT addresses | patch `:1400-1415` | Medium to high; clashes with Wine's low address space |
| Process-wide signal handlers | `exception_handler.cpp:119-120`, `crash_report.cpp:285` | Medium |
| Static RADV and link-time wraps of `mmap`, `mprotect`, `munmap`, `stat` | `tools/build-canary-game.sh:63-75` | Medium |
| Process-wide CPU policy | `thread_place.cpp:26-41` | Low |
| Licence: GPL-3.0 beside any GPL-2.0-only guest | section 2 | May be impossible |

## Not settled

- "GPL-3.0" as only or or-later: no explicit statement found.
- Whether LoadExec from a common launcher into a different app's eboot works on all firmware; the project's notes say it can be refused.
- Real memory of the JIT table and code on the console (estimate only), and whether 16 KiB entries are really used.
- Exact merge conflicts between the two Mesa lines; I compared commit and file lists, not full diffs.
- Not read closely: the sources of the autolog collector and its server (only the README), the old release notes in full, and most of v1.0.10's 300 fixes.

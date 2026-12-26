# OGBox: analysis for TrinityPS5

Repository: `OGBox` (local clone), commit `b192948` (2026-12-26, "OGBox 1.1.6"), shallow clone.
Paths are relative to the repository. `PATCH` = `ps5/patches/hakux/ps5.patch` (about 93,700 lines); its line numbers are those of the patch file, not of the patched source.
Marks: **[code]** read in source, **[docs]** stated by the project's documents or comments (measurements in comments count as docs), **[inferred]** my conclusion.
Nothing was built or run.

## 0. Short answer

- OGBox is not an emulator with its own renderer. It is a PS5 port of **hakuX**, an original-Xbox high-level emulator for Android. [docs `README.md`; code `ps5/tools/fetch-hakux.sh:23-24`]
- hakuX's source is **not in the repository**. A script fetches the pinned revision, another applies one large patch. [code `ps5/tools/fetch-hakux.sh:7-24`, `ps5/tools/prepare-hakux.sh:7-50`]
- Guest x86 code runs **natively** in 32-bit compatibility mode. There is no CPU JIT. [code `PATCH:41780-41903`]
- GPU work goes hakuX HLE renderer -> Vulkan -> statically linked RADV -> VideoOut swapchain. [code `ps5/tools/link-title.sh:70-85`, `ps5/src/ogbox_main.cpp:975-988`]
- The "broker" is only a second process for **file writes**. It has nothing to do with GPU or memory. [code `ps5/broker/payload/main.cpp:1-17`]

## 1. What it does, direction, maturity

- Direction: original Xbox (Pentium III class x86, NV2A GPU, MCPX sound) -> PS5 title. Also the arcade board derived from the Xbox. [docs `README.md`]
- High-level kernel: hakuX re-implements the Xbox kernel in C (`native/kernel` in the hakuX tree), so no console BIOS image is needed. The GPU front end decodes the push buffer the title's own Direct3D writes. [code, seen in the hakuX copy in the sibling repository XPSemu: `core/README.md`, `core/hw/xbox/hle/pb/pusher.c`]
- The repository contains the front end (`ps5/src/ogbox_main.cpp`, `ogbox_ui*.cpp`, `ogbox_library.cpp`), the core seam (`ps5/src/core/`), console replacements for hakuX's Android parts (`ps5/hakux/`), the write broker, the elevation helper, Mesa patches and the build. [code]
- `base/` and `external/` are the Vulkan example framework and common libraries. `shaders/glsl/ogbox` holds only presenter and post-process shaders (upscaling, anti-aliasing, CRT, HDR, frame generation). [code]
- State: "experimental" by its own words; about 25 public releases up to 1.1.6 in under two months. [docs `README.md`, `docs/releases/`]
- Many items in `docs/dev/open-work.md` are marked "untested on the console". Read that file before trusting a feature. [docs, e.g. `docs/dev/open-work.md:82`]
- Development happens in a separate core repository; the patch here is an export. The patch header lists several hundred commits, most of them authored by an AI assistant. [docs `PATCH` header]

## 2. Licence

- **GPL-3.0-or-later with additional attribution terms under GPL-3.0 section 7(b)**. [docs `NOTICE:5-47`, `LICENSE`]
- The 7(b) terms demand that author lines stay in source headers, in the notices and in the About page. There are separate lines for "OGBox", "Crux2", "Kelvin" and (for one component) "RTE", each "by Press5elect". They claim to cover translations and AI-made rewrites too. [docs `NOTICE:11-47`, `ps5/notices/components.json:6,30,63,97`]
- File headers carry SPDX `GPL-3.0-or-later` plus the term. [code, e.g. `ps5/src/core/ogbox_core.h:1-5`]
- Third-party parts, from `ps5/notices/components.json`:

| Part | Licence |
|---|---|
| hakuX | GPL-3.0-or-later (`:77-81`) |
| MCPX APU from xemu | LGPL-2.1-or-later; GPL-2.0-or-later; one file "GPL" without a version; BSD-3 (`:166-168`) |
| rdtsc rules from Cxbx-Reloaded, trainer code from XBMC4Xbox | GPL-2.0-or-later (`:132-151`) |
| PS5 platform layer, PS5_Vulkan recipe | GPL-3.0-or-later (`:443-463`) |
| RADV / Mesa | MIT |
| libsmb2, libnfs | LGPL-2.1-or-later (`:408-427`) |
| glslang, volk, Vulkan headers, imgui, glm, ktx, tinygltf, libslirp, xxHash, nv2a_vsh_cpu | permissive (`:202-380`) |
| DSP56300 JIT (Rust, Cranelift) | MIT / Apache-2.0 with LLVM exception |
| MihawkGen frame generation | GPL-3.0-or-later |

- One weak spot: `vp/svf.h` in the APU derives from LADSPA plugins whose source names "GPL" without a version, while xemu's header says GPLv2. OGBox argues "any version". [docs `ps5/notices/components.json:167`]
- The shipped game-patch database has no licence stated by its sources, as the project itself says. Do not take it over. [docs `ps5/notices/components.json:548-550`]
- Consequence: fits a GPL-3.0 runtime (TrinityX360). It cannot be linked with GPL-2.0-only code; keep that in another process. [inferred]

## 3. Start on the console, process model

- Home-screen title: `eboot.bin` as a fake-signed SELF plus `sce_module/libc.prx` and `sce_sys/`, title id `PPSA99251`, copied to the homebrew folder. Needs a jailbroken console. [code `ps5/tools/link-title.sh:237-238`, `ps5/sce_sys/param.json:39`; docs `docs/releases/v1.0.9.md`]
- **One process** holds front end and emulator core. The front end enters the core only through `ps5/src/core/ogbox_core.h`: `configure`, `start`, `take_frame`, `set_pad`, `state`. [code `ps5/src/core/ogbox_core.h:7-23,40-60`]
- hakuX has no teardown. Quit to library, new game and load state restart the title with `sceSystemServiceLoadExec("/app0/eboot.bin", argv)`. [code `ps5/src/core/ogbox_core.h:15-20`, `ps5/src/platform/ps5_relaunch.h:9-40`]
- Exception since 1.0.9: when the guest starts another of its own programs, the core is reset in place. Host threads, reservations, RAM and the Vulkan device stay. 184-645 ms, first frame after 0.5-0.9 s, against 5.1 s with a restart. A restart also drops the 120 Hz mode, which costs 1.9-2.9 s of black. [docs `docs/dev/xbe-switch-in-process.md:3-20`, `docs/releases/v1.0.9.md`]
- Helper processes, both sent by the title over loopback to a payload loader, both optional:
  - `ps5/elevation`: gives the title sight of data, USB and extended storage.
  - `ps5/broker`: the write broker, section 8. [code `ps5/broker/payload/main.cpp:8-15`]

## 4. Executable and direct memory

### param.json
- `kernel.flexibleMemorySize = 1073741824` (1 GiB). No other kernel key. [code `ps5/sce_sys/param.json:23`]
- `attribute = 0x20000000` (used for HDR10) and `attribute3 = 524352` (120 Hz). [code `ps5/sce_sys/param.json:7-9`; meaning of the values: docs]

### Guest RAM
- One direct-memory object from `ps5_shm_create`, at most 4 (`RAM_MAX`). On failure the size and code are logged and the boot fails. [code `PATCH:45609-45626`]
- Guest addresses equal host addresses. The guest's 4 GiB is reserved with `ps5_vrange_reserve_at` (a wrapper of `sceKernelReserveVirtualRange`), then views are mapped fixed into it. [code `PATCH:44804-44821,45572`]
- Unmapping keeps the reservation (`PS5_SHM_KEEP_RESERVED`), so nothing else can slip in. [code `PATCH:45688`]
- RAM is visible through **three views** (virtual, contiguous window, GPU window). [docs `PATCH:38568-38570`]
- Views are read+write+execute. Read+execute without write becomes **execute-only** on the console and a data read then ends the process at once, without a signal. So protection against writes means read-only *without* execute. [docs `PATCH:38610`, `PATCH:44940`]

### 4 KiB guest pages on 16 KiB host pages
- A retail 64 MiB guest is backed by **128 MiB** of host RAM, because every 4 KiB commit can waste up to 12 KiB. The guest still sees 64 MiB. Switch: `NC_RAM_SLACK=0`. [code `PATCH:38760-38775`]
- Blocks that cannot be mapped are handled by emulating each access. [code `PATCH:38485,39139`]
- **The kernel limits the number of map splits.** Three views of 64 MiB in 16 KiB pages could give about 12,000 ranges; `mprotect` then fails with ENOMEM. While that was silent, dirty tracking died and the picture went stale. Now failures are counted, the map is made whole and re-armed. [docs + code `PATCH:38567-38579,38683`]

### Address 0x80000000
- The generated `libc.prx` is loaded at 0x80000000, exactly where the Xbox kernel window must be. The takeover copies its data into a shadow buffer, repeats the registrations with libkernel, rewrites the pointers and later maps guest RAM over it. [docs + code `ps5/src/platform/ps5_takeover.cpp:5-40`]
- The eboot itself is linked at `0x3000000000`, so none of it is below 4 GiB. [code `ps5/ld/ps5-pie.ld:25`]

### Executable memory
- Guest code: no JIT, the RWX direct-memory views above are enough. [code]
- The only JIT is for the sound DSP. It uses `ps5_exec_allocate`: direct memory mapped RW, then execute added with `sceKernelMprotect`, outside the GPU window, chunks of 1 MiB and more. [docs `ps5/hakux/apu/dsp_jit_mem_ps5.c:9-16`]
- Two traps documented there: an anonymous RWX `mmap` succeeds but is **not executable**, and `sceKernelQueryMemoryProtection` reports such regions as RW anyway. OGBox runs a small probe instead of asking. [docs `ps5/hakux/apu/dsp_jit_mem_ps5.c:9-20`]

### GPU memory
- Owned by RADV. Mesa patch 0018 backs one large buffer with several direct ranges, 0024 frees "zombie" buffers before allocating. [code file names in `ps5/patches/mesa-27/`; behaviour from its `README.md`: docs]
- Texture-upscaling images have a budget of 1024 MiB by default, settable 64-4096. [docs `docs/dev/debugging.md:105`]

## 5. GPU

- Path: NV2A push buffer -> hakuX HLE (decoder thread `hle-pb`, render thread `hle.render`) -> Vulkan -> RADV. AGC libraries appear only as import stubs for RADV. [code `ps5/tools/link-title.sh:70-85`, `ps5/src/platform/ps5_priority.cpp:160-172`]
- Submit: `vkQueueSubmit2` with timeline semaphores in the HLE back end. [code, in the hakuX copy of XPSemu `core/hw/xbox/hle/vk/back.c:867-911`, `timeline.c:314`; OGBox patches both files, `PATCH:16859,26208`]
- **Two Vulkan devices by default**: one for the HLE GPU, one for the front end. The HLE GPU copies the finished frame into the presenter's mapped buffer, imported by `VK_EXT_external_memory_host` (up to 4 imports). The front end uploads, post-processes and presents. [code `ps5/hakux/hle/present_host.c:159-168`]
- One shared device exists as an option (`NC_HLE_ONE_DEVICE=1`), with a lock around submit and present because the console has one graphics queue for both. [code `ps5/src/ogbox_main.cpp:910-921,975-988,4006-4012`]
- Presentation: a Vulkan swapchain on Mesa's VideoOut WSI. Mesa patches add 119.88 Hz, variable refresh, HDR10 and a limit on frames ahead. [code `ps5/patches/mesa-27/` 0011, 0015-0017, 0019]
- Guest RAM -> GPU: copied into an arena by default. `NC_HLE_GUEST_RAM_IMPORT=1` imports guest RAM and reads vertex arrays in place, guarded in 16 KiB blocks; uploads and readbacks still copy. [code `PATCH:24881-24900,25000`; docs `docs/dev/debugging.md:89`]
- GPU waits: RADV polls for 1.5 ms, then sleeps 1 ms. On the console that sleep takes 10 to 18.9 ms, so OGBox wraps `radv_ps5_sleep_us` and waits awake. [docs + code `ps5/src/platform/ps5_gpuwait.c:5-23`]
- Mesa: 27.0-devel plus a later merge of main, 0014 adds GFX10.1 hazard workarounds. [code file names, `ps5/patches/mesa-27/README.md`]

## 6. Shaders

- Source: NV2A register combiners and vertex programs -> GLSL text -> glslang at run time -> SPIR-V -> RADV/ACO. [code, hakuX `hw/xbox/hle/shader/{psh,vsh,ff_gen,glsl_compile}.c`]
- SPIR-V cache: one file per shader in `hle_spirv/`, named by the 64-bit FNV hash of the GLSL plus stage, with length and second hash as a collision check. [code `PATCH:25086`; format from hakuX's `pcache.c` header]
- Pipeline cache: `hle_pipeline_cache/<title id>.bin`, a `VkPipelineCache` blob, written at most once a minute from a copy on a worker thread. One blob for all titles had grown to 515 MB on hakuX's Android device, hence per title. [docs hakuX `pcache.c` header]
- Pipeline record: keys and vertex programs of earlier sessions, rebuilt at the next start by 6 threads; newest 8192 kept. [code hakuX `pipeasync.c`]
- Asynchronous pipeline builds exist as a setting ("Compile shaders in the background"); quality presets differ in it. [code `ps5/src/ogbox_settings.cpp:428`; docs `README.md:171`]
- Console trap: cache folders must have mode 0777 set past the umask; until 0.0.9 the caches were written and never read back. [code + docs `PATCH:255,25043-25064`]

## 7. CPU

- `cpu_native.c` (new file in the patch, from `PATCH:41764`) plus `cpu_native_asm.S` (`PATCH:44211`). Entry by `fxrstor` + `iretq` into code segment 0x33, the console's 32-bit user segment. [code `PATCH:41903,44248-44263`]
- One host thread is the guest CPU. Guest threads are green threads on it, switched by rewriting the frame. [docs `docs/dev/xbe-switch-in-process.md:17`]
- Leaving the guest:
  - Kernel calls: a **far call through a gate** back to 64-bit code, no signal. [code `PATCH:43310`, `PATCH:44211ff`]
  - Privileged instructions, ports, page faults: signals. Interrupts: a `SIGUSR2` kick. [code `PATCH:41921,43408,43972`]
  - Hot device registers: after a number of faults (`NC_MMIO_GATE_HITS`) the instruction is replaced by a jump to a stub that uses the gate. Before that, titles took 9,000 to 37,000 device faults a second. [docs + code `PATCH:68125-68160,68236`]
- `rdtsc` is replaced and scaled to 733.33 MHz. [code `PATCH:41924,43205`]
- TLS: the host keeps `fs`; the guest's `fs:` accesses are rewritten to `gs:`, whose base is set by `sysarch(AMD64_SET_GSBASE)`. [code `PATCH:43573,43766`]
- Thread layout: guest CPU on logical processors 0-1 (core 0 alone), decoder on 2-3, renderer on 4-5, sound on 6-7, the rest on 8-12. The title can use processors 0-12. [code `ps5/src/platform/ps5_priority.cpp:109-172`]
- Pinning the guest to one logical processor was worse: system work there stopped it for 8-22 ms. [docs `ps5/src/platform/ps5_priority.cpp:121-126`]
- `clock_gettime` is replaced for the whole title, RADV included, by a version on the processor's counter. [code `ps5/tools/link-title.sh:17,128-133`]

## 8. Audio, input, storage

- Sound: xemu's MCPX APU, output through `sceAudioOut`, 48 kHz, 256-sample grains from a ring; silence on underrun, counted. [code `ps5/hakux/apu/out_ps5.c:40-110`]
- Input: `scePad` for up to 4 players with vibration and light bar, USB keyboard, microphone input for the headset. [code `ps5/src/platform.c:35-52,153-226`, `ps5/src/platform/ps5_keyboard.cpp`]
- Storage: data folder with the Xbox hard disk as a **folder tree**, plus caches, states and covers. Disc images, compressed images, extracted folders and network shares through its own file layer (`ps5/src/platform/vfs`). [code; docs `README.md`]
- Save data: files in the data folder, 10 save-state slots, save sync. [docs]
- **Write throttling.** The console limits a title's writes to internal storage after a burst, per process. Measured: own 16 MiB writes 192 MiB/s for 1280 MiB, then 32, 27, 12 MiB/s. The broker right after wrote 4096 MiB at about 200 MiB/s. USB has no such budget (82-90 MiB/s). [docs `docs/dev/open-work.md:84-94`]
- Broker protocol: 40-byte requests, bodies up to 64 MiB, 64 handles, operations open/write/read/truncate/sync/close/unlink/copy. Only paths below the data and external mounts. Ends after 10 idle minutes. [code `ps5/broker/protocol.hpp:46-110`, `ps5/broker/payload/main.cpp:12-15`]
- Cost of the detour: 163.7 MiB/s in 16 MiB messages, 3.56 ms round trip for 4 KiB. Good for bulk, poor for small random writes. [docs `docs/dev/open-work.md:88-91`]

## 9. Packaging, logs, tests, CI

- Build recipe is complete: fetch and patch hakuX, SDK fork at a pinned revision, Mesa patches, link, convert, sign. [code `ps5/tools/*.sh`, `ps5/tools/setup-sdk.sh:24`]
- The link step refuses imports that no stub defines, since such an import is null at run time. A check worth copying. [code `ps5/tools/link-title.sh:221-226`]
- Releases are ZIP files with SHA-256; the title has an updater. [docs; code `ps5/src/platform/ps5_update.cpp`]
- Logs: boot log with the previous one kept, crash log with registers and stack, tagged lines documented in `docs/dev/debugging.md`. [code `ps5/src/platform/ps5_crash.cpp`, `ps5_bootlog.cpp`]
- Tests: 16 PC suites (patches, settings, shares, updater, broker, save sync, storage, present, UI and others). The front end is only type-checked on the PC. [code `tests/run-pc-tests.sh:29-46`]
- CI runs those PC tests. The console title is not built in CI. [code `.github/workflows/pc-tests.yml`]

## 10. Reusable for a common runtime

All of these are GPL-3.0-or-later with the 7(b) line unless noted, so the runtime must be GPL-3.0 where they are linked in, and must show the attribution.

| Piece | Where | Value |
|---|---|---|
| Core seam | `ps5/src/core/ogbox_core.h` | Pattern for a guest interface: configure, start, take frame, set pad, state |
| Write broker | `ps5/broker/`, `ps5_broker.cpp`, `ps5_wbremote.cpp` | Shared storage service for every guest; a separate process, so its licence does not spread over the protocol [inferred] |
| Native 32-bit CPU back end | `PATCH:40805-47173` | Gate, signal frames, TLS handling; also a model for 32-bit Windows code |
| libc.prx takeover, high eboot base | `ps5_takeover.cpp`, `ps5/ld/ps5-pie.ld` | For any guest that needs the low 4 GiB |
| Executable memory note | `dsp_jit_mem_ps5.c` | Rules for a JIT on the console |
| GPU wait, clock wrappers | `ps5_gpuwait.c`, `ps5_clock.c` | Belong in the shared RADV build |
| Mesa patches | `ps5/patches/mesa-27/` | 120 Hz, VRR, HDR10, buffer from several ranges; check each header for the licence |
| Thread layout | `ps5_priority.cpp` | Starting values for a shared scheduler policy |
| Import check | `link-title.sh:221-226` | Build safety |

## 11. Losses against native

- CPU: guest instructions at full speed. The losses are at the borders: signals for faults, removed step by step by gate stubs. No overall percentage is given anywhere. [code; inferred]
- Host sleep granularity: a 1 ms sleep takes 10-18.9 ms. This cost frames until the waits were made awake, which in turn costs a core's time. [docs `ps5_gpuwait.c:7-12`]
- GPU: a frame copy between two devices plus an upload, by default. [code `present_host.c:159-168`]
- Uploads: guest RAM is copied to the GPU by default. [code `PATCH:25000`]
- Memory: 128 MiB for a 64 MiB guest; 1 GiB flexible budget requested; up to 1 GiB for upscaled textures if enabled. No total for a running title is documented. [code + docs, section 4]
- Speed reached: one title with a 120 fps modification held 119.9 fps on the console. [docs `docs/releases/v1.0.9.md`]

## 12. Surprises, and what a design must not assume

1. The name "broker" does not mean a GPU or memory broker. No project here shares a GPU device between processes.
2. Guest addresses are host addresses. This guest needs the **whole low 4 GiB of its process**, including 0x80000000. It cannot share a process with another guest that wants low addresses. [inferred from section 4]
3. Read+execute is execute-only, and a wrong read kills the process without a signal. A crash handler never sees it.
4. `mprotect` can fail with ENOMEM because the map has too many pieces. Any write tracking must check the result and have a fallback.
5. An RWX `mmap` that succeeds proves nothing. Run a probe.
6. Short sleeps are not short.
7. A title restart is the normal way to end a guest. The launcher must keep its state outside the process and must expect the display mode to be lost.
8. Write speed collapses after about 1.3 GiB per process. Shader caches, logs and dumps count against the same budget. [second sentence inferred]
9. A 1 GiB flexible budget works in param.json for this title. Whether that is taken from the direct-memory total was not settled.

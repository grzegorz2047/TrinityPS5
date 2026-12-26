# AnyPS5 — analysis for the common PS5 runtime

Version read: commit `d44ec1f647189b1f43cf9071d251c0aef08756d7` (26 Dec 2026, shallow clone, one commit). Read only; nothing was built or run.
Paths are relative to `AnyPS5` (local clone). Shortcuts: `KDEBT` = `docs/dev/debt/libkernel.md`, `ARCH` = `docs/dev/ARCHITECTURE.md`, `AGCD` = `core/libs/prx/libSceAgcDriver`.
Marks: **[code]** read in code, **[docs]** only in the repository's documents, **[inferred]** my conclusion.
A console value in this report is the repository's record of somebody's measurement. We did not repeat any of them.

## 0. Short answer

- Direction: **PS5 program -> PC**. It is the opposite of our runtime. Nothing here starts on a console.
- The value for us is its knowledge log `docs/dev/debt/*.md` (about 22,700 lines including `ENVIRONMENT.md`): call by call, what a real PS5 answered, on which firmware, in which kind of process, and what is still unknown.
- The most useful single fact: how the console counts page-table entries (section 4.2).
- Licence: GPL-2.0-only for the project. Take facts and ideas, not code, if any part of our runtime is GPL-3.

## 1. What it does, direction, maturity

- A *relinker*: it reads a PS5 ELF and writes a native Linux ELF, Windows PE or macOS Mach-O file. That file links to reimplemented system libraries. The README says it is not an emulator. [docs] `README.md`; [code] `core/relinker/elfpatcher/src/{linux,windows,macos}`.
- Guest x86-64 code runs directly on the host CPU. Only the system libraries (`core/libs/prx/*`) and the shaders are replaced. [code]
- There is also a browser build of the converter (`core/relinker/wasm`, workflow `pages.yml`). [code]
- Maturity: very active and broad, and uneven. Unknown states throw a C++ exception instead of guessing; exports without an implementation resolve to a function that throws `NotImplemented`. [code] for example `AGCD/Unimplemented.cpp`; [docs] `docs/dev/debt/libSceAgcDriver.md:62-70`.
- Pull request numbers are above 32,000 and the repository carries agent instructions (`AGENTS.md`), so much of the work is probably machine-assisted. [inferred] Treat its "inferred" entries with care.

## 2. Licence

- `LICENSE` is the GPL version 2 text. `README.md:61` says "version 2 only", so the project is **GPL-2.0-only**. [docs]
- Most source files have no SPDX line. Files with one, in `core` and `tools`: [code, by search]
  - 30 files GPL-2.0-or-later, from shadPS4: `libSceFont`, `libSceFontFt`, `libSceAvPlayer`, `libSceVdecCore`, `libSceGameCustomDataDialog`, `libSceNp*`, `libSceGnmDriverForNeoMode/include`, `libSceVideoCoreServerInterface`.
  - 17 files Apache-2.0 WITH LLVM-exception, plus BSD-2-Clause and BSD-3-Clause files, mostly in `libc/src`.
  - 1 MIT file: `core/shader/recompiler/SpirvBackend/src/SpirvAlu/SpirvAluEmitterTranscendental.cpp`.
- Code adapted from WebRTC, WebKit and ICU keeps its upstream notice; the project rule is in `AGENTS.md:5`. winpthreads text: `core/libs/Winpthreads-COPYING.txt`.
- Submodules (`.gitmodules`), not fetched here: SDL2, FFmpeg build, Vulkan and SPIR-V headers and tools, glslang, VMA, LibAtrac9, opus, freetype, harfbuzz, tracy, mimalloc, jemalloc, zstd, ZArchive, curl, LibreSSL, ICU, cairo, SQLite, QuickJS and others. Each has its own licence.
- Consequence: GPL-2.0-only code cannot be combined with GPL-3 code in one program. The 30 "or later" files can be, but the upstream shadPS4 copy is the cleaner source. Measured facts (numbers, error codes, field order) can be used without copying text.

## 3. How it starts on the console

- It does not. Outputs are PC programs. [code]
- What the entry stubs establish for the guest `e_entry` is written down per host in `ARCH:49-58`: `rdi` points to an argument block (argc, argv, null) and `rbp` to a zero frame. The text says the console's own register contract is **not measured**. [docs]
- One detail for us: `sceSystemServiceLoadExec` replaces the running title with another executable. The project supports it as a program change (`docs/user/USAGE.md:901`). [docs] It is a candidate for "launcher starts guest", but behaviour on the console is not covered here. [inferred]

## 4. Memory: the part that matters most for us

### 4.1 Sizes

- Default model: direct memory 13824 MiB. Alternative behind a switch: 12736 MiB minus the configured flexible memory. Page 16 KiB. [code] `core/libs/prx/libkernel/DirectMemory/DirectMemory.hpp:12-14`
- Default flexible memory 448 MiB. [code] `.../DirectMemory/Export.cpp:63`
- 12736 - 448 = 12288 MiB agrees with 12 GiB measured inside one retail title. The entry itself calls the model unconfirmed. [docs] `KDEBT:94`
- The value is **per process**: on firmware 13.42 it comes from the sysctl `kern.app.memconf` and a dmem ioctl. [docs] `KDEBT:94`
- `sceKernelAvailableDirectMemorySize` returns EBADF until the process has touched direct memory. [docs] `KDEBT:91`
- A payload process has no flexible budget, so numbers from a payload do not carry over to an app. [docs] `KDEBT:88`
- In their model the segments of the executable and its modules count against the flexible budget (`KDEBT:89`). Whether the console charges anonymous `mmap` is unmeasured (`KDEBT:90`). [docs]

### 4.2 Page tables (new and important)

- Both sides report a pool of **8192 entries**. [code] `Export.cpp:801-808`
- Counting rule, reported as matching a payload process on firmware 13.60 [docs] `KDEBT:391`; same rule in [code] `DirectMemory.cpp:2514-2558`:
  - CPU: one entry for every 2 MiB granule that holds a committed mapping, with any protection, even none.
  - GPU: one entry for every 1 GiB region with a GPU-accessible mapping, **plus** one for every 2 MiB granule that is *not* a whole granule of direct memory at a 2 MiB-aligned physical address.
  - Several mappings in one granule count once. Reservations cost nothing.
  - The first GPU mapping of a process also takes 3 GPU entries and 1 CPU entry permanently.
- What follows for our allocator [inferred]:
  - A 2 MiB block that is whole, contiguous and aligned in both virtual and physical address costs no GPU entry. Small or misaligned blocks cost one each.
  - 8192 entries cover 16 GiB of densely used address space on the CPU side. Scattered 16 KiB or 64 KiB mappings run out far earlier.
  - Unmapping the CPU side of GPU-only memory saves CPU entries; protection "none" does not.
  - Reserve large ranges freely. Commit in 2 MiB blocks.
- `sceKernelGetPageTableStats(cpuTotal, cpuFree, gpuTotal, gpuFree)` gives the live numbers. Our memory manager should log it. [code] for the signature
- Conflict: KytyPS5 models 16384 entries per 64 MiB of tables. 8192 comes from a payload process. The value in an app with param.json keys is open. See section 12.

### 4.3 Mapping rules seen on consoles

- `mmap` with FIXED, EXCL, PRIVATE and ANON over an existing mapping **replaces it without an error** on firmware 12.02, where FreeBSD would refuse. Reported by a Wine port, not measured by AnyPS5. [docs] `KDEBT:128`. A reserve that relies on EXCL as an ownership check is unsafe. [inferred]
- Fixed ranges below 4 GiB are possible; a Xenia port placed code caches at 0x40000000 and 0x50000000 on firmware 13.60. [docs] `KDEBT:129`. Relevant for both Xbox guests.
- `sceKernelMprotect` skips unmapped gaps and returns 0. `sceKernelMtypeprotect` over flexible pages returns 0x8002002d and changes nothing. [docs] `KDEBT:181`
- Undefined protection bits are dropped (mask 0x3F7). In a payload process the CPU execute bit is **silently dropped** for flexible, direct and JIT memory; POSIX `mprotect` with write and execute leaves write only. [docs] `KDEBT:182`. Always verify the resulting protection.
- JIT shared-memory calls and their argument order: `KDEBT:184`, model in `.../DirectMemory/Jit.cpp`. [docs]
- Memory types: 0-9, 11, 15 and 16 accepted, 10 gives EACCES, 127 and -1 give EINVAL. [docs] `KDEBT:125`
- Protection bits 0x100 and 0x200 belong to the ACP. [docs] `KDEBT:99`
- `sceKernelReleaseFlexibleMemory` keeps the range mapped with its contents, and a later fixed no-overwrite map through the `sceKernel` call fails with ENOMEM there (fw 13.60). So the no-overwrite flag of the `sceKernel` family works, unlike EXCL of plain `mmap`. [docs] `KDEBT:88`; the comparison is [inferred]
- Whether PS5 needs `sceKernelEnableDmemAliasing` before mapping one physical page twice is unverified. [docs] `KDEBT:15`
- PRT apertures: get and set by index exist. [code] `Export.cpp:830-845`
- Batch calls: entries with operations 0 map direct, 1 unmap, 2 protect, 3 map flexible, 4 change type and protection; processing stops at the first error and reports how many were done. [code] `Export.cpp:847-880`
- Automatic memory (AMM): 256 GiB address range plus a 32 GiB multi-map range in the model; console addresses unknown. [docs] `KDEBT:66`

### 4.4 Host side

- Linux: all direct memory is one sparse memfd with file offset = physical address, and GPU imports share one buffer object per 64 MiB. Released pages stay committed and are zeroed on reuse. [docs] `docs/dev/debt/changes/direct-memory-zero-view.md:5`
- Page tables for that second view cost about 27 MiB for 13.5 GiB. [docs] same line

## 5. GPU

- It interprets the PM4 command stream of the guest and issues Vulkan. No RADV-specific path, no WDDM. [code] `AGCD/Execution/src/Pm4.cpp`
- Threads: one packet worker decodes and prepares draws; a committer thread records them, with explicit tracking of the ranges each draw writes. [docs] `ARCH:149`
- Memory choices are concentrated in one `MemoryPolicy` chosen once per device class (integrated, discrete with large BAR, discrete, NVIDIA on Windows, other), with overrides by environment variable and one log line. [code] `AGCD/Graphics/include/MemoryPolicy.hpp`; table in `ARCH:170-199`

Console facts that help us submit and present correctly:

| Topic | Fact | Source |
| --- | --- | --- |
| GPU | gfx1013, not a plain gfx103x; some gfx10.1-only instructions exist | [docs] `docs/dev/HW_ORACLE.md:7-10` |
| Compute queues | IDs 0x20, 0x30, 0x40, 0x50, 0x57 and 0x58 accepted from inside a title (fw 13.40); 0x1F crashes inside the driver | [docs] `docs/dev/debt/libSceAgcDriver.md:59` |
| GPU clock | `COPY_DATA` source 9 and `RELEASE_MEM` data select 3 are the same counter, about 100 MHz | [docs] same file `:363` |
| End-of-pipe event | data holds queue and context; the context is the last dword of `RELEASE_MEM`, 28 bits | [docs] same file `:115` |
| Buffer descriptor | type 1 faults the GPU on every access; types 2 and 3 ignore stores and leave load results unchanged (fw 12.20) | [docs] `docs/dev/debt/shader.md:54` |
| Register buffers | occupied slot gives 0x80290010 and changes nothing | [docs] `docs/dev/debt/libSceVideoOut.md:24` |
| Unregister | the set on screen is refused with 0x80290009, also after flips went idle (fw 12.02); closing the port then works | [docs] same file `:28` |
| Flip rate | 0, 1, 2 only (measured on a PS4 Pro, PS5 open) | [docs] same file `:16` |
| 120 Hz | output mode 15 needs a declaring app (attribute3 bit 0x40, inferred) and a 1080p output in that test; it runs at 119.88 Hz | [docs] same file `:31` |
| VRR status | 80-byte structure; bytes 48-53 gave 48, 60, 60 on a 120 Hz screen | [docs] same file `:23` |

- CPU flips are not known to wait for the graphics queue on the console. The document names our case: a RADV window-system thread waits on the frame's fence first. [docs] `docs/dev/debt/libSceVideoOut.md:40`. Keep that wait.

## 6. Shader path

- RDNA2 machine code -> decoder -> structured control flow -> own SSA representation -> optimisation and resource plan -> SPIR-V. [code] directories `RdnaDecoder`, `ControlFlow`, `Translation`, `Optimization`, `SpirvBackend` under `core/shader/recompiler`
- Our guests are DXBC, DXIL, Xenos and NV2A, so the decoder is of no direct use. The cache is.

Shader cache:

- Header: magic, format version, compiler source version, key and payload sizes, a hash of each. Any mismatch rejects the entry. [code] `core/shader/recompiler/ShaderDiskCache.cpp:174-179, 1836-1849`
- Format version is 127, so the format changes often. [code] `ShaderDiskCache.hpp:21`
- The *compiler source version* is generated by the build (`ShaderCacheVersion.cmake`), not typed by a person. A changed translator cannot read old results. [code]
- Device probe results and switches that change the output are part of the key. [code] `ShaderDiskCache.cpp:2612-2627`, `SwitchKey` in the header `:59`
- Three kinds of entry: finished variants, resource plans, specialised modules. [code] `ShaderDiskCache.hpp:63-95`
- Lookup order: memory, read-only prebuilt packs (sorted hash index), writable cache, compiler. [docs] `ARCH:144`
- Housekeeping: total cap 10 GiB by default, the active version plus one older version kept. [docs] `docs/dev/ENVIRONMENT.md:122-123`; [code] `ShaderDiskCache.cpp:2363`

Pipelines:

- A separate **pipeline journal** records each built pipeline with its modules and recipe, under a content hash that is equal in every run. At the next start half the CPU threads rebuild them while the title loads. [docs] `ARCH:145`
- Limits: 1024 MiB, last 4096 entries. Replayed pipelines enter at the least-recently-used end and never push out the title's own. [docs] `ARCH:145`
- The replay reads modules from the file one entry at a time, so memory holds only what is being built. [docs] `ARCH:145`. This suits our 12 GB limit. [inferred]
- With graphics pipeline libraries a draw waits only for the fast link; an optimised link follows in the background and replaces it. [docs] `ARCH:160`
- Shader preparation starts when the title registers the shader, on a pool of half the CPU threads; a draw waits only for its own. [docs] `ARCH:147-153`

## 7. CPU, threads, signals

- Native execution. Instructions an Intel CPU lacks are rewritten during conversion (`--to-intel`, `--to-avx`). [code] `core/relinker/codegen/src/Amd64OnlyConverter.cpp`; [docs] `docs/user/USAGE.md:189-192`
- On Windows, leaf functions that use the System V red zone get a frame, because an exception delivered on that thread would overwrite it. [docs] `USAGE.md:214`. We have the mirror problem: Windows code under a System V kernel. Signal frames on the console skip the 128-byte red zone, and Windows code does not expect one, so that direction is harmless. [inferred]

Facts from consoles (payload process unless noted):

- New threads start with **MXCSR 0x9fc0**: denormals flushed and treated as zero (fw 12.70). [docs] `KDEBT:33`; the project sets it in [code] `core/libs/prx/libkernel/Pthread/src/Thread.cpp:1211`. Windows and Xbox code expects 0x1f80. Set it explicitly for every guest thread. [inferred]
- Default thread stack is 64 KiB; minimum 16 KiB. [docs] `KDEBT:115`
- Priorities 256-767, and 896-959 for the setters; a new thread attribute reads 700. Lower is stronger in FreeBSD's scheme. [docs] `KDEBT:117-118`; the last sentence is [inferred]
- Scheduling policies 1 and 3 only; inheritance 0 or 4. Any affinity mask is accepted by the attribute. [docs] `KDEBT:115`
- `_umtx_op` (the basis for fast waits): normal mutex, condition and rwlock operations follow FreeBSD 11 with small differences; the owner is the `scePthreadGetthreadid` value; a priority-protected mutex gives EINVAL. [docs] `KDEBT:103`
- Destroying a held rwlock returns 0 and leaks it. [docs] `KDEBT:105`
- Waiting on a condition with a mutex the thread does not own gives EPERM. [docs] `KDEBT:106`
- Event queue: a level-triggered user event stays reported until cleared. [docs] `KDEBT:148`
- `sysctl` reports 16 processors and 139,888 pages of 16 KiB. [docs] `KDEBT:43`

## 8. Audio, input, storage, save data

- Audio: `sceAudioOutOpen` in a payload accepted port indices 1, 2, 3, 7, 8, 255 and -1 on the main type; which lengths and rates the PS5 accepts is not measured. [docs] `docs/dev/debt/libSceAudioOut.md:126-127`. Use 256 frames at 48 kHz, the documented safe case of the older system. [inferred]
- Volume range 0-32768 per flagged channel, otherwise 0x80260009. [docs] same file `:131`
- AudioOut2 context memory: 61196 + 2912 x ports bytes, independent of queue depth and grain. [docs] same file `:227`
- HDMI bitstream output exists as its own call family with fixed frame counts. [docs] same file `:107`
- Pad: a payload on firmware 13.60 could not open a pad port (error 0x809b0081, which the log uses for "unknown user"), while a payload on 11.60 with a logged-in user opened other port types. So a pad needs a valid logged-in user; whether it also needs an app process is open. [docs] `docs/dev/debt/libScePad.md:65, 72, 124`; conclusion [inferred]
- `scePadSetVibrationMode` before `scePadInit` gives 0x80920005. [docs] same file `:72`
- Asynchronous file reads (APR) and memory commands (AMM) run on separate queues with separate workers. A single queue deadlocks, because memory commands advance the counters the reads wait on. [docs] `ARCH:114-118`
- Priorities of APR are independent queues; inferred from one title that stalls otherwise. [docs] `KDEBT:63`
- Save data is a host folder; this teaches nothing about mounting real save data on the console. [inferred]

## 9. Packaging, logs, tests, CI

- **Hardware oracle** (`tools/hw-oracle/`, manual `docs/dev/HW_ORACLE.md`): runs a few lines of RDNA assembly on a real AMD GPU, one input row per lane, up to 16 result words. All float modes must be named. [docs] `HW_ORACLE.md:1-65`
  - Linux through HSA, Windows through the HIP runtime that ships with the AMD driver. [docs] `:14-36`
  - A PS5 booted into Linux is supported: it requires target gfx1013 and chip ID 0x13fc, and rejects the similar BC-250 (0x13fe). [docs] `:140-154`
  - The same body can run through their recompiler on Vulkan, and a script compares both. [docs] `:156-185`
  - Useful to us for checking RADV/ACO results against the real chip. [inferred]
- **Library oracle** (`tools/library-oracle/`): replays calls recorded on a console by a third project against their own libraries and compares the answers. [code] `library_oracle.py:18-31`
  - The recordings are pinned by commit and SHA-256. Families: agc, agcbuild, kernel, kernelx, libc, nethttp, posix, rtc, userservice. [code] same lines
  - Known differences are listed with a reason in `known.tsv` (43 rows: 37 diff, 4 throw, 2 skip). [code]
  - Pattern worth copying: a small probe records real answers once; a test then guards our wrappers. [inferred]
- **Validation gate** (`tools/vulkan_validation_gate.py`): builds a baseline and a candidate commit, runs the same tests with the Vulkan validation layer at least twice (default), and compares the messages. It turns the shader cache off and proves that the layer was loaded. [code] `:19-29, 414-426`
- **Trace**: capture of a window of frames or seconds into a compressed JSON file; `trace_timeline.py` renders a stand-alone HTML page, with frame marks and the count of lost events. [code] `tools/trace_timeline.py:17-25`; [docs] `docs/dev/BUILD.md:615-680`
- The capture summary stores commit, dirty flag, all switches, GPU, driver, OS, CPU and memory. [docs] `BUILD.md:621`. Two runs can then be compared honestly.
- **Run report**: one JSON file per run, at most 64 KiB, with stage reached, average frame rate, stop reason; unknown values are null, never guessed. [docs] `docs/run-report.schema.json`
- **Crash data**: the last 16 submissions of each queue with their first 512 dwords are kept and printed at a crash; optional ring of the last 65,536 semaphore operations. [docs] `docs/user/USAGE.md:965`, `docs/dev/TRACING.md` (`APS5_TRACE_SYNC`)
- **Log**: asynchronous writer with a time-limited flush of 2 seconds at exit and abort, so a crash cannot hang in the logger. [docs] `ARCH:210-217`
- **Performance bisect**: searches commits for the first one that lowers the median frame rate; stops when repeats vary by more than 3 %. [docs] `docs/dev/PERFORMANCE_BISECT.md`
- **Game patches**: text file with target, address, expected and new bytes; conversion fails if the expected bytes differ or ranges overlap; the output carries a manifest. [docs] `ARCH:61-64`, `USAGE.md:342`
- CI: Linux, Windows (with an extra MSYS2 job) and macOS builds, sanitizers with a list of known failures, convention checks, import evidence. [code] `.github/workflows/*.yml`

## 10. What we can reuse

| Piece | How | Licence consequence |
| --- | --- | --- |
| Page-table counting rule and 2 MiB alignment rule | design input for our memory manager; verify first with a small probe in our app | fact, free |
| Error codes and argument rules (video out, audio, threads, memory) | table in our system-interface layer, each with source and "verified by us" flag | fact, free |
| Debt-log format: claim, firmware, process type, what is open, when it closes | copy the habit | idea, free |
| Library oracle | write our own probe and replay | idea, free; the recordings belong to another project whose licence I did not check |
| Hardware oracle | use as a separate tool, outside our binaries | GPL-2.0-only tool; running it does not affect our code |
| Shader cache header, generated compiler version, prebuilt packs, pipeline journal | re-implement from the description | idea, free |
| One `MemoryPolicy` object with a log line | re-implement; our classes are "PS5 app", "PS5 payload", "PC" | idea, free |
| Bounded flush, submission ring, run report | re-implement | idea, free |
| Source code itself | avoid | GPL-2.0-only blocks a mix with GPL-3 parts |

## 11. Cost against native

- CPU code is native, so the cost sits in the GPU path: command decoding, copies of guest buffers, write tracking and shader variants. [inferred]
- Draw inputs are read in place where the driver allows it; NVIDIA and AMD on Windows get copies. [docs] `ARCH:170-199`
- Snapshots of read-only draw inputs are capped at 64 MiB; larger ones are bound in place. [docs] `docs/dev/debt/changes/perf-agc-moved-over-cap-in-place.md:5`
- A buffer copied 8 times becomes resident: 64 KiB-16 MiB each, at most 32 ranges and 256 MiB. [docs] `ARCH:165`
- Sleeps of 1 ms or less end early when a GPU batch or flip completes, at most 8 times in a run of sleeps. [docs] `docs/dev/debt/changes/perf-libkernel-missed-sleep-wakes.md:5`. It is a cheap trick for titles that poll. [inferred]
- I found no table of total overhead against a console or a native build. I did not search all 3,452 change notes for single numbers.

## 12. Surprises and what a design must not assume

1. **Payload and app differ.** Most of the measurements come from payload processes, and the entries repeat that a title process may differ. Flexible budget, execute permission and direct memory size are per process. Every probe of ours must record which kind it ran in.
2. **The page-table pool size is open.** 8192 entries (AnyPS5, measured in a payload) against 16384 per 64 MiB (Kyty's model). One call in our own app settles it. Compare with and without the param.json keys.
3. **The PS5 GPU is gfx1013.** Results from a desktop RDNA2 card are strong hints, not proof. The shader log marks most items "gfx1013 not measured".
4. **A successful return does not mean the call worked.** `mprotect` drops the execute bit and returns; `mtypeprotect` can refuse; FIXED with EXCL can overwrite. Query after changing.
5. **Default floating-point mode is wrong for our guests** (0x9fc0). This gives silent numeric errors, not crashes.
6. **Default thread stacks are 64 KiB.** Any library that creates its own threads with default attributes is at risk.
7. **You cannot unregister the buffers that are on screen.** Changing guests inside one process needs close and reopen of the port, or separate processes. [inferred from section 5]
8. **Kernel calls depend on firmware.** Entries cite 4.03 to 13.60 and versions differ. Keep firmware in every log header.
9. Not settled here: console register state at program entry, need for dmem aliasing, accepted audio lengths, order of CPU flips against the graphics queue, highest compute queue ID.

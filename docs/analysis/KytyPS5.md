# KytyPS5 — analysis for the common PS5 runtime

Version read: commit `d3e325159e5ce6cdb580c6f6b360430489fd0cda` (2 Dec 2026, shallow clone, one commit). About 180,000 lines in `src`. Read only; nothing was built or run.
Paths are relative to `KytyPS5` (local clone). Shortcuts: `MEM` = `src/kernel/memory.cpp`, `PIPE` = `src/graphics/host_gpu/renderer/pipeline`, `CACHE` = `src/graphics/host_gpu/renderer/cache`.
Marks: **[code]** read in code, **[docs]** only in documents or comments, **[inferred]** my conclusion.
Kyty is a model of the console. Its numbers mostly come without a source, so they are strong hints, not measurements.

## 0. Short answer

- Direction: **PS5 program -> PC**. It is an emulator-like layer. It does not run on a console.
- Best value for us: a compact, readable model of the PS5 memory budget, including how `param.json` keys move memory between flexible memory, page tables and direct memory.
- Second: the shader cache design with a warm-up at start.
- `tests/TrinityTests.cpp` has nothing to do with our projects. "Trinity" is the code name of the PS5 Pro. See section 9.
- Licence: GPL-2.0-only. Take facts and ideas, not code, if we combine with GPL-3 parts.

## 1. What it does, direction, maturity

- Loads PS5 ELF files into a PC process, runs the x86-64 code natively, replaces system libraries, and translates the GPU command stream and shaders to Vulkan 1.3. [code] `src/loader`, `src/libs`, `src/graphics`; Vulkan version in `graphicContext.h:20`
- Hosts: Windows and Linux; macOS on x86-64 (also under Rosetta 2 with MoltenVK) is experimental. [docs] `README.md`
- It is a heavily modified version of the older Kyty project. PS5 only. Active, and several titles reach gameplay by its own list. [docs] `README.md`
- A fork that targets an Xbox console is listed in the README. [docs] Not examined.

## 2. Licence

- `LICENSE` is the GPL version 2 text; the README says `GPL-2.0-only`. [docs] So the project is **GPL-2.0-only**.
- Most source files carry no SPDX line. Exceptions: [code]
  - `src/loader/guestInstructionPatcher.cpp:1-2` and its header, and `src/graphics/host_gpu/shaders/fault_buffer_process.comp:1-2`: shadPS4, **GPL-2.0-or-later**.
  - `src/common/alignment.h:1-2`: CC0-1.0.
- The original Kyty code is MIT; the notice is in `LICENSES/Kyty-MIT.txt`. The old upstream files are therefore available under MIT, but not the changes made here. [inferred]
- Third party (`.gitmodules`, `3rdparty`, CMake downloads): SDL3, FFmpeg build, VMA, SPIRV-Tools and headers, fmt, spdlog, tracy, xxHash, LibAtrac9, nlohmann_json, imgui, openal-soft, FidelityFX API, stb, cpuinfo, winpthread, xbyak, zydis, zstd, ZArchive.
- Consequence: no copying into a program that contains GPL-3 code. The shadPS4 parts can be taken from their upstream under "or later".

## 3. How it starts on the console

- It does not. It is a PC program, `kyty_emulator`, with a directory, an ELF file or an archive as input, plus a Qt launcher. [code] `src/main.cpp:20-135`, `src/launcher`

## 4. Memory (most useful part)

### 4.1 The budget

Constants in [code] `MEM:56-75`, with the explanation in the comment at `MEM:64-66`:

| Item | Value |
| --- | --- |
| Total for a title | 12800 MiB (12.5 GiB) |
| Fixed cache, always taken | 64 MiB |
| CPU, GPU and AMM page tables | 64 MiB **each** included for free |
| Table memory above 64 MiB per kind | taken from the title, 1:1 |
| Flexible memory, default | 448 MiB |
| Extra on PS5 Pro in Pro mode | 1216 MiB (`MEM:950`) |

- Direct memory = 12800 - 64 - extra tables - flexible. With defaults: **12288 MiB**. [code] `Initialize()`, `MEM:938-964`
- This equals the 12 GiB that AnyPS5's log records from inside a retail title, so the model fits one console value. [inferred]
- Table capacity: one 4 KiB table maps 2 MiB, so 64 MiB gives 16384 tables, or 32 GiB of densely used address space per side. [code] `MEM:62, 70, 1963`

`param.json` keys that the model reads [code] `src/loader/systemContent.cpp:182-188`:

| Key | Unit | Effect in the model |
| --- | --- | --- |
| `kernel.flexibleMemorySize` | bytes | flexible size; direct memory shrinks by the same amount |
| `kernel.cpuPageTableSize` | bytes | CPU table memory; below 64 MiB has no effect |
| `kernel.gpuPageTableSize` | bytes | the same for the GPU |
| `amm.pagetableMemorySizeInMib` | MiB | the same for automatic memory |

- Bit 22 of `attribute3` declares Pro support. [code] `systemContent.cpp:613-615`
- For our "both walls" problem [inferred]:
  - Lowering `flexibleMemorySize` gives direct memory back 1:1.
  - Raising `cpuPageTableSize` by 64 MiB costs 64 MiB and doubles the CPU entries, if the console works like this model.
  - Setting a table size below 64 MiB gains nothing here.
  - All three statements need one measurement each in our app.

### 4.2 Page-table accounting

- Counted per range as the number of 2 MiB regions it touches, separately for CPU protection bits and GPU protection bits. [code] `MEM:458-475`
- `sceKernelGetPageTableStats` returns totals and free entries. [code] `MEM:1949-1979`
- Running out has no effect: the count is reported, no mapping is refused. [code] No other use found than the statistics at `MEM:3384-3410`.
- This is cruder than the rule in AnyPS5, which is based on a console measurement: there a GPU region of 2 MiB that is whole and aligned in physical memory needs no entry of its own, and pages with protection "none" still count for the CPU. Prefer the AnyPS5 rule, and use Kyty's for the budget.
- Totals conflict too: 16384 here, 8192 measured in a payload process there. **Not settled.**

### 4.3 Who owns memory

- Five owners: address ranges (`VirtualRanges`, `MEM:201`), direct memory (`PhysicalMemory`, `:638`), flexible memory (`FlexibleMemory`, `:699`), the memory pool (`PooledMemory`, `:738`), and the host address space (`memoryAddressSpace.inc`). [code]
- One shared host object backs all guest memory; every mapping is a view of it, so two addresses can show the same page. [code] comment near `MEM:2290`. Windows commits the whole object at start; Linux uses a memory file. [code] `memoryAddressSpace.inc`
- A start-up self-test checks that 16 KiB aliases work on a host with 64 KiB granularity. [code] `MEM:894-933`. Good habit: prove the memory tricks at start and stop with a clear message. [inferred]

### 4.4 Rules of the calls, as modelled

| Call | Rule | Source [code] |
| --- | --- | --- |
| Allocate direct | 16 KiB units, first fit inside a search window; nothing free gives EAGAIN | `MEM:2054-2090` |
| Map direct | execute permission refused with EACCES; unallocated physical range gives ENOMEM | `MEM:2190-2331` |
| Map flags | 0x10 fixed, 0x80 no overwrite (conflict gives ENOMEM), 0x400 direct-memory compatible, 0x400000 no merge, bits 24-31 alignment as a power of two | `MEM:1503-1513, 2197-2198` |
| Release direct | plain form skips gaps, checked form gives ENOENT; both unmap every mapping of the range | `MEM:2155-2188` |
| Default address | search starts at 0x200000000 | `MEM:771, 1505` |
| Range names | at most 32 bytes | `MEM:1504` |
| Protect | rounded to 16 KiB, holes skipped | `MEM:2951-2998` |
| Batch map | 0 map direct, 1 unmap, 2 protect, 3 map flexible, 4 change type | `MEM:3006-3080` |
| Memory pool | expand and commit in 64 KiB units, reserve aligned to 2 MiB, no execute | `MEM:3099-3295` |
| PRT aperture | three, 16 KiB pages, between 0x0f00000000 and 0xfc00000000 | `MEM:879-882, 1628` |
| Protection bits | CPU 1, 2, 4; GPU 0x10, 0x20; further read bits 0x40, 0x100 and write bits 0x80, 0x200 | `MEM:56-60, 113-114` |

- The **memory pool** is the system's own answer to many small commits: address space reserved in 2 MiB steps, 64 KiB blocks moved in and out with one batch call. A candidate for our sparse textures and streaming heaps. Table cost per commit must be measured. [inferred]
- The modelled extended range for automatic memory is 512 GiB at 0x080000000000. [code] `src/kernel/memory.h:45-46`. AnyPS5 uses 256 GiB plus 32 GiB. Not settled.
- Automatic memory can be mapped into and out of PRT ranges by command records, executed by the memory engine without a kernel call per page. [code] `MEM:2347-2448`. Interesting for sparse resources, unproven outside retail titles. [inferred]
- When host memory fails, the program ends. The guest gets kernel errors only from the model. [code]

## 5. GPU

- One command-processor thread on a reserved CPU core interprets PM4 packets in software for all queues. [code] `src/graphics/guest_gpu/graphicsRun.cpp:410-420`
- Queues: 1 graphics and 56 compute (7 pipes with 8 queues), compute numbers start at 0x20. [code] `graphicsRun.h:48-52`. It agrees with AnyPS5's console check of 0x20 to 0x57 (0x58 also accepted there).
- A queue blocked on a memory wait is parked and tried again after 100 microseconds. [code] `graphicsRun.cpp:451`
- `RELEASE_MEM` data select: 1 = 32-bit, 2 = 64-bit, 3 = clock, 5 = GDS; five interrupt modes. [code] `graphicsRun.cpp:918-990`
- Occlusion query results: 16 depth-block pairs, bit 63 marks ready. [code] `graphicsRun.cpp:1063-1064`
- Suspend point: flush, clean caches, reset state. [code] `graphicsRun.cpp:530-540`. A long-running app on the console must reach such points, or a suspend request can hang. [inferred]
- Shader code address: 256-byte aligned, 48-bit. [code] `src/libs/agc.cpp`, around line 650
- Indirect register packets are 5 dwords; Pro mode sets one more bit in the user-config variant. [code] `agc.cpp:808-860`

Video output [code] `src/graphics/presentation/videoOut.cpp:46-73, 103-143`:

- 16 buffers, 16 queued flips, 4 attribute sets per port.
- Buffer index -1 blanks the screen, -2 shows black.
- Flip mode 1 waits for vertical sync, 4 allows several flips per sync.
- Events: flip 0, vertical blank 1, pre-vertical-blank 2, mode change 8.
- Refresh codes: 3 = 59.94 Hz, 13 = 119.88 Hz.

Keeping CPU and GPU memory in step:

- Write tracking through host page protection: 4 KiB pages, 4 MiB regions, 2^44 bytes of address space. [code] `src/graphics/host_gpu/regionDefinitions.h:12-16`, `memoryTracker.h`, `pageManager.h`
- Buffers in 16 KiB pages with an address table for shaders; the GPU writes missing pages into a fault buffer, and the CPU fills them later. [code] `CACHE/bufferCache.h:32-44`, `CACHE/faultManager.h`
- Textures and buffers are collected by least recent use when video memory passes a threshold. [code] `CACHE/textureCache.cpp:144-151, 2142-2199`, `CACHE/bufferCache.cpp:257-263, 668-676`
- On our unified memory most of this copying is unnecessary. Only the change detection for data that must be converted (tiling, formats) remains. [inferred]

## 6. Shader path

- RDNA2 code -> decoder -> control-flow graph with a structurizer; when that fails, a dispatcher loop is used -> own SSA form -> passes (constants, dead code, resource tracking) -> SPIR-V. [code] `src/graphics/shader/recompiler/ShaderRecompiler.cpp:40-60`, `frontend`, `ir`, `backend/spirv`
- The fallback is a sound principle: an odd shader becomes slow, not missing. [inferred]
- **Two-level key**: a program key (stage, code hash, user-data count, static state), and below it several modules by *resource specialization*, that is by those descriptor properties that change the code. The resource plan is evaluated per draw. [code] `PIPE/pipelineCache.h`

Disk cache:

- Off by default; only in release builds and not while debug dumps are on. [code] `PIPE/pipelineCache.cpp:180-190`
- One file per title: `_PipelineCache/<title>.shaders`. [code] `:189`
- The header holds a build stamp made from the program file's time, the SPIR-V profile and a memory limit. Any difference discards the whole file. [code] `PIPE/pipelineSerialization.cpp:46-66`
- Records are appended: module, pipeline key, tessellation layout. Each is zstd-compressed with sizes and an XXH3 checksum. A damaged tail is cut off. [code] `:41, 119-125, 214-215`
- A separate thread writes. [code] same file
- **Warm-up** at start loads all records and builds all pipelines in parallel before the title runs. [code] `pipelineSerialization.cpp:140-260`, called at `pipelineCache.cpp:403`
- The driver's own pipeline cache is saved next to it with a signature and hash, from time to time, through a temporary file and rename. [code] `pipelineCache.cpp:470-570`
- At run time a new shader is compiled on the command-processor thread, so the frame stalls. [code] `GetProgram` at `pipelineCache.cpp:289-392`; stall [inferred]

What to take: append-only file with checksums, temporary file plus rename, full warm-up behind a progress screen. What to avoid: a file time as version, because every update throws everything away. AnyPS5's generated compiler version is better. [inferred]

## 7. CPU, threads, exceptions

- Guest code runs natively; the loader patches it. [code] `src/loader/runtimeLinker.cpp`
- Thread-local storage: guest reads of `fs:[0]` become reads through `gs`, because the host owns `fs`. On Windows the pointer sits in a TLS slot of the thread block (0x1480 + 8 x slot); on Linux the `gs` base points to it. [code] `runtimeLinker.cpp:904-960, 1029`
  - We have the mirror image: Windows guests want `gs` as thread block, while the PS5 system wants `fs`. The two do not collide. [inferred]
- Instructions that some PC processors lack are replaced (`extrq`, `insertq`, `rdpid`, `clzero`, `monitorx`, `rdtsc`). [code] `src/loader/guestInstructionPatcher.cpp:126-160`
- **Time-stamp counter: 1.6 GHz on the console**, and some titles hard-code it. [docs] comment at `src/kernel/pthread.cpp:167-171`. Our guests must get their own rate through the emulated clock calls, not from raw `rdtsc`. [inferred]
- Threads in the model: stack default 1 MiB, minimum 16 KiB; first stack 2 MiB with its top at 0x7efff8000; 256 thread-local keys; 4 destructor rounds. [code] `pthread.cpp:84-92`. AnyPS5's log gives 64 KiB as the console default, so Kyty's 1 MiB is a host choice. [inferred]
- Access faults: a vectored handler on Windows; SIGSEGV, SIGBUS and SIGILL handlers elsewhere. They serve write tracking first and crash reports second. [code] `src/common/hostException.cpp:225-255`; order [inferred]

## 8. Audio, input, storage, save data

- Audio output: 32 output and 8 input ports; formats 0-7 (16-bit and float; mono, stereo, 8 channels); a target latency of 40 ms; a "mix to main" attribute 0x20000. [code] `src/libs/audio.cpp:27-32, 109-110, 860-900`
- Further audio libraries: AudioOut2, Audio3D, NGS2, and the hardware decoder interface AJM. [code] `src/libs/libAudio2.cpp`, `audio3d.cpp`, `ajm`
- Pad: button masks and error codes are listed compactly in [code] `src/libs/controller.h:19-43`. A history of 64 states; DualSense triggers and haptics over USB or Bluetooth on the PC. [code] `dualSenseHaptics.cpp`, `dualSenseBluetooth.cpp`
- Fast file reads (AMPR/APR): [code] `src/libs/libAmpr.cpp`
  - command buffers of up to 64 MiB with records for read, wait, write and memory commands (`:529-565`);
  - 256 shared 32-bit counters, of which a title may write the first 128 (`:640-641`);
  - separate engines for files and for memory commands, each with priorities (`:1108-1123, 1188-1230`);
  - reads run in 4 MiB pieces through a bounce buffer (`:562, 1244-1296`).
- For us it is a map of the interface. Whether plain threads with normal reads are fast enough on the console was not examined. [inferred]
- Save data: folders `_SaveData/<title>/<name>/<user>` on the PC, mounted as a path for the guest. [code] `src/libs/libSaveData.cpp:30, 315-334, 535`

## 9. Packaging, logs, tests, CI

- CI: one GitHub workflow for Windows, Linux and macOS with a compiler cache; the program can update itself from official releases with a SHA-256 check. [code] `.github/workflows/build.yml`, `src/launcher`
- Tests: 86 `add_test` entries in `CMakeLists.txt`, about 65 files in `tests/`. They cover the memory tracker, page manager, address allocation, shader decoder, control flow and resource tracking. [code]
- Tools: Tracy, RenderDoc, dumps of shaders and command buffers, spdlog log files. [code]

**`tests/TrinityTests.cpp`** (131 lines; added to `virtual_memory_allocation_tests` at `CMakeLists.txt:779`, run as `trinity_mode` at `:915`): [code]

- It is a unit test for **PS5 Pro mode**. "Trinity" is the platform's code name for the Pro and appears in system call names such as `sceKernelIsTrinityMode`.
- First part: five combinations of the start option for Pro and the `attribute3` value. Pro mode is on only when the option is set **and** bit 22 is present. Then all queries must agree: the kernel call, the hardware call, the operation mode (3 for Pro mode, 2 otherwise), the graphics library query, and one bit in the register packet.
- Second part: the budget with flexible 3072 MiB, CPU tables 128 MiB, GPU tables 0 (raised to 64) and AMM tables 96 MiB. Expected memory: 12800 + 1216 - 64 - 96 MiB. Flexible comes off that to give direct memory. It then allocates and maps the last 16 KiB.
- It is unrelated to TrinityX360, TrinityXSX or TrinityPS5. To avoid confusion, never use bare "Trinity" as a prefix for symbols near system calls. [inferred]
- Useful fact: if our app sets bit 22, a Pro may offer about 1.2 GiB more. Model value, not measured by us.

## 10. What we can reuse

| Piece | How | Licence consequence |
| --- | --- | --- |
| Memory budget with `param.json` keys | first version of our planner; confirm by measurement | fact, free |
| Table of flags, errors, units (4.4) | compare with our calls | fact, free |
| Owner split: address ranges, direct, flexible, pool | structure for one memory manager with several guests | idea, free |
| Test that computes the expected budget from the keys | write our own, same principle | idea, free |
| Append-only shader file with checksums and warm-up | re-implement | idea, free |
| Program key plus resource specialization | compare with our shader keys | idea, free |
| Memory self-test at start | re-implement | idea, free |
| shadPS4 files (instruction patcher, fault shader) | take from upstream if needed | GPL-2.0-or-later, fits GPL-3 |
| Any other source code | do not copy | GPL-2.0-only |

## 11. Cost against native

- The repository has no table of overhead against a console. [code, as far as searched]
- Visible cost places [inferred from code]:
  - one software command processor for all queues;
  - 100-microsecond polling of blocked queues;
  - page faults for write tracking;
  - copies between guest memory and video memory;
  - shader compilation on the command thread;
  - bounce buffer for file reads.
- On the console with RADV the first four are avoidable: real queues, real waits and one shared memory.

## 12. Surprises and what a design must not assume

1. **Page tables are part of the same budget.** Asking for more table memory reduces the title's memory. Mapping style is a memory cost, not just a speed question.
2. **Flexible and direct memory share one pot.** A large unused flexible size is lost direct memory.
3. **"Trinity" means PS5 Pro** in this ecosystem.
4. **Execute permission is refused for direct memory** in the model (EACCES). Generated code needs another path. AnyPS5's log adds that payload processes silently lose the execute bit.
5. **One physical page can have several addresses**, and releasing it removes them all. Our manager must know every alias before it releases a block.
6. **Two emulators, two answers**: default direct size (12288 MiB here, 13824 MiB in AnyPS5's default), page-table entries (16384 against 8192), size of the automatic range (512 GiB against 256 + 32 GiB). Neither may be used without a check.
7. Not settled from this code:
   - what the console does when page tables run out; the model never refuses;
   - whether a jailbroken home-screen app gets the same keys honoured;
   - whether table memory really comes off 1:1;
   - whether the memory pool saves table entries.
   One small probe in our own app answers the last three: read `sceKernelGetDirectMemorySize`, `sceKernelConfiguredFlexibleMemorySize` and `sceKernelGetPageTableStats` with two or three sets of keys, then again after a series of mappings.

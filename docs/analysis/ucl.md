# ucl: analysis for TrinityPS5

Version read: commit `21d9c8486a72d5b7195903c8687ac110f16dd0d6` (2026-12-25), workspace version 0.2.0. The TrinityXSX pin points at the same commit.
Marks: **[code]** read in the source, **[docs]** stated in a document or comment, **[inferred]** my conclusion.
Paths are relative to the repository. `src/` means `crates/ucl/src/`. Nothing was built or run; every behaviour below is read, not observed.

## 0. Smoke test on a Windows PC without a game

Ordered from cheapest to most complete.

| # | Command | What it proves | Needs | Source |
|---|---|---|---|---|
| 1 | `ucl --version` (`-V`) | exe loads; prints version, exit 0 | nothing | `src/main.rs:134-137` |
| 2 | `ucl --help` (`-h`, or no argument in a terminal) | exe loads; prints usage, exit 0. An unknown command prints the same text with exit 2 | nothing | `src/main.rs:143-150`, text `:23-73` |
| 3 | `ucl prewarm-recipes --help`, `ucl pso-precompile --help` | sub-command parsers | nothing | `src/main.rs:115-127`, `src/shaders.rs:114`, `src/shaders/prewarm_recipes.rs:453` |
| 4 | `ucl library <empty folder> --list` | catalogue scan without UI; prints "Skipped folders: 0", exit 0 | any folder; also creates shader cache folders | `src/main.rs:97-99`, `library/menu.rs:3497-3514` |
| 5 | `ucl library --list` | the same over the saved folder list (created if missing) | writes the library's settings file | `src/main.rs:96`, `library/menu.rs:3517-3523` |
| 6 | `ucl library [folder]` | the controller UI in a window | GPU, a person at the screen | `src/main.rs:95`, `library/menu.rs:3497` |
| 7 | `ucl inspect <ucl_testtitle.exe> [--json]` | PE parser, import resolver, HLE registry | the built test title | `src/main.rs:109-112`, `src/inspect.rs:1-60` |
| 8 | `ucl shaders tests/data/dxil`, `ucl disasm <shader file>` | shader container and RDNA2 decoder | a shader file | `src/main.rs:113-114`, options `src/shaders/options.rs:88-132` |
| 9 | `ucl run <folder> -- --hello` | **the full path**: launcher, child host, loader, TLS, kernelx, D3D12.X, DirectStorage, audio, present | test title folder, GPU with SM 6.6, DXC | `src/main.rs:100-108`; recipe in `crates/ucl/tests/e2e.rs:280-330` |
| 10 | `ucl run --in-process <folder> -- --hello` | the same in one process, **the form the PS5 uses** | as 9 | `crates/ucl/tests/e2e.rs:245-277`, `src/launcher.rs:466-477` (`run_host_here`) |
| 11 | `... -- --hello --present-seconds N` | presents every frame for N seconds, so a person or a capture can see it | as 9 | `tests/testtitle/src/main.rs:720-727` |
| 12 | `scripts/test.ps1` or `cargo test --workspace` | unit and integration tests | Rust toolchain; GPU tests skip themselves | `.github/workflows/ci.yml:1-12` |

How to make the folder for 9-11 **[code]** (`crates/ucl/tests/e2e.rs:246-258`): copy `tests/data/testgame` (a `MicrosoftGame.config` and `data\hello.txt`), then add `ucl_testtitle.exe` and `testgame_mw.dll` from the build output of `cargo build --workspace`. Set `UCL_DATA_ROOT` to a scratch folder so nothing goes to `%LOCALAPPDATA%\UCL` (`src/launcher.rs:11-17`).

Pass criteria **[code]**: no stdout line starts with `[FAIL]`, the text `ucl_testtitle: done, failures: 0` appears, exit code 0 (`crates/ucl/tests/e2e.rs:272-275`). The exit code is the number of failed checks (`tests/testtitle/src/main.rs:728-730`). The title fails its own check when `--hello` is missing (`tests/testtitle/src/main.rs:225`). The game folder must be unchanged (`crates/ucl/tests/e2e.rs:276`).

Limits:
- The test title imports console DLLs and cannot start without UCL (`tests/testtitle/Cargo.toml`). **[docs]**
- CI leaves out both end-to-end runs: the runner has no `System32\xgameruntime.dll` (Gaming Services) and only a software GPU, where the title's real-GPU, sparse and memory checks fail (`.github/workflows/ci.yml:7-12`). **[docs]** A smoke test on a PC therefore needs a real GPU and Gaming Services.
- A CPU without AVX2, FMA, BMI and so on ends with code 2 unless `UCL_SKIP_CPU_CHECK` is set (`src/launcher.rs:390-399`). **[code]**
- `scripts/smoke.ps1` needs `-Game` (`scripts/smoke.ps1:14-15`). It can point at the test title folder, but was written for real titles. **[code]**
- `ucl run` prints a preflight (DXC, XGameRuntime, shader model, mesh shaders, wave width) before the title starts (`src/preflight.rs:1-5`). There is no command that runs only the preflight; `ucl inspect` does not touch the GPU. **[code]** A small `ucl caps` command would be the most useful addition for a common host. **[inferred]**
- Switches useful for an unattended run: `UCL_RUN_SECONDS=N` (`src/host.rs:827`), `UCL_STOP_FILE=path` (`src/hle/d3d12x/gpu_watchdog.rs:474`), `UCL_PREPARE=0` (`src/hle/d3d12x/present/preparation.rs:49`), `UCL_NETWORK=0` (`src/hle/offline_network.rs:65`), `UCL_ACTIVITY=1` (`src/hle/d3d12x/memory_report.rs:14`), `UCL_ADAPTER=...`.
- The TrinityXSX repository also holds two MIT sample titles under `samples/`.

## 1. What it is

- A compatibility layer in Rust that runs titles built for Xbox Series consoles (and some Xbox One and plain D3D11 console builds) as an ordinary Windows x64 program. Direction: guest console API → Windows API. **[docs]** `src/main.rs:23-26`, **[code]** `src/host.rs:200-245`.
- There is no CPU emulation: the console CPU is x86-64, so the title's code is mapped and executed natively. **[code]** `src/loader.rs:1-2`, `src/launcher.rs:419-468`.
- HLE modules are tables from function name to address; the routing decides which imported DLL goes to which module, and what is not implemented falls back to the real Windows export of the same name. **[docs]** `src/hle/mod.rs:1-5`, `src/hle/kernelx.rs:1-5`.
- Two graphics back ends: `real` (default, genuine PC D3D12 objects with extended vtables) and `null` (renders nothing). **[docs]** `src/hle/d3d12x/mod.rs:1-8`.
- Maturity **[inferred]**: broad and fast-moving. The 0.2.0 tree has a large test suite, but much behaviour is a switch with a default chosen from single-title runs.

## 2. Licence

- Workspace: `GPL-3.0-or-later` (`Cargo.toml:8`, inherited at `crates/ucl/Cargo.toml:6`, `tests/testtitle/Cargo.toml`, `tests/testgamedll/Cargo.toml`). `LICENSE` is the GPL-3 text. **[code]** The Rust, script and TOML files carry no SPDX headers, so "or later" rests on the Cargo manifests alone. **[code]**
- Ported or generated third-party code, all compatible with GPL-3.0-or-later:
  - XMA1/XMA2 decoder ported from FFmpeg, LGPL-2.1+ (`src/hle/xma2/mod.rs:8-13`).
  - BCPACK decoder ported from another project under GPL-3.0 (`src/hle/bcpack/decoder.rs:3-4`). The comment does not say "or later", and the `THIRD_PARTY.md` it points to is not in the repository, so this file may bind the whole to version 3. **[inferred]**
  - Tiling tables generated from AMD addrlib in Mesa, MIT (`src/gpu/tiling_tables.rs:1-2`); RDNA2 instruction tables from AMD's ISA XML, MIT (`src/gpu/rdna2_spec.rs:1-3`).
  - WinDurango (LGPL-3.0) is reference only, no code taken (`src/hle/kernelx.rs:6`, `AGENTS.md:97`). **[docs]**
- `library/` is the library UI from TrinityXSX, which that repository's README calls MIT; compiled into the exe the result is GPL. **[docs]**
- Consequence: UCL cannot be linked with a GPL-2.0-only work. A common host must load it as a separate program, which Wine does anyway. **[inferred]**

## 3. How it starts

- UCL has no PS5 build. It is a Windows exe; on the console it runs under Wine, started by the TrinityXSX runner. **[code]** `src/launcher.rs:466-477`; see TrinityXSX.md.
- PC, two processes: `ucl run` resolves the folder, reads `ucl.toml`, writes `cache/boot.json` and starts itself again with `UCL_HOST` pointing at that file (`src/launcher.rs:302-417`, `:479-542`). The child is created suspended, put into a kill-on-close job, then resumed. **[code]**
- PS5, one process: `--in-process` calls the same `host_main` directly, after changing the current directory and overriding the command line the title sees (`src/launcher.rs:472-477`). When the title calls ExitProcess the launcher ends with it, so its summary is lost (`:466-471`). **[code]**
- The library starts titles in process as well (`library/menu.rs:3477-3495`, `:3535`, `:3563`). **[code]**
- Host order (`src/host.rs:129-260`): boot record, log, benchmark start, config to environment, import inspection, debug tools, RAM budget and telemetry, shader preparation, then loader and entry point. **[code]**
- Xbox One D3D11 titles and plain Windows programs switch off D3D12.X, the unified memory windows and sparse memory (`src/host.rs:206-245`). **[code]**

## 4. Memory

UCL never calls a console memory function. Everything comes from `VirtualAlloc`, the Rust heap or D3D12; on the PS5 these end in Wine's direct memory and in RADV. **[inferred]** from the absence of such calls and `src/alloc_guard.rs:3-5`.

| Consumer | Size and default | Under Wine | Source |
|---|---|---|---|
| Unified memory aperture | 4 windows of 4 GiB; 8 or 16 with `UCL_HEAP_WINDOWS=1` and `UCL_UMA_WINDOWS` | same | `src/gpu/uma.rs:6-12,31-35` |
| Coherent window (committed, CPU and GPU see one copy) | sized from the title's earlier need, `UCL_COHERENT_MB` overrides | up to a third of RAM, at most one window; 256 MiB headroom | `src/gpu/uma.rs:1315-1360,1391-1424` |
| Sparse window 0 | 4 GiB | 1280 MiB (`UCL_SPARSE_WINDOW0_MB`) | `src/gpu/uma.rs:157-160` |
| Sparse windows 1 and 2 | 4 GiB each | 3584 MiB (`UCL_SPARSE_WINDOW_MB`) | `src/gpu/uma.rs:161-164` |
| GPU-view windows (16-window layout) | 6 × 4 GiB of address space | same (`UCL_VIEW_WINDOW_MB`) | `src/gpu/uma.rs:43-47,165-168` |
| UCL arena pool | 64 MiB in window 0 | same | `src/gpu/uma.rs:248` |
| Render targets and UAV textures | shared 64 KiB pages in pooled heaps | pool of 256 pages (16 MiB) instead of 1024 | `src/hle/d3d12x/vram.rs:14-24`, `vram/levels.rs:8-14` |
| Lazy streamed textures | off on PC | up to 8192 live, from 512 KiB | `vram/levels.rs:67-83` |
| Sparse upload staging | 64 MiB | 32 MiB | `src/hle/d3d12x/sparse.rs:70-75` |
| Texture uploads in flight | 512 MiB soft | 64 MiB soft, 256 MiB hard | `src/hle/d3d12x/title_textures/queue_uploads.rs:267-276` |
| Driver blob cache in RAM | per machine | 32 MiB | `src/hle/d3d12x/real/driver_blobs.rs:204` |
| Small textures | 4 MiB heaps, 4 KiB units, opt-in | same | `src/hle/d3d12x/small_tex.rs:1-14,29` |

Key facts:
- **Sparse memory exists twice.** The title's page stays the CPU copy; what the CPU wrote is found by write watch and copied into GPU tiles before each submit (`src/hle/d3d12x/sparse.rs:10-15`). **[docs]** The coherent window exists because it is one copy, while sparse memory and video arenas are two (`src/gpu/uma.rs:1332-1337`). **[docs]** On a console with one memory this double copy is the largest structural waste. **[inferred]**
- Title physical pages are 64 KiB and get a home only at first use (`src/hle/kernelx/phys_pages.rs:13-20`). **[docs]**
- The authors know that page tables are a separate budget: the Wine defaults for windows and lazy textures are justified by "hardware CPU page tables", one per 2 MiB of address space (`src/gpu/uma.rs:157-164`, `vram/levels.rs:67-83`). **[docs]**
- **Governor** (`src/hle/d3d12x/governor.rs`): on by default only for the PS5 adapter under Wine (`:51-60`), reads DXGI budget minus usage every 500 ms (`:77`), levels at 900, 600 and 300 MB free (`:63`), leaves a level after 1 s with 150 MB of margin. It assumes the driver reports the entire pool, including Wine's use, as its heap (`:8-13`). **[code]** RADV subtracts its own headroom from that figure, so "free" here is lower than the kernel's. See TrinityXSX.md.
- A 32 MiB ballast is released at UCL's first failed allocation, then the allocation is retried (`src/hle/d3d12x/governor.rs:93`, `src/alloc_guard.rs:6-11`). After that a failure ends the process. **[code]**
- An optional page table probe uses a private `NtQueryInformationProcess` class that only the patched Wine answers (`governor/page_tables.rs:9-33`, `:47-55`); off unless `UCL_PT_GOVERNOR` is set (`:58-64`). **[code]**
- PC-only budgets (`UCL_RAM_MB`, `UCL_LOCAL_BUDGET`) work with working-set and WDDM ideas that have no meaning on the console (`src/ram_budget.rs:11-15`). **[inferred]**

## 5. GPU

- The title receives real D3D12 objects whose vtable pointer is replaced by an extended copy: public methods go to the driver, console-only slots are implemented or logged (`src/hle/d3d12x/real.rs:1-13`). This depends on the vtable layout of the D3D12 implementation below, which is why vkd3d-proton needs a small patch. **[docs]** + **[inferred]**
- Command lists are PC command lists; an opt-in path converts lists that the title writes inline (`UCL_CONSOLE_LISTS=1`, compute only, `src/hle/d3d12x/console_list.rs:1-12`). **[docs]**
- Submit order is kept by a re-entrant lease per queue (`src/hle/d3d12x/queue_submit.rs:1-4`). Unsatisfied waits are held back on PC but not on the PS5 (`src/hle/d3d12x/deferred_queue.rs:353-364`). **[code]**
- Present: `PresentX` names the back buffer; UCL shows it in its own window (`src/hle/d3d12x/present.rs:1-7`). The frame clock is a thread of its own and is not tied to the monitor's vertical blank (`src/hle/d3d12x/frame.rs:12-14`). **[docs]**
- The PS5 is recognised only by the adapter name "PS5" (`src/hle/d3d12x/vram/levels.rs:652-656`). Renaming the Vulkan device in a common host would silently turn the governor and other PS5 defaults off. **[code]**
- Memory import: windows are opened as heaps with `OpenExistingHeapFromAddress` (`src/gpu/uma.rs:1-4`). The console driver must be able to import CPU memory. **[code]**

## 6. Shaders and pipelines

1. Source: RDNA2 machine code inside console containers, found at pipeline creation or in the title's packages.
2. Translation: a direct RDNA2 → DXIL translator is the default for compute, vertex and pixel; each stage falls back to HLSL plus DXC (`src/gpu/dxil/kernel.rs:49-71`). `UCL_DIRECT_DXIL=0|1|all`. **[code]**
3. The PC driver compiles the DXIL. On the PS5 that means vkd3d-proton (DXIL → SPIR-V) and ACO, so a shader passes four compilers: RDNA2 → DXIL → SPIR-V → NIR → GFX10. **[inferred]** The GPU of the console is close to the original target; most of this work undoes the previous step.
4. Descriptors: each 32-byte console slot lives in unified memory, with a PC descriptor beside it in one shared heap (`src/hle/d3d12x/console_heap.rs:3-17`). **[docs]**

Caches:

| Cache | Place | Key | Source |
|---|---|---|---|
| DXIL | `%LOCALAPPDATA%\ucl\dxil\<16 hex>.dxil`, `UCL_DXIL_CACHE` overrides | 64-bit hash of source, entry, profile and compiler | `src/gpu/recomp/dxc.rs:930-960,1043-1049,1342` |
| DXIL failures | `.err` files beside it | same | `dxc.rs:1266-1310` |
| Driver blobs | `*.pso`, `*.chain.pso`, `*.indirect-chain.pso` | DXIL, flags, samplers, node, generation, and a scope: adapter, driver, runtime, Agility version | `src/hle/d3d12x/real/driver_cache.rs:12,53-100,732-800` |
| Used pipelines, manifest, graphics records | per title and shared | record order of earlier runs | `src/hle/d3d12x/pso_manifest.rs:228`, `gfx_records.rs:1440` |

- Files are written to a temporary name and renamed (`dxc.rs:1408-1419`). **[code]** Driver blobs are skipped for compiles shorter than 15 ms, or 5 ms for compute (`driver_cache.rs:14-20`), and **are off by default on AMD** (`driver_cache.rs:700-711`), so on the PS5 the persistent cache is the one inside vkd3d-proton and RADV. **[code]** + **[inferred]**
- Async: a pipeline whose DXIL is not cached yet gets a stand-in; the real one is built by workers and used once ready; draws and dispatches wait by default (`src/hle/d3d12x/pso_async.rs:1-13`). **[docs]**
- Precompile: `ucl pso-precompile`, `ucl shaders --precompile / --prepare-corpus`, `ucl prewarm-recipes`; also before the title's entry point (`src/host.rs:257-262`). Titles are started without helper processes in one-process mode (`src/launcher.rs:474`). **[code]**

## 7. CPU, loader, threads, exceptions

- Own PE loader; under Wine it assumes 16 KiB host pages and gives sections that share a page the union of their rights (`src/loader.rs:186-205`). **[code]**
- Static TLS: a tiny carrier DLL per image is generated and loaded so that the system allocates the slot (`src/tls.rs:7-13`). This needs a writable cache folder and a working `LoadLibraryW`. **[docs]**
- Exceptions: function tables are registered for the mapped images, `RtlPcToFileHeader` is hooked, an unhandled filter writes the report (`src/eh.rs:1-7`). Hooks patch code, so memory must allow write then execute (`src/hooks.rs:15-45`). **[code]**
- Threads: pipeline workers 2 to 6 (`src/hle/d3d12x/pso_async/workers.rs:365-370`); DXC threads 2 to 4 under Wine, all but one core on PC (`src/gpu/recomp/dxc.rs:481-492`). The Wine limit is justified by kernel object limits and by duplicated compiler heaps. **[docs]** Huge pipelines (DXIL from 256 KiB) are limited to 1 in the background and 2 when wanted (`src/hle/d3d12x/real/compile_slots.rs:9-19,33-50`). **[code]**
- Fixed helper threads: governor, frame clock, activity sampler, stall watchdog, late release, split counter. **[code]** `src/host.rs:264-300,671`.

## 8. Audio, input, storage

- Audio: the system's XAudio2 2.9 with vtable patches; XMA is decoded in Rust, Opus through the Windows codec DLL loaded at run time (`src/hle/xaudio2.rs:1-13`, `src/hle/opus.rs:1-11`). TrinityXSX pins its own Opus library, so on the console the Windows codec is replaced from outside. **[docs]** + **[inferred]**
- Input: a GameInput implementation with one always-connected gamepad, sampled about every 4 ms from the first XInput controller, a PlayStation pad over HID, or keyboard and mouse (`src/hle/gameinput.rs:3-12`, `src/hle/playstation.rs:1-6`, `src/hle/kbm.rs:1-13`). **[docs]**
- Storage: the game folder is read-only; writes go to an overlay by copying the file first, deletes are recorded (`src/vfs.rs:3-8`). **[docs]** Per title: `logs cache overlay saves pls temp` (`src/launcher.rs:334`). DirectStorage is implemented on ordinary reads with parallel zlib and BCPACK decoding (`src/hle/dstorage.rs:1-13`). **[docs]**

## 9. Packaging, tests, diagnostics

- PC package in `packaging/ucl-start`; `Start-UCL.cmd -Check` checks that the program starts, not that it renders. **[docs]**
- Logs: `logs/ucl.log`, `ucl.prev.log`, `report.json`, `report.prev.json` (`src/launcher.rs:365-367`). A crash writes module and offset (`src/eh.rs:152-221`). **[code]**
- Tests: eight feature shards, end-to-end tests with the test title, CI on a Windows runner without a GPU (`.github/workflows/ci.yml`). A skipped GPU test still counts as passed (`:1-6`). **[docs]** A green CI therefore says nothing about rendering.
- Benchmark mode: `UCL_BENCH_SECONDS`, `UCL_BENCH_WARMUP`, `UCL_BENCH_OUT`, `UCL_BENCH_ID` (`src/host.rs:1030-1040`); `ucl-bench-compare` compares two results (`src/bin/bench_compare.rs:144-149`). **[code]**

### Settings

- `ucl.toml` per title (`src/config.rs:10-116`): console type, title memory, unified and coherent window size, graphics back end, window, input, `direct_dxil`, network, aliases, byte patches, and an `[env]` table that accepts only `UCL_*` keys (`src/config.rs:465`, `src/host.rs:187-202`). A variable from outside wins over the file. **[code]**
- Environment: a search finds about 600 distinct `UCL_*` names read by the code, about 525 without test and survey names. **[code]** (my count by pattern, not exact.) Groups:

| Group | Examples |
|---|---|
| Paths, start | `DATA_ROOT` `HOST` `DXC_DIR` `D3D12_DIR` `DXIL_CACHE` `ADAPTER` `DEVICE_TYPE` `SKIP_CPU_CHECK` |
| Memory layout | `UMA_MB` `UMA_WINDOWS` `HEAP_WINDOWS` `COHERENT_MB` `COHERENT_MIN_MB` `SPARSE_WINDOW0_MB` `SPARSE_WINDOW_MB` `VIEW_WINDOW_MB` `MIRROR_MB` |
| Budgets | `DMEM_GOVERNOR` `DMEM_GOVERNOR_MB` `DMEM_BALLAST_MB` `PT_GOVERNOR` `RAM_MB` `LOCAL_BUDGET` `VRAM_POOL_MB` `VRAM_TIER1_LAZY_MAX` `SMALL_TEXTURES` |
| Shaders, pipelines | `DIRECT_DXIL` `DIRECT_MESH` `ASYNC_PSO` `LAZY_PSO` `PSO_THREADS` `DXC_THREADS` `HUGE_PSO_CONCURRENCY` `PSO_DISK_CACHE` `PREPARE*` |
| Splitting, sync | `SPLIT_*` `TWO_PASS_*` `SCOPED_*BARRIERS` `INDIRECT_*` `GPU_WAIT_*` |
| Diagnostics | `ACTIVITY` `TRACE_*` `DUMP_*` `FRAME_DUMP` `DRED` `D3D12_DEBUG` `GPU_TIMES` `STALL_TRACE` `THREAD_DUMP_AT` |
| Unattended runs | `RUN_SECONDS` `STOP_FILE` `BENCH_*` `PRESS_AT` `PREPARE` `NETWORK` |

(each with the prefix `UCL_`.)

## 10. Reusable for a common runtime

| Piece | How | Licence effect |
|---|---|---|
| Whole `ucl-library.exe` | as a guest program under Wine, unchanged | separate program, stays GPL-3.0-or-later |
| `--in-process`, `boot.json`, exit code, `report.json` | ready contract between a host and a guest | none |
| Governor's level logic (`governor.rs`) | small, no title knowledge; move the measuring to the host and publish levels to guests | GPL-3.0-or-later if copied |
| Tiling tables, RDNA2 tables | generated from MIT sources; regenerate for MIT use | MIT |
| XMA decoder | useful for the Xbox 360 guest too | LGPL-2.1+ origin |
| Test title | the only end-to-end guest without commercial data | GPL-3.0-or-later |
| `library/` | portable folder scan and settings, but Win32 drawing and direct calls into `launcher::run_with` (`library/menu.rs:15-20,3483`) | MIT source |

## 11. Where time and memory are lost

- Two copies of sparse memory plus write-watch scans before each submit (section 4). No measured share found in the repository.
- Idle-GPU heartbeat: on the PS5 a title's menu ran at 33.5 fps with it and 47.7 without, p99 137 → 39 ms; now off there (`src/hle/d3d12x/gpu_awake.rs:14-15`). **[docs]**
- Coherent window: at 4 GiB it took most of 4.8-5.3 GB of shared GPU memory on a 16 GB PC (`src/gpu/uma.rs:1317-1323`). **[docs]**
- Compiles: DXC takes 0.1-0.7 GB per compile (`src/gpu/recomp/dxc.rs:471-480`); a driver compile of a 1-2 MB program takes minutes and about 1 GB on one PC driver (`compile_slots.rs:9-15`). **[docs]**
- Console, project notes (not in the repository): the lazy texture limit of 8192 is a guard for CPU page tables, and about 70 % of those textures were dead at the end of a long run of title A; each 4 GiB GPU-view window cost 2048 CPU page tables. **[docs]**

## 12. Surprises and warnings for a design

- UCL's idea of "free memory" is a driver statistic with a one-second delay. A common host should offer the real number. **[inferred]**
- PS5 behaviour hangs on two tests: "under Wine" and the adapter name. 56 non-test files ask "under Wine", so PC Wine gets most console limits too. **[code]** (search result)
- UCL's defaults assume that it owns the machine: a third of RAM for one window, multi-GiB address windows, its own ballast. Two guests at once, or a host with a big cache, break these assumptions. **[inferred]**
- Self-restart, helper processes and clean-up after ExitProcess do not exist in one-process mode; the host must collect the exit status itself. **[code]** `src/launcher.rs:466-471`
- Setting an environment variable is the actual configuration channel, and TrinityXSX profiles refuse `UCL_*` names, so on the console settings must go through `ucl.toml`. **[code]**
- The preflight warning "no XGameRuntime" is expected on many PCs; a smoke test must judge by the test title's lines, not by warnings. **[docs]** `crates/ucl/tests/e2e.rs:315-323`

Not settled: effective share of title memory in coherent against sparse windows on the console; whether all `UCL_*` switches still work; whether the BCPACK port's origin allows "or later".

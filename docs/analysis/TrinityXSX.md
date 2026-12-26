# TrinityXSX: analysis for TrinityPS5

Version read: commit `b82fc62ff46a4f030043b0054419523f9e338c26` (2026-12-25), 244 files.
Marks: **[code]** read in a source file or patch, **[docs]** stated in a document, commit message or comment, **[inferred]** my conclusion. **[notes]** is a sub-kind of [docs]: the project's private console notes, measured on one console, not in the repository.
Paths are relative to the repository. `PW/NNNN` means `patches/prospero-win/NNNN-*.patch`, `MESA/`, `SDK/` and `VKD3D/` the other patch folders, `WINE/NNNN` means `standalone/prospero-win-overlay/wine/patches/`; the number after the colon is the line in the patch file. Nothing was built or run.
The full sources of prospero-win, PS5_Mesa and the payload SDK are not in the repository. Claims about them come from patches only, except lines marked "(local copy)", which come from a patched RADV file found in the user's work folder outside the two repositories.

## 0. Who owns memory today

One process holds everything: runner, Wine, wineserver, driver, UCL and title. The kernel gives it one direct memory pool. There is **no common owner**: at least four allocators call the kernel separately, and two more sit on top.

| # | Owner | What it holds | How it takes memory | Page size | Reserve or limit | Out of memory | Source |
|---|---|---|---|---|---|---|---|
| 1 | prospero-win `pw_wine_dmem` | every anonymous Wine commit: title memory, UCL windows, Rust heap, DLL heaps | direct memory type 0x0c, mapped over a Wine reservation; clears through a temporary mapping first | 16 KiB; 2 MiB for the aligned inside of large commits | none; run table 32768 entries | commit fails; if the self-check fails, everything falls back to ordinary memory | PW/0008:180-304, PW/0016:505-524,556-624,686-700 |
| 2 | Wine's Unix-side heap | ntdll, server and win32u data | direct memory once (1) works, unless `WINE_PS5_HEAP_FLEXIBLE` | through (1) | 256 MiB headroom by default (`WINE_PS5_HEAP_HEADROOM_MB`, `_SPILL_MB`), then flexible memory | spills to flexible memory | PW/0016:410-426,695 |
| 3 | Payload SDK heap (`platform/src/heap.c`) | `malloc` of native modules, in practice RADV and its shader compiler | own segments of direct memory, 2 MiB pieces when no single range fits | 2 MiB pieces | 8 thread arenas plus 2 for large blocks (off in the SDK, RADV turns it on from 256 KiB) | returns NULL; C++ code ends in `bad_alloc` | SDK/0001:7-76, SDK/0004:5-22,55-60, MESA/0018 |
| 4 | RADV PS5 winsys | all Vulkan memory, sparse backing, zero block, mesh scratch ring (128 MiB) | own direct allocations, mapped for CPU and GPU in a fixed address region | 2 MiB granules, 16 KiB inside | up to 1024 pieces for a buffer; reports free memory minus **512 MiB + 5 % of the pool** | waits up to 2 s for freed buffers, then a Vulkan error | MESA/0002:7-22, 0004:14-22, 0014:9-37, 0016:80, 0017 |
| 5 | vkd3d-proton suballocator | D3D12 heaps and committed resources, upload and descriptor pools, idle command buffers | on (4) | 16 MiB chunks for small requests, 8 with `VKD3D_TRINITY_SMALL_CHUNK_MIB` | 32 uniform blocks, 256 idle command buffers unless limited | D3D12 error to UCL | VKD3D/0004-0006 |
| 6 | UCL | coherent, sparse and view windows, texture page pools, staging, compile workers | `VirtualAlloc` on (1), D3D12 heaps on (5) | 64 KiB tiles | governor 900/600/300 MB, 32 MiB ballast | frees ballast once, then ends | ucl.md section 4 |

Smaller holders **[inferred]**: video-out buffers, audio and thread stacks of the runner, and flexible memory for file mappings.

### Where they compete

- **Direct memory.** (1), (3) and (4) allocate from the same pool in no agreed order. The pool breaks into pieces: 1.4 GiB free in 177 ranges refused a 341 MiB image (MESA/0002:7-11); 913 MiB free in 281 pieces, the largest 48 MiB, refused a shader compile (SDK/0001:6-8). **[docs]** Three components now each contain their own "build it from 2 MiB pieces" code.
- **Free memory is reported wrongly on purpose.** RADV subtracts 512 MiB + 5 % so that Wine's commits do not starve (MESA/0014:6-9). UCL's governor reads that number as "free" and applies its own thresholds below it. With a pool of about 12.2 GB the governor reports about 1138 MB less than is free. **[code]** + **[notes]** So a gigabyte is left alone by accident.
- **Separate reserves that do not know each other:** RADV about 1.1 GB (a reported number, not held), Wine heap 256 MiB, UCL ballast 32 MiB, plus the unused rest in SDK arenas (730 MiB mapped for 368 in use, later 1,426 for 818; SDK/0004:9-12). **[docs]**
- **CPU page tables.** Notes from the console: the kernel charges one CPU table for each 2 MiB of address space with any mapping, whatever the protection, and superpages save GPU tables only. **[notes]** This contradicts the comment in `standalone/prospero-win-overlay/native/pw_page_tables.h:4-19`, which counts a block covered by one 2 MiB superpage as free of cost. A design should trust `sceKernelGetPageTableStats` (PW/0010:20-50), not the estimate.
- **Address space.** RADV uses a fixed region of 256 GiB from 0x4000000000 (local copy `radv_ps5_platform.c:152-153`; also `pw_page_tables.h:32-33`). Wine reserves 512 GiB from 64 GiB up, which contains it, so the driver's address hints were refused and buffers overlapped. **[notes]** Fixed locally, not in this commit. **[inferred]**
- **Kernel objects.** About 268 open files per process (WINE/0990), one kqueue per waiting thread before WINE/0993, three socket pairs per thread until the system limit is reached **[notes]**.

### What one memory manager would need **[inferred]**

1. One broker owns the pool, hands out 2 MiB blocks with an owner tag, and keeps one reserve.
2. Address map fixed at start: guest, driver, heaps. No component picks its own region.
3. Counters for free direct memory and free page tables, published to every guest, in place of the DXGI detour.
4. Reclaim callbacks in a set order: caches, idle command buffers, texture pools, then failure.
5. Allocators 1, 3 and 4 already isolate their kernel calls in one file each, so each can be moved onto a broker without touching its users.

## 1. What it is

- A packaging and integration project: it turns the Windows program UCL into one PS5 home-screen application with a game library. Direction: Xbox Series title → UCL (Windows API) → Wine → PS5. **[docs]** `README.md`
- Upstreams are fetched by pin (`pins.env`): UCL 21d9c848, prospero-win v0.3.0 (18115ce1), Wine 490f6d5d, vkd3d-proton f5210c14, dxil-spirv 5544e408, DXVK 3.2.1, DXC 1.10.2611, PS5_Mesa 01d70579, PS5_Vulkan 27f6d617, PS5_PayloadSDK 88d6e41e, SDK v0.50, Opus 1.6.1, Wine Mono 11.3.0, a privilege helper daemon b48b7d72, UFS2Tool b5307a60. **[code]**
- Maturity: the test title passes 51 of 51 checks on the console with 602 frames in 10.0 s; UCL's Windows suite on vkd3d-proton gives 982 passed, 1 failed, 45 ignored (`docs/STATUS.md`, dated 2026-11-25). **[docs]** Some smaller titles are listed as playable at about 60 fps; the largest one (title A) reaches its world but runs into the memory limit. **[docs]**, **[notes]**

## 2. Licence

| Part | Licence | Evidence |
|---|---|---|
| Own code: `library/`, launcher, most of `tools/`, configs, samples, docs | MIT | `LICENSE`, `standalone/LICENSE`, SPDX in `standalone/native/*.c`, `README.md:102` |
| `tools/build-radv-ps5.sh` | **GPL-3.0-or-later** by its SPDX line, although the README calls `tools/` MIT | `tools/build-radv-ps5.sh:2` |
| `tools/innoextract` | Zlib | `README.md:103` |
| `patches/prospero-win`, `patches/vkd3d-proton`, `standalone/prospero-win-overlay` | LGPL-2.1-or-later (SPDX in the overlay sources; `pw_page_tables.h` has no header) | `README.md:104` |
| `patches/ps5-mesa` | not stated; Mesa's own files are MIT, one new file says MIT | MESA/0015:275 |
| `patches/ps5-payload-sdk` | **not stated and not settled** | none found |
| `ucl.exe`, `ucl-library.exe` | GPL-3.0-or-later | `README.md:105` |
| `runtime/pw_runner.bin` | links the boilerplate's GPL-3.0-or-later start code | `standalone/README.md:187-189` |
| `eboot.bin` launcher | MIT code plus SDK stubs only | `standalone/README.md:184-187` |
| DXVK, DXC, Wine Mono, helper daemon | zlib; LLVM and Microsoft terms; LGPL and MIT; MIT | `README.md:106`, `standalone/README.md` |

I found no GPL-2.0-only part here. A GPL-2.0-only guest could not be linked with the runner or UCL; it would have to stay a separate executable started through LoadExec. **[inferred]**

## 3. Start on the console

1. The home screen starts `eboot.bin`: 52 lines of start code (`standalone/native/crt0.c:39`) and a 164-line launcher. It creates the data folder, copies the seed from the image, syncs the runtime, then replaces itself with `/app0/runtime/pw_runner.bin` through `sceSystemServiceLoadExec` (`standalone/native/launcher.c:16-17,68,84-85,117-157`). **[code]**
2. A failure writes a problem text, shows a notification and returns home (`launcher.c:73-79`, `trinityxsx_problem.c`). **[code]**
3. The runner loads Wine as PRX modules and starts the profile `trinityxsx-library`: `ucl-library.exe library C:\UCL\games` on a 1920×1080 desktop (`configs/trinityxsx-library.profile`). **[code]**
4. The library starts a title in the same process (`library/library_menu.rs:3477-3486`). Process creation is off on the console (`docs/STATUS.md:80`). Changing guest or restarting means LoadExec of the runner with flag files (`pc_launch.flag`, `restart.flag`; PW/0007). **[code]**

It needs a jailbroken console, an image mounter and elevated rights for the first sync; the launcher hands that step to the runner when it gets a permission error (`launcher.c:117-155`). **[code]**

`standalone/native/build_runner.py` links the runner above 4 GiB so that the low 4 GiB stays free for 32-bit Windows programs. **[code]**

## 4. Memory settings and kernel keys

- `sce_sys/param.json` has **no `kernel` keys**, so the defaults apply. **[code]** The build rewrites the prospero-win release's own file; whether that one has such keys was not checked.
- Notes from the console: default pool 12288 MB; `flexibleMemorySize` 256 with `cpuPageTableSize` 80 gives a pool of 12464 MiB and 20480 CPU tables; direct memory = 12864 − flexible − CPU tables − GPU tables. **[notes]** The keys are read at a cold start from the home screen. **[notes]**
- Execute rights are refused when direct memory is mapped, but granted later by `mprotect` (PW/0016:505-507). **[docs]**
- Order matters: memory was once mapped at its final address and cleared there, so another thread's first store could be erased; it is now cleared before mapping (PW/0016:6-26). Any new memory manager must keep this rule. **[docs]**
- Unbound sparse ranges point to one shared, writable 2 MiB zero block (MESA/0013:293-329). Writes to them do not fault and are visible to every other unbound range. **[code]**
- Opt-in packing for page tables: `RADV_PS5_PACK_SPARSE`, `_PACK_WIDE`, `_PACK_SMALL_BO` (MESA/0015, 0019), all off by default. **[code]**

## 5. GPU

- Vulkan through RADV with a PS5 winsys that submits through the console's AGC interface; linked as `libvulkan.prx` with prospero-win's recipe (`tools/build-radv-ps5.sh`, steps 4-8). **[code]**
- D3D12: UCL → vkd3d-proton → winevulkan → RADV. D3D11 and DXGI: DXVK. **[code]** profile `dll_overrides`.
- Reported device: RADV 26.2.0, D3D12 feature level 11_0, tiled resources tier 1, `maxBufferSize` 4 GiB − 4, mesh shaders yes, barycentrics no (`docs/STATUS.md`). **[docs]**
- The driver must keep a freed buffer until the GPU has finished: 4,179 of 8,423 frees still had submits queued (MESA/0004:19-22). **[docs]**
- Memory type 12 (0x0c), mapped CPU and GPU (local copy `radv_ps5_platform.c:340-341`).
- Mesh-shader output still hangs this driver according to the notes; UCL's vertex form avoids it. **[notes]**
- Present passes through Wine's win32u and the runner's video-out code; patches pause it while the menu is open and draw toasts into the swapchain (WINE/0987, 0992). **[code]**

## 6. Shaders and caches

- Path: RDNA2 → DXIL (UCL) → SPIR-V (dxil-spirv) → ACO. Caches: UCL's DXIL files, vkd3d-proton's pipeline cache in `C:\UCL\cache\trinityxsx-library`, Mesa's cache if enabled by environment. **[code]** profile; **[inferred]** for Mesa.
- A cached graphics pipeline that lost a stage counts as a miss (MESA/0005). **[code]**
- The library creates the cache folders itself (`library/library.rs:1750` and near). **[code]**

## 7. CPU and threads

- Native x86-64 with Wine's thread, exception and TLS code; host pages are 16 KiB while Windows programs expect 4 KiB. UCL's loader merges rights of sections that share a page (`docs/STATUS.md:93`). **[docs]**
- Thread alerts use a pool of condition variables, because one kqueue per thread ran out (WINE/0993). Page protection tables are built lazily (WINE/0994). **[code]**

## 8. Input, audio, storage

- Pad through the runner as XInput; keyboard and mouse over the network from a PC tool or a web page with a PIN (`tools/netinput-sender`, `pw_netinput*`, `pw_webinput*`); touchpad menu and HUD (PW/0005). **[code]**
- Audio in the runner's `pw_audio_ps5.c`, from prospero-win; built by `build_runner.py`. **[code]**
- Everything writable is under one folder in `/data/homebrew`, with the Wine prefix inside. The prefix seed is made on a PC because the console cannot create processes (`docs/STATUS.md:80`). **[docs]** Registry files can end up empty after a power-off and must be restored from the seed. **[notes]**

## 9. Packaging, deploy, logs, tests

- Image: UFS2 `.ffpkg`, 64 KiB blocks and 8 KiB fragments, checked with `fsck_ufs -n` before it gets its name (`standalone/image.py:57-125`). **[code]**
- `stage.py` still contains the folder and identity of one commercial title as defaults (`standalone/stage.py:17-20`); remove them for a common host. **[code]**
- Deploy: `tools/ps5_deploy_runtime.py` replaces the UCL exe by verified upload and rename, 30-60 s instead of a new image. **[docs]** in its header.
- Logs: `startup.log`, session logs, `last_exit.txt`, `active_launch.txt`; `tools/collect_ps5_logs.py` packs them, 16 MiB per file at most. **[code]**
- Benchmarks: `tools/ps5_bench.py` sends a queue, waits, compares with a baseline (exit 1 regression, 2 failed title). **[docs]** `docs/PERFORMANCE.md`
- CI: standalone tests, patch-apply checks, RADV build with an import and raw-syscall audit, UCL on Windows without a GPU, vkd3d-proton, package, image (`.github/workflows/ci.yml`). No console run in CI. **[code]**
- `tools/radv_pt` tests the driver's address packing on a PC with a simulated kernel. **[docs]** A good pattern for the memory broker.

## 10. What could move into a common host

**Unchanged, or with a new name and path constant:**

| Part | Note | Licence |
|---|---|---|
| `standalone/native/crt0.c`, `launcher.ld`, `trinityxsx_problem.c/.h`, `prefix_seed.c` | storage root and title id are constants | MIT |
| `standalone/native/launcher.c` | LoadExec target must become a table of guests | MIT |
| `pw_page_tables.h` and its test | as a diagnostic only; the CPU count is doubtful | unstated, treat as LGPL |
| `pw_netinput*`, `pw_webinput*`, `pw_toast*` | need the runner's hooks, no Wine types in `src/` | LGPL-2.1-or-later |
| `image.py` (block layout, fsck), FTP tools, `ps5_bench.py`, `collect_ps5_logs.py`, `pdbsym.py`, `radv_pt` | paths are constants | MIT |
| `patches/ps5-mesa`, `patches/ps5-payload-sdk`, `build-radv-ps5.sh` | one driver for all native guests | MIT / unstated / GPL-3.0-or-later |
| `library_art.rs`, `library_i18n.rs`, `compat.toml` | no UCL types found in their imports | MIT |

**Only with work:** `library.rs`, `library_menu.rs`, `library_web.rs` use UCL's `Config`, launcher and helpers (`library/library.rs:8`, `library_menu.rs:15,3477`, `library_web.rs:17`) and Win32 drawing; `library/README.md` says they are not a crate of their own. `stage.py` and `build_runner.py` are tied to the prospero-win release.

**Stay with the Wine guest:** `patches/prospero-win`, `wine/patches`, `patches/vkd3d-proton`, `profiles`.

## 11. Where time and memory are lost

- Driver heap: about 1.1 GB in title A, of which about 830 MB were 80 KiB command buffers and about 170 MB second copies of shader code; about 270 MB after fixes. **[notes]** The command buffer part is MESA/0021 and VKD3D/0006 (opt-in).
- Compiler peak: six compiles at once took about 2.3 GB for a short time. **[notes]**
- Title A stops at 12.1-12.3 GB of direct memory used. **[notes]**
- Budget query: walking the pool every 100 ms cost 2.6 % of a title's GPU thread; cached for 1 s now (MESA/0008:19-24). **[docs]**
- Split compute rounds: two switches cut title A's world frame from 21 s to about 0.7 s. **[notes]** Translation shape matters far more than Wine overhead.
- Address windows: one 4 GiB GPU-view window costs 2048 CPU page tables, 10 % of 20480. **[notes]**

## 12. Surprises, and what a design must not assume

- "Free memory" from Vulkan or DXGI is not the kernel's number.
- A 2 MiB superpage does not save CPU page tables, whatever the comments say. **[notes]**
- A second process is not available. Isolation between guests means replacing the process, so all shared state must live in files. **[inferred]**
- `UCL_*` variables cannot be set from a runner profile; only `PW_ DXVK_ VKD3D_ MESA_ GALLIUM_ ZINK_ RADV_ VK_` are accepted (`configs/trinityxsx-library.profile:2-3`). **[docs]**
- Important fixes can get lost between branches: PW/0016 was missing for some days and came back. **[notes]** A common host needs a run-time self-report of its patch set.
- The library exists twice: here as `library/library*.rs` and in ucl as `library/*.rs`, where four of six files are equal apart from line ends and two differ in a few lines (`library.rs` against `mod.rs`, the menu). Decide which one is the source. **[code]** (file comparison)
- Documents still speak of `patches/ucl` and `patches/dxil-spirv`; neither folder exists in this commit. **[code]**

Not settled: the licence of the payload SDK patches; kernel keys in the prospero-win release; the inside of `pw_wine_dmem.c` beyond the patched parts; whether audio and video-out buffers count against the same pool; how much memory each owner holds at the same moment (the counters in PW/0013 give kinds, not owners).

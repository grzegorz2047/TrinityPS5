# PSWloader: analysis for TrinityPS5

Version read: commit `9b0531812c7df4542d520b44fd0d6475997bbc60` (2026-12-25, "v1.4.15").
Marks: **[code]** read in source or a patch, **[docs]** stated by the project, **[inferred]** my conclusion.
Read only. It is **not** a candidate for this runtime: it replaces the console's system. Used for ideas.

## 1. What it is

- Stock Windows 11 on the bare console. A payload hands over to a UEFI firmware, which starts Windows Boot Manager; the console's own system is gone until the next restart. **[docs]** `README.md`
- So no homebrew app, no direct-memory pool, no Wine. Direction: PC software on console hardware. **[inferred]**
- Tested by its author on one model with system software 13.60; 10.00-13.60 are called stable, 8.xx-9.xx do not work. Needs Windows 11 Pro or higher and a second drive. **[docs]** `README.md`

## 2. Licence

- **PolyForm Noncommercial 1.0.0** unless a file says otherwise, the GPU port included. **[docs]** `THIRD-PARTY.md`
- Some drivers are GPL-2.0-only (`drivers/ps5gbe`, `drivers/ps5pwr`), the payload patch is GPL-3.0, `firmware/atom-host` is MIT. **[docs]** same file
- Consequence: PolyForm text cannot be combined with GPL parts. Ideas only, no code. **[inferred]**

## 3. Memory

- Memory is split at start: a video carve-out, by default 6 GiB on system software from 8.00 on and 3 GiB before, settable from 512 MiB to 6 GiB; Windows keeps about 8.7 GiB in the 6 GiB case. **[code]** `pswloader/pswloader-v1.3-from-upstream-14276a7.patch:1339-1370`
- The GPU also reaches ordinary RAM. The kernel driver was changed to report one shared budget of about 10-11 GB instead of two. **[code]** `gpu/ps5-uma-shared-vram-0.7.216.1231.patch`
- That patch removes a comment that warned against exactly this: a program that filled the shared budget overflowed the carve-out by up to 3.4 GiB and pushed out the memory the system runs on. **[code]** same patch
- A later driver patch goes the other way for large carve-outs and shows two heaps with their own budgets again, because the single number hid that the fast part was full. **[code]** `gpu/radv-wddm2-vram-budget-e52641e8.patch`
- **Lesson:** a budget that is wrong in either direction ends in lost devices. One owner must publish the measured number. It is the same mistake as in our Wine route, on another system. **[inferred]**

## 4. GPU and shaders

- D3D12 through vkd3d-proton on RADV, D3D11 through DXVK, OpenGL through Zink, under a Windows display driver derived from amdgpu-wddm. **[docs]** `THIRD-PARTY.md`, `gpu/NOTICE`. The same family as our Wine route.
- Feature level 12_2 is reported; variable rate shading is emulated. **[code]** `gpu/d3d12-dx12-ultimate-0.7.216.112.patch`, `gpu/vkd3d-generic-vrs-emulation-50789013.patch`
- vkd3d-proton's pipeline archive is flushed to disk after 64 stores or 2 s instead of after each store. **[code]** `gpu/vkd3d-batch-cache-flush-50789013.patch`
- System memory must be mapped cached for uploads on this chip, or the GPU reads stale lines. **[code]** comment in `gpu/radv-wddm2-vram-budget-e52641e8.patch`

## 5. Input, audio, storage, logs

- DualSense over Bluetooth, HDMI audio, internal and USB SSD, fan curves, a dashboard with health checks. **[docs]** `README.md`
- Rescue log: an empty text file on a USB stick turns on a start log on that stick. **[docs]** `README.md`, Troubleshooting. Simple and worth copying: it works when nothing else does.

## 6. Performance against native

- Windows code and drivers run without a translation of system calls, so it is the nearest thing to native for Windows programs on this hardware. No measured frame rates for the console in the repository. **[inferred]** / **[docs]**
- The Direct3D to Vulkan translation is the same as ours, so its GPU cost does not go away. **[inferred]**

## 7. What we take

| Idea | Use here |
|---|---|
| One published budget that is really measured | memory broker |
| Batched flush of the pipeline cache | shared cache rules |
| Rescue log switched on by a file | console stage |
| A version stamp on every part, checked at start | component manifests |

Not taken: any code, any firmware or driver part, the idea of replacing the system.

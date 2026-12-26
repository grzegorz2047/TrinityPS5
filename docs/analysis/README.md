# What the eight projects are, and what we take

Read on 2026-12-26 from shallow clones; nothing from them was built or run. Each report cites files and lines
and marks what was read in code, what only documents say, and what is inferred. Commercial titles are called
"title A" and so on. **Lines marked [notes] in the TrinityXSX report come from measurements on one console and
cannot be checked from the public repositories.**

| Project | What it really is | Direction | Licence | Role here |
|---|---|---|---|---|
| [ucl](ucl.md) | Xbox One / Series layer on Windows interfaces, Rust | Xbox Series -> Windows | GPL-3.0-or-later (one decoder may bind it to 3.0) | guest |
| [TrinityXSX](TrinityXSX.md) | UCL + Wine for PS5 + vkd3d-proton + RADV as one app | Windows -> PS5 | MIT, patches LGPL-2.1-or-later | base of the Wine runner, launcher, tools |
| [TrinityX360](TrinityX360.md) | Xenia Canary core with a native PS5 layer | Xbox 360 -> PS5 | GPL-3.0 | guest |
| [OGBox](OGBox.md) | hakuX core (native 32-bit code) with a PS5 front end | Xbox -> PS5 | GPL-3.0-or-later + 7(b) attribution | guest (chosen) |
| [XPSemu](XPSemu.md) | another port of the same hakuX core | Xbox -> PS5 | GPL-3.0-or-later | second reference |
| [PSWloader](PSWloader.md) | Windows 11 on the bare console | PC -> console hardware | PolyForm Noncommercial and others | ideas only |
| [AnyPS5](AnyPS5.md) | turns PS5 programs into PC programs | **PS5 -> PC** | GPL-2.0-only | facts about the console |
| [KytyPS5](KytyPS5.md) | PS5 emulator for the PC | **PS5 -> PC** | GPL-2.0-only | facts about the console |

AnyPS5 and KytyPS5 go the other way: they run PS5 programs on a PC and never start on a console. They cannot be
a part of this runtime. Their value is what they know about the console's system calls.

## Findings that shaped the design

1. **Nobody hosts two guests in one process, and nobody can.** Every guest wants the same low addresses (OGBox
   the whole low 4 GiB, Xenia's code cache at 0x40000000-0x70000000, Windows programs their fixed bases), has
   process-wide signal handlers, and ends by replacing the process. The console app cannot start child processes
   either.
2. **Memory has no owner.** In the Wine route three allocators take direct memory from the kernel on their own,
   each with its own way to build large blocks from pieces, and each keeps a reserve the others do not know.
   About 1.1 GB looked "used" although it was free.
3. **There are three memory limits, not one:** direct memory, the processor's page tables, the GPU's page
   tables. The processor pays one table for each 2 MiB of address space that holds any mapping; whole 2 MiB
   pages save tables on the GPU's side only. Two sources measured this independently. A comment in TrinityXSX
   says otherwise and is wrong. The number of tables follows `kernel.cpuPageTableSize` in `param.json`: 16384 for
   64 MiB in KytyPS5's model, 20480 for 80 MiB measured in TrinityXSX. Memory given to tables is taken from direct
   memory.
4. **Guest code is not the slow part.** x86 code runs at 1.000 of native speed, 32-bit code included. Time goes
   at the borders: a trap costs 5-11 us, a call gate 0.062 us, a system clock read 880 ns against 23 ns for the
   processor's counter, and a 1 ms sleep really lasts 10-19 ms.
5. **Shaders go through too many translators.** An Xbox Series shader passes four compilers although source and
   target GPU are relatives. It is the reason to compile before play, and the largest possible gain later.
6. **Three driver lines exist** (Mesa 26.2 in TrinityXSX and TrinityX360, 27.0-devel in OGBox), all children of
   the same PS5 port. One driver is possible; it is work, not configuration.
7. **Writing slows down.** After about 1.3 GB in one process the console's internal storage falls from about
   190 to 12-32 MB/s. Logs, caches and saves share that allowance.
8. **A call that returns success may have done nothing.** `mprotect` can drop execute rights silently, and a fixed
   mapping can replace an older one without an error. New threads flush denormals and have 64 KiB stacks.

A note on the name: "Trinity" is also the known code name of the PS5 Pro. Symbols here use the prefix `tp_`, so
nothing clashes, but searches on the web will mix the two.

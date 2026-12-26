# Design

TrinityPS5 is one app on the console that runs titles of four kinds: Xbox Series / One, Xbox 360, original Xbox
and Windows. Each kind has a **guest**, an existing project that knows how to run it. TrinityPS5 is what the
guests have in common. It is not a new emulator.

Marks: *(measured)* somebody measured it on a console, see [analysis](analysis/README.md); *(target)* we want it;
*(open)* nobody knows yet.

## 1. Shape

```
 home screen
     |
 launcher  -- library, settings, "how did the last session end?" --+
     |  replaces itself by (LoadExec, arguments = session file)     |
     v                                                              |
 one runner in one process, one title                               |
   +--------------------+------------------+-------------------+    |
   | Wine runner        | Xbox 360 runner  | Xbox runner       |    |
   | UCL or a Windows   | TrinityX360 core | OGBox core        |    |
   | program            |                  |                   |    |
   +--------------------+------------------+-------------------+    |
   | shared, linked into every runner:                         |    |
   | core (memory broker, log, session)  input  audio  storage |    |
   +-----------------------------------------------------------+    |
   | shared files: one RADV module, shader caches, settings    |    |
   +-----------------------------------------------------------+    |
     |  writes how it ended, then replaces itself by the launcher --+
```

**One process, one guest, one title.** Rejected: all guests in one process. They need the same low addresses,
install process-wide signal handlers and have no way to shut down. Rejected: a server process that owns memory
or the GPU. The app cannot create processes, and every call across processes would cost what we want to save.
Replacing the process also gives each title the whole memory, clean.

The price: about 5 s for a change *(measured, OGBox)*, and the display may lose its 120 Hz mode for 2-3 s
*(measured, OGBox)*.

## 2. What is shared and what is not

| Layer | Shared | Separate for each guest |
|---|---|---|
| Launcher | library, covers, settings, accounts, last-session report | options only one guest has |
| Title detection | from file contents (`core/title`) | the guest reads its own metadata |
| Memory | one broker, one reserve, one count of page tables | address layout inside its region |
| GPU driver | one RADV module, one set of patches | D3D12/D3D11 translation (Wine), Xenos, NV2A |
| Shaders | cache rules, place, limits, preparing before play | translators and their formats |
| Input | pad, touchpad menu, network keyboard and mouse | mapping to the guest's controller |
| Audio | output device, mixing rate, silence on underrun | decoders, guest mixer |
| Storage | folders, atomic writes, write budget | save formats, overlay |
| Logs and ends | one log format, one session record | guest's own detailed log |
| CPU | clock from the processor's counter, thread placement policy | JIT (Xbox 360), native code (others) |

## 3. Interfaces

They are C, because Wine, Mesa, Xenia and hakuX can all call C without a new toolchain, and because the core must
be linkable from every one of them.

**Session file (launcher -> runner -> launcher).** `core/session`: guest, build, how it ended, one line for the
user. It is written to a second file, flushed and renamed. A record that still says "running" at the next start
means the process was cut off, and the launcher says so. Stage 2 adds the title path and settings file.

**Memory broker** (`core/mem`), the most important part:

- Clients: guest memory, GPU driver, textures, shader compiler, runtime heap. All direct memory goes through it.
- It counts bytes and both kinds of page tables. The kernel's own numbers win over our estimates.
- A client can have a floor that others cannot take. A floor that cannot be kept is refused at the start.
- Short of memory, clients give back in a fixed order: caches first, then idle buffers, then textures.
- A refusal is a return value. When a client says it cannot go on, the session ends **once**: the broker frees its
  reserve, hands over a report (who held what, which request failed) and refuses everything after that.
- Warnings come from measured growth, "empty in 30 s", not from fixed amounts of free memory.
- It hands out memory with old contents. Whoever needs zeros clears it before any other thread can see the
  address. This rule is written down because breaking it caused random crashes for weeks.

**Log** (`core/log`): the first part of a session is never overwritten, and a message that repeats is counted
instead of written. One real failure wrote the same line 41 million times and pushed out its own cause.

**Driver.** The runner loads the RADV module and passes it the broker's functions at start. RADV's PS5 layer and
the C heap below the shader compiler each reach the kernel in one source file, so each needs one new back end.
A failed allocation inside the shader compiler must become a failed pipeline, not `abort()`.

**Address map.** Decided once at start and given to all: guest, driver, heaps. Today the driver assumes a fixed
region that Wine had already reserved, and buffers overlapped without an error.

## 4. "Like native" in numbers

There is no native version of these titles on the console to compare with. So we measure what the runtime **adds**.

| What | Target | Known today | How it is measured |
|---|---|---|---|
| Guest x86-64 and x86-32 code | 1.00 of native | 1.000 for 32-bit *(measured)* | same loop inside and outside the guest |
| Call from guest to host | below 0.1 us without a trap | gate 0.062 us, trap 5-11 us *(measured)* | loop of an empty call, 10^6 times |
| Traps in play | below 1 % of a core (about 2000 a second at 5 us) | 9,000-37,000 a second before OGBox's stubs *(measured)* | counter in the signal handler |
| Shared layers, processor time | below 0.3 ms of each frame | *(open)* | counters around broker, input, audio, log |
| Broker call | below 1 us without the kernel's part | *(open)*; the test build does not need to be fast | `core` benchmark on the console |
| GPU time added | below 5 % | *(open)* | GPU timestamps: our present and copies against the title's passes |
| Frame time | p99 below 1.5 times p50 | p99 1.73 times p50 in the sample title at 59.8 fps *(measured, [run](TESTS.md))* | TrinityXSX's `ps5_bench.py`, 60 s, three runs |
| Memory not held by the title | below 10 % of the pool (about 1.2 GB) | driver heap alone was 1.1 GB, 0.27 after local fixes *(measured)* | broker report, by client |
| Hidden reserve | below 64 MB | 1119 MB *(measured, [run](TESTS.md))* | broker's free against the kernel's free |
| Launcher ready | 3 s | *(open)* | session log |
| Title change | 5 s | 5.1 s *(measured, OGBox)* | session log |
| Pipelines built while playing, second start | 0 on the render thread | *(open)* | counter in the cache layer |
| End for lack of memory | back in the library within 5 s, with a reason | endless loop *(measured)* | `core` test now, console test in stage 3 |

A number is only accepted with the build's hash, the settings and three runs. Runs of different length or
settings are not compared.

## 5. Rules learned from the eight projects

1. Ask the kernel (`sceKernelGetPageTableStats`, direct-memory walk), not Vulkan or DXGI, how much is free.
2. Reserve address space freely, commit in whole 2 MiB pieces, and unmap what nobody uses: a protected page still
   costs a table.
3. Check the result of `mprotect`, also when it reports success. It can drop execute rights, and it fails when
   the map has too many pieces.
4. Never read code pages as data without testing it: read+execute can mean execute only, and the process dies
   without a signal.
5. Do not wait with short sleeps. Poll briefly, then block on an object.
6. Set the floating-point mode of each guest thread; the console's default flushes denormals.
7. Bulk writes need a budget. A helper process writes faster, but must stay optional.
8. Cache keys hold the content, the translator's version and the driver's version. Each title has its own file and
   limit; one shared file grew to 515 MB elsewhere.
9. A build says which patches it has. Important fixes have been lost between branches.

## 6. Licence

**The code in this repository is MIT.** The [decision](LICENSING.md) in short: the core has to be linked into Wine
(LGPL-2.1-or-later), Mesa (MIT), and GPL-3.0 guests. A permissive licence allows all of them and GPL-3.0 allows
fewer. Each guest keeps its own licence in its own program.

## 7. Risks

| Risk | Sign | Answer |
|---|---|---|
| A very large title does not fit even with a perfect broker | title's own memory above the pool | the broker shows it by client; then smaller textures or streaming limits in the guest |
| One driver for all breaks a guest | a guest's known titles regress | the guest keeps its own driver file until the shared one passes; the module path is a setting |
| Merging three Mesa lines takes long | conflicts in the display and memory layer | stage 3 merges two first, OGBox's later |
| Broker lock costs time in hot paths | above 1 us or visible waiting | broker hands out large blocks; small ones stay in the client's allocator |
| Guests move on upstream | patches stop applying | components are pinned by commit and hash |
| LoadExec behaves differently on other firmware | runner does not start | stage 2 tests exactly this first |
| Licence of single files is unclear | listed in [LICENSING](LICENSING.md) | settle before the first binary release |

## 8. Stages

Each stage is useful alone and ends with a check that can fail.

| Stage | Content | Done when |
|---|---|---|
| **1 (this repository now)** | core: memory broker, log, title detection, session record; component manifests with hash checks; UCL's newest build tested on a PC | tests green with sanitizers; core compiles for the console; UCL's checks pass |
| 2 | Console app: launcher picks the guest and starts TrinityXSX's runner; session record; a probe that measures broker, page tables and call costs | a sample title starts from the new launcher and returns to it; a cut-off session is recognised; first numbers for section 4 |
| 3 | One memory owner in the Wine runner: broker behind Wine's commits, the SDK heap and RADV | a title that needs too much ends in the library with a report; hidden reserve below 64 MB |
| 4 | Xbox 360: TrinityX360 as a runner, shared driver from the two merged Mesa lines | its known titles run no slower than in its own app |
| 5 | Original Xbox: OGBox as a runner | same check |
| 6 | Shaders before play for all guests, with progress and limits; then fewer translators for Xbox Series shaders | no pipeline built on the render thread at the second start |

The memory faults of today's Wine route are worked on in TrinityXSX and UCL. Stage 3 takes their results over; it
does not start a second repair.

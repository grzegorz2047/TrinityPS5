# What was tested, and what was not

## Common core

| Check | Where | Result |
|---|---|---|
| Unit tests of broker, log, title detection, session record | CI: gcc, clang with address, undefined-behaviour and thread sanitizers, Windows | pass |
| The tests notice faults: 9 deliberate mistakes put into the core one at a time | PC, by hand, 2026-12-26 | all 9 noticed |
| Core and console back end compile with the payload SDK v0.50; all 7 system calls exist in its libkernel | CI | pass |
| Core and console back end **run** on a console | - | **not tested** |

The thread sanitizer found one real race in the first version: free memory was read outside the broker's lock.

## UCL build 2eed6508 (Xbox Series guest)

Size 30413824, SHA-256 `214d76f4...`. The build is not public; only its manifest is here.

| Check | Where | Result |
|---|---|---|
| Is it the build the manifest means | PC | yes |
| Version, help, unknown command, missing file, empty library | PC, Windows 11 | 5 of 5 pass |
| Free sample title for 25 s, one process as on the console, real GPU | PC, NVIDIA | pass: 1386 frames presented, no crash, no unimplemented call |
| Sample title for 60 s on the console, in the installed TrinityXSX app (Wine, RADV) | PS5, 2026-12-26 | pass: status ok, numbers below |
| Is the picture right | - | **not checked**: the reports count frames, nobody compared the image |
| Large commercial titles | - | not part of this project's tests |

One run each. They show that the build works; they are not a benchmark.

### The run on the console

`tools/console.py` put the build in, checked by hash, and put the console's own build back afterwards, also checked.
The app was started and closed by one-shot programs of the TrinityXSX project, not by this repository's tool.

| Number | Value |
|---|---|
| Frames in 60 s | 3587, 59.78 a second on average |
| Frame time p50 / p95 / p99 / longest | 16.68 / 16.81 / 28.87 / 195.25 ms |
| Average of the slowest 1 % | 29.8 frames a second |
| Time to the first frame | 1.42 s |
| Most memory committed | 1191 MB |

The p99 is 1.73 times the p50; the design's target is 1.5. The title is small, so this says nothing about large ones.

Its log also settles two points of the design:

- **Page tables:** 16384 for the processor by default, 14637 free, 1747 used, and the runner counted 1747 blocks of
  2 MiB with a mapping. One table for each block, exactly.
- **Hidden reserve:** the kernel had 10346 MB free, the driver reported 9227 MB. 1119 MB are held back unseen.

This was today's TrinityXSX app with the new guest. The common core of this repository did not take part in it.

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
| Is the picture right | - | **not checked**: the report counts frames, nobody compared the image |
| Sample title on the console, under Wine | - | **not tested yet**; `tools/console.py` is ready and tested against a fake console only |
| Large commercial titles | - | not part of this project's tests |

One run each. They show that the build works, not how fast it is.

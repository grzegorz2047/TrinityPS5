# TrinityPS5

One runtime for a jailbroken PlayStation 5 that is to run titles of four kinds from one library: **Xbox Series X|S /
One**, **Xbox 360**, **original Xbox** and **Windows**. It brings together separate projects
([TrinityXSX](https://github.com/grzegorz2047/TrinityXSX), [UCL](https://github.com/grzegorz2047/ucl),
[TrinityX360](https://github.com/grzegorz2047/TrinityX360) and others) and gives them what they have in common: one
launcher, one owner of memory, one GPU driver, one set of caches, logs and settings.

**State: stage 1 of 6. There is nothing to install on a console yet.** What exists:

| Part | What it does |
|---|---|
| [`core/mem`](core/include/trinity/mem.h) | the one owner of direct memory: counts bytes and page tables, asks for memory back in order, warns from measured growth, ends a session once and with a report |
| [`core/log`](core/include/trinity/log.h) | a session log whose first lines are never lost and which a repeated message cannot flood |
| [`core/title`](core/include/trinity/title.h) | which guest runs a folder, decided from file contents |
| [`core/session`](core/include/trinity/session.h) | how the last session ended, also when it was cut off |
| [`platform/ps5`](platform/ps5/mem_ps5.c) | the broker on the console's direct memory; compiled in CI, **not run on a console yet** |
| [`components`](components) | which build of a guest is meant (size, SHA-256, commit) and its checks |

Read next: [design](docs/DESIGN.md) · [what the eight projects are](docs/analysis/README.md) ·
[test results](docs/TESTS.md) · [licence decision](docs/LICENSING.md)

## Build and test

Needs a C compiler, Meson, Ninja and Python 3.11 or newer.

```sh
meson setup build
meson test -C build
python tools/test_trinity.py
build/tpctl detect <folder with a title>
```

## Check a guest build

Guest programs are not in this repository and are not downloaded. Copy `local.example.toml` to `local.toml`, enter the
path, then:

```sh
python tools/trinity.py verify                    # is it the build the manifest means?
python tools/trinity.py check ucl                 # checks without a title or GPU
python tools/trinity.py check ucl --level title   # with a free sample title, needs a GPU
```

The tool runs a copy whose hash it checked, and refuses to start when WSL or another guest is running or memory is short.

## Rules

- No games, game data, keys, firmware, BIOS images or console SDK files, and nothing to get around copy protection.
  Use titles you own.
- Commercial titles are not named here; reports say "title A".
- No code from projects whose licence does not allow it: see [LICENSING](docs/LICENSING.md).

MIT licence. Not affiliated with Sony or Microsoft.

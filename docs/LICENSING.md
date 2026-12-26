# Licence decision

**Decision (2026-12-26): code in this repository is MIT.** Not legal advice.

| Must link the core | Licence there | MIT core | GPL-3.0 core | LGPL-2.1 core |
|---|---|---|---|---|
| Wine runner | LGPL-2.1-or-later | yes | only by turning the runner into GPL-3.0 | yes |
| RADV / Mesa | MIT | yes | the module becomes GPL-3.0 | relinking duties |
| TrinityX360 | GPL-3.0 | yes | yes | yes |
| OGBox | GPL-3.0-or-later + 7(b) | yes | yes | yes |

It also matches TrinityXSX, whose launcher and tools (MIT) can move here without a change.

## Consequences

- **Runners are separate programs.** Each keeps its licence. A runner that contains GPL code is distributed under the
  GPL with its source; MIT parts inside it stay MIT.
- **A package with all guests** is a collection of programs. It ships every licence text and offers the sources.
- **OGBox** adds attribution terms (GPL-3.0 section 7(b)): its author lines stay in headers, notices and the About
  page.
- **No code** from PSWloader (PolyForm Noncommercial) or AnyPS5 and KytyPS5 (GPL-2.0). Facts and ideas are described
  in our own words.

## To settle before the first binary release

1. TrinityXSX's patches for the payload SDK name no licence.
2. UCL: one decoder says "GPL-3.0" without "or later", and the `THIRD_PARTY.md` it refers to is missing.
3. TrinityXSX's `tools/build-radv-ps5.sh` says GPL-3.0-or-later, the README says MIT for all tools.
4. The start code linked into today's runner is GPL-3.0-or-later.

# Attribution and licence compliance

The port is **GPL-3.0-or-later** (`port/LICENSE`). That is a deliberate choice
made by the project owner so that code from **2EZConfig V2** can be reused.

## Upstream work incorporated

**2EZConfig V2** — Copyright (C) 2026 kasaski — GPL-3.0-or-later
Source on this machine: `/path/to/Final EX/2EZConfig-V2-master/`
Upstream: a rewrite of 2EZConfig (https://github.com/ben-rnd/2EZConfig)

Relevant to this port:

| module | what it gives us |
| --- | --- |
| `src/2ez-dll/ez2dj-io/` | cabinet I/O emulation, ports 0x100–0x106 |
| `src/2ez-dll/ddraw/` | DirectDraw fixes for modern GPUs |
| `src/2ez-dll/audio-eq/` | mixer + Hypersonik hooks, 44.1 kHz |
| `src/common/include/game_defs.h`, `game_md5.h` | release identification |
| `patches/` (JSON) | known RVAs and pattern-scan patches |

Our target is **Final:EX** (`ez2ac_fn_ex`).

## Rules when reusing it — these are obligations, not style

1. **Keep every copyright and licence notice intact.** Do not strip kasaski's
   header off a file you adapt.
2. **Mark what you changed.** A file derived from 2EZConfig must carry a
   prominent notice saying it was modified, by whom, and when.
3. **Record it here.** Every file in `port/` that contains or adapts upstream
   code gets a row in the table below. If the table is wrong, compliance is
   wrong.
4. **The whole port is GPL-3.0.** Anything linked into it inherits that,
   including the decomp sources in `../src` — see the note below.
5. **Ship the source.** Any distributed binary needs its corresponding source
   available under the same terms.

## Derived files in this tree

| our file | upstream file | nature of the change |
| --- | --- | --- |
| *(none yet)* | | |

## The decomp side is a separate question

`../src` and `../include` are the byte-matching decompilation. They are **not**
covered by this licence and the repository root currently has **no LICENSE file
at all**.

That matters: the port links those sources, so a distributed port binary is a
combined work and needs them under a GPL-3.0-compatible licence. The project
owner owns that code and can settle it with one file at the repo root — but
until they do, **do not distribute port binaries**. Building and running
locally is unaffected.

Flagged rather than assumed: it is the owner's decision, not ours.

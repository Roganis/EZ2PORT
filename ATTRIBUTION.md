# Attribution and licence compliance

The port is **GPL-3.0-or-later** (`port/LICENSE`). That is a deliberate choice
made by the project owner so that code from **2EZConfig V2** can be reused.

## Upstream work incorporated

**2EZConfig V2** — Copyright (C) 2026 kasaski — GPL-3.0-or-later
Vendored into this tree: `port/2EZConfig-V2-master/` (added 2026-08-10 by the
owner; identical to the field-proven copy at
`/path/to/2EZ-config ASIO/2EZConfig-V2-master/`)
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
| `2EZConfig-V2-master/` (whole tree) | 2EZConfig V2 | vendored; its dongle emulator (`src/libs/hardlock`, `dll_hardlock_debug.cpp`), `src/resources` and `documentation/patches` are left out of this published copy, so it does not build whole; the files below are the only other modifications |
| `2EZConfig-V2-master/src/2ez-dll/dll.cpp` | same path upstream | modified 2026-08-10 (EZ2DECOMP): include + install + shutdown calls for the oracle-trace feature, three lines, each marked |
| `2EZConfig-V2-master/src/2ez-dll/CMakeLists.txt` | same path upstream | modified 2026-08-10 (EZ2DECOMP): adds `oracle_trace.cpp` and `../ez2/trace.c` to the 2EZ target, marked |
| `2EZConfig-V2-master/src/2ez-dll/oracle_trace.{h,cpp}` | *(new files, ours)* | the capture hook (docs/oracle-trace.md); written for this tree's hook/logger/settings APIs, GPL-3.0 like everything here |

## Knowledge sources — a different obligation

Two files were written from format documentation rather than from code. That is
not copying, and it does not put them in the table above, but the provenance is
worth recording because the *facts* came from someone else's reverse
engineering:

| our file | knowledge source | what was taken |
| --- | --- | --- |
| `ez2/crypt.c` | `../wip/crypt.cpp` (this repo's own decomp) | the cipher's structure, decoded from `DecryptFile` @0x410a40 |
| `ez2/abm.c` | `../../EZ2REWRITE/reverse-engineering/file-formats.md` and `src/bga/abm.lua`, which credit freem's `ezabm.c` | the `.abm` header layout and the per-era XOR tables |

Both are C written against a written specification, not translations of the
Lua. The XOR tables are reverse-engineered constants — facts about a file
format — and are published in several places; they are reproduced here so the
decoder can read data the user already owns.

## The decomp side is a separate question

`../src` and `../include` are the byte-matching decompilation. The port links
those sources, so a distributed port binary is a combined work and needs them
under a GPL-3.0-compatible licence.

**That was settled on 2026-08-09** (decomp commit `e255bfc`): the repository
root carries `../LICENSE`, GPL-3.0, which covers `../src` and `../include` and
makes a binary built from them plus `port/` distributable as one work. This
section previously said there was no root LICENSE and that port binaries must
not be distributed; that has not been true since that commit. The wider risks
that a licence does *not* address — the game's own assets, the key tables, the
`bring-your-own-exe` model — are in `../docs/DISTRIBUTION.md`, and those are
the ones still worth reading before publishing anything.

# Ownership — running the port session concurrently with the decomp session

Two Claude sessions will be working in this repository at the same time. This
file is the contract that keeps them from fighting. **Read it before editing
anything.**

---

## The split

| path | owner | the other session may |
| --- | --- | --- |
| `src/`, `include/` | **decomp** | read freely, never edit |
| `wip/` | **decomp** | read freely, never edit |
| `scratchpad/`, `match.sh`, `reccmp-*` | **decomp** | read, never edit |
| `port/` | **port** | decomp never edits |
| `docs/PORTING.md`, `docs/PORT-WORKQUEUE.md` | **port** | decomp may regenerate the workqueue |
| `CLAUDE.md` | **decomp** | port appends to its own section only |
| `original/` | neither — gitignored, never committed | — |

The asymmetry is deliberate: the decomp is the **source of truth**, the port is
a **consumer**. Reconstructed code flows one way.

## Why the port must not edit `src/` or `include/`

Every function in `src/` is verified byte-identical to the original by reccmp,
and `include/` holds the struct layouts that verification depends on. A field
renamed or a pad resized for the port's convenience silently breaks matches that
took hours to land. The decomp session will notice — but only on its next full
build, possibly a day later, and it will not know why.

If the port needs a layout changed, **file it**: append to
`port/REQUESTS.md` with the address of a function that proves the change is
right. The decomp session makes the edit and re-verifies.

## How the port consumes the decomp

The port builds from the **same** `src/` and `include/` with the platform layer
swapped — it does not copy them. See `port/README.md`.

If a function the port needs is still a `STUB`, the port may implement it
**in `port/`** under a different name and call that instead, with a `TODO`
naming the address. When the decomp later reconstructs it, the port drops its
version. Do not put a functional implementation in `src/` — that file is for
matched code only.

## Licence — GPL-3.0 throughout, since 2026-08-09

`port/` is **GPL-3.0-or-later** (`port/LICENSE`), decided by the project owner
so that 2EZConfig V2's code can be reused. Read `port/ATTRIBUTION.md` before
copying a single line of it — the obligations are real: keep notices, mark
modified files, log every derived file in the table there.

The **repository root now carries the same licence** (`../LICENSE`), which is
what makes a binary built from `src/` + `port/` distributable as one work. The
decision and its consequences — including the risks bring-your-own-exe does
*not* address — are in `EZ2DECOMP/docs/DISTRIBUTION.md`. Read it before publishing
anything.

**Attribution still runs one way.** 2EZConfig-derived code belongs in `port/`
and must be logged in `port/ATTRIBUTION.md`; pasting it into `EZ2DECOMP/src` or
`../include` would put someone else's notices inside the byte-matching decomp,
where they cannot be maintained. The one-way flow in the table above is still
the rule, for provenance now rather than for licence compatibility.

## Git

* One commit touches **one side**. Never mix `src/` and `port/` in a commit.
* Prefix port commits `port:` so `git log --oneline` stays readable.
* Never `git add -A`. `objdump` output is raw `.text` and must not be committed;
  `.gitignore` covers `*.asm` and `scratchpad/*.txt`, but staging by name is the
  habit that actually works.

## Before you start a session

Run `git pull --rebase` (or check `git log`) — the other session may have moved
things. If `match.sh` reports anything below 100% and you did not cause it,
**stop and say so** rather than working around it: it means a shared layout
changed.

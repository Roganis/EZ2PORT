#!/usr/bin/env python3
"""bm3sched - the background CHANGE SCHEDULES, and the pool they draw from.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    python3 tools/bm3sched.py --exe hikaru_raw.bin --sched sched.bin \\
                              --out schedules.json

A BEATMANIA III SONG DOES NOT HAVE *A* BACKGROUND. Thirty-eight of the 312
song-table entries name one scene; the other 274 carry a SCHEDULE, and the
engine walks it as the measure counter climbs, throwing the current background
away and picking a new one each time it passes an entry (FUN_8007a700 compares
the measure, FUN_80079ed0 consumes one). `RUGGED ASH` changes at measures 0, 9,
17, 24, 34 and 44; `I LIVE JUST 4U` changes every four bars, seven times.

Showing one scene for a whole song - which is what this port did before - is
therefore not a small inaccuracy. It leaves a background up for four minutes
that was meant to be seen for eight bars.

TWO INPUTS, BECAUSE THE DATA IS IN TWO PLACES.

  --exe    the decompressed 1 MiB executable. Holds the song table, and the
           123-entry POOL at 0x8007a85c: `{char *path, u16 intensity, u16 mask}`.
  --sched  a dump of 0x80108000..0x8010d000 taken from the RUNNING GAME while a
           song plays. THE SCHEDULES LIVE PAST THE END OF THE EXECUTABLE and are
           loaded with the song, so they are not in the image at all - which is
           why nothing knew they existed. `tools/bm3oracle/run.sh schedrun`
           takes the dump; one dump holds every song's schedule at once.

HOW A BACKGROUND IS CHOSEN (FUN_80079b04). Each schedule entry carries a
selector. A pool entry is eligible when `mask & (selector & 0xff)` is set, when
its intensity falls in the band the selector's bits choose - `0x2000` gives
1..1, `0x4000` gives 1..2, neither gives 2..4 - and when bits `0x100` and
`0x200` match exactly. The engine then picks at random among the eligible and
marks it used so the same scene is not handed out twice in one song.
"""
import argparse
import json
import struct
import sys

EXE_BASE   = 0x80000000
POOL_ADDR  = 0x8007a85c
POOL_MAX   = 200
TABLE_BASE = 0x6c298          # bm3extract.py's name for it; the record is -8
ENTRY_SIZE = 0x3c
BGA_OFF    = 0x20             # the BGA sub-record inside an entry
SCHED_BASE = 0x80108000       # where --sched was dumped from


def u32(b, o): return struct.unpack('>I', b[o:o + 4])[0]
def u16(b, o): return struct.unpack('>H', b[o:o + 2])[0]


def s16(b, o):
    v = u16(b, o)
    return v - 0x10000 if v >= 0x8000 else v


def cstr(exe, addr, limit=64):
    o = addr - EXE_BASE
    if not (0 <= o < len(exe)):
        return None
    end = exe.find(b'\0', o)
    if end < 0 or end - o >= limit or end == o:
        return None
    return exe[o:end].decode('ascii', 'replace')


def read_pool(exe):
    """123 entries of `{char *path, u16 intensity, u16 mask}`."""
    out, o = [], POOL_ADDR - EXE_BASE
    for i in range(POOL_MAX):
        p = u32(exe, o + i * 8)
        path = cstr(exe, p)
        if not path or 'IDX' not in path.upper():
            break
        out.append(dict(path=path.lstrip('/'),
                        intensity=u16(exe, o + i * 8 + 4),
                        mask=u16(exe, o + i * 8 + 6)))
    return out


def read_songs(exe, sched, sched_base):  # noqa: C901
    """Per song-table entry: an authored scene path, or a list of changes."""
    out, rec = {}, TABLE_BASE - 8
    for e in range(400):
        o = rec + e * ENTRY_SIZE
        if o + ENTRY_SIZE > len(exe):
            break
        scene = cstr(exe, u32(exe, o + BGA_OFF))
        ptr = u32(exe, o + BGA_OFF + 4)
        changes = []
        if scene is None and sched is not None and \
                sched_base <= ptr < sched_base + len(sched):
            off, prev = ptr - sched_base, -1
            for i in range(64):
                if off + i * 8 + 8 > len(sched):
                    break
                m = s16(sched, off + i * 8)
                # THE LIST ENDS WHERE THE MEASURES STOP CLIMBING. A negative
                # measure closes it, and so does one that does not advance:
                # past the end the region is zeros, which read as a valid
                # measure 0 with a selector of 0 and quietly doubled the length
                # of every schedule until the measures were checked.
                if m < 0 or m <= prev:
                    break
                prev = m
                sel = u16(sched, off + i * 8 + 2)
                # A RECORD IS `{s16 measure, u16 selector, u32 path}`, and a
                # ZERO SELECTOR IS NOT A GAP - it means "use this exact scene",
                # named by the pointer in the same record (FUN_80079b04 returns
                # `*(char **)(p + 4)` before it looks at anything else). A
                # schedule therefore mixes named scenes with random picks.
                named = cstr(exe, u32(sched, off + i * 8 + 4)) if sel == 0 else None
                changes.append([m, sel, named.lstrip('/') if named else None])
        if scene or changes:
            out[e] = dict(scene=scene.lstrip('/') if scene else None,
                          changes=changes)
    return out


def eligible(pool, selector):
    """Which pool entries FUN_80079b04 would consider for this selector."""
    cat = selector & 0xff
    if selector & 0x2000:
        lo, hi = 1, 1
    elif selector & 0x4000:
        lo, hi = 1, 2
    else:
        lo, hi = 2, 4
    out = []
    for i, p in enumerate(pool):
        if not (p['mask'] & cat):
            continue
        if not (lo <= p['intensity'] <= hi):
            continue
        if (p['mask'] & 0x100) != (selector & 0x100):
            continue
        if (p['mask'] & 0x200) != (selector & 0x200):
            continue
        out.append(i)
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--exe", required=True,
                    help="the decompressed 1 MiB executable (hikaru_raw.bin)")
    ap.add_argument("--sched",
                    help="a dump of 0x80108000.. from the running game; without "
                         "one only the 38 authored scenes come out")
    ap.add_argument("--sched-base", type=lambda s: int(s, 0), default=SCHED_BASE)
    ap.add_argument("--out", required=True)
    args = ap.parse_args()

    exe = open(args.exe, 'rb').read()
    sched = open(args.sched, 'rb').read() if args.sched else None
    pool = read_pool(exe)
    songs = read_songs(exe, sched, args.sched_base)
    if not pool:
        sys.exit("no pool at %#x - is this the decompressed executable?" % POOL_ADDR)

    named = sum(1 for v in songs.values()
                for c in v['changes'] if len(c) > 2 and c[2])
    thin = [k for k, v in songs.items() if v['changes'] and
            v['changes'][0][1] and len(eligible(pool, v['changes'][0][1])) < 2]
    with open(args.out, 'w', encoding='utf-8') as f:
        json.dump(dict(pool=pool, songs={str(k): v for k, v in songs.items()}),
                  f, indent=1)
    authored = sum(1 for v in songs.values() if v['scene'])
    scheduled = sum(1 for v in songs.values() if v['changes'])
    counts = sorted(len(v['changes']) for v in songs.values() if v['changes'])
    print("pool                 %d scenes" % len(pool))
    print("songs with a scene   %d" % authored)
    print("songs with a schedule %d" % scheduled)
    if counts:
        print("changes per song     %d..%d, median %d"
              % (counts[0], counts[-1], counts[len(counts) // 2]))
    print("changes naming a scene %d (a zero selector)" % named)
    if thin:
        print("selectors matching fewer than two scenes: %d" % len(thin))
    print("wrote %s" % args.out)
    return 0


if __name__ == "__main__":
    sys.exit(main())

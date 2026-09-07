#!/usr/bin/env python3
"""Tally an original's judgement trace (oracle-*.trace, ez2/trace.h): the
final slot state of every stage - grade counts, max combo, score, gauge.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../../LICENSE.
"""
import struct
import sys

GRADES = {1: "MISS", 2: "FAIL", 3: "GOOD", 4: "COOL", 5: "KOOL"}


def state(b, off):
    combo, maxc, score = struct.unpack_from("<iii", b, off)
    gauge, = struct.unpack_from("<f", b, off + 12)
    counts = struct.unpack_from("<5i", b, off + 16)
    return dict(combo=combo, max_combo=maxc, score=score, gauge=gauge,
                counts=dict(zip(range(1, 6), counts)))


def main(path):
    b = open(path, "rb").read()
    if b[:4] != b"EZ2T":
        print("%s: not a trace (still being written?)" % path)
        return
    off = 8
    last = {}
    n = 0
    while off + 8 <= len(b):
        tag, size = b[off:off + 4], struct.unpack_from("<I", b, off + 4)[0]
        p = off + 8
        if tag == b"EVNT":
            seq, stage, slot, ret, grade, count, flag = struct.unpack_from("<IIIIiii", b, p)
            after = state(b, p + 28 + 44)
            last[stage] = after
            n += 1
        off = p + size
    for stage, st in sorted(last.items()):
        c = st["counts"]
        print("stage %d: %s  max combo %d  score %d  gauge %.1f  (%d events)" % (
            stage, "  ".join("%s %d" % (GRADES[g], c[g]) for g in (5, 4, 3, 2, 1)),
            st["max_combo"], st["score"], st["gauge"], n))


if __name__ == "__main__":
    for p in sys.argv[1:]:
        main(p)

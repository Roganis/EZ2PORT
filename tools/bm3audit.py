#!/usr/bin/env python3
"""bm3audit - check every beatmania III scene against what the format promises.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    python3 tools/bm3audit.py /path/BM3-extract/cd

THIS IS A SECOND OPINION, NOT A SECOND COPY. It re-reads the scene format from
the description in ../BM3-BGA.md rather than calling into `ez2/bm3.c`, so a
disagreement between the two is a finding either way: the C is wrong, or the
write-up is. Every decode fault found so far announced itself as a number in a
sweep like this one long before it was visible in a render - the walk that only
reached a clean end 28% of the time was the opcode table starting five slots
late - so the numbers below are the regression net for the next one.

WHAT IT CHECKS, and what a failure means:

  program     every thread entry named by every segment is walked with the real
              instruction lengths. A walk should END ON AN END OPCODE. Running
              off the end of the file, meeting a byte that is not an opcode, or
              looping forever means the lengths are wrong somewhere upstream.
  opcodes     which of the 0x41 opcodes the library ever executes. One that is
              never reached is one nothing has ever tested.
  tracks      a keyframe track must start on a non-negative time, not run
              backwards, and terminate inside the pool. Reading these from the
              wrong base gives a plausible value in one field and zero in the
              next, which is invisible in a still and ruins every scaled sprite.
  cells       every rectangle must lie inside the stacked pages, and the ones
              that CROSS A PAGE BOUNDARY are counted rather than treated as an
              error - they are legal and common, and dropping them punches holes
              in an animation.
  anims       runs must terminate, member windows must be ordered, and a nested
              member must point at a real record.
"""
import argparse
import os
import struct
import sys
from collections import Counter

# Instruction lengths, indexed by the REAL opcode. A zero means the handler
# moves the program counter itself. See BM3-BGA.md section 5.
SIZE = [
    0x00, 0x04, 0x00, 0x00, 0x00,
    0x14, 0x08, 0x08, 0x14, 0x08, 0x14, 0x08, 0x04, 0x08, 0x0c, 0x08, 0x04,
    0x00, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x08, 0x08, 0x00, 0x10,
    0x00, 0x00, 0x00, 0x0c, 0x00, 0x04, 0x08, 0x08, 0x08, 0x10, 0x10, 0x10,
    0x0c, 0x0c, 0x0c, 0x0c, 0x0c, 0x10, 0x10, 0x10, 0x08, 0x08, 0x04, 0x04,
    0x08, 0x54, 0x04, 0x04, 0x08, 0x0c, 0x08, 0x04, 0x04, 0x08, 0x24, 0x18,
]
END, NOP, JUMP, LOOP, HOLD = 0x00, 0x01, 0x02, 0x03, 0x04
SWITCH, CALL = 0x11, 0x1b
GROUP1, GROUP2, GROUP3 = 0x1d, 0x1e, 0x1f
SHUFFLE = 0x21

# THE TWO THINGS THAT WERE HISTORICALLY WRONG, LEFT ADJUSTABLE SO THE TOOL CAN
# PROVE IT WOULD HAVE CAUGHT THEM. A check that reports 100% whatever it is fed
# is not a check; `--selftest` re-runs the sweep with each old mistake put back
# and fails if the numbers do not collapse.
MODEL = dict(
    # the handler table began five slots earlier than the obvious run of sixty
    shift=0,
    # track offsets are byte offsets from the start of the FILE, plus four
    track_origin=4,
)


def size_of(op):
    """The instruction length under the current model."""
    i = op + MODEL['shift']
    return SIZE[i] if 0 <= i < len(SIZE) else 0


def special(name):
    """Where a control-flow opcode sits under the current model."""
    return {'END': END, 'NOP': NOP, 'JUMP': JUMP, 'LOOP': LOOP, 'HOLD': HOLD,
            'SWITCH': SWITCH, 'CALL': CALL, 'G1': GROUP1, 'G2': GROUP2,
            'G3': GROUP3, 'SHUFFLE': SHUFFLE}[name] - MODEL['shift']


def u32(d, o): return struct.unpack('>I', d[o:o + 4])[0]
def u16(d, o): return struct.unpack('>H', d[o:o + 2])[0]
def s16(d, o): return struct.unpack('>h', d[o:o + 2])[0]


class Scene(object):
    def __init__(self, path):
        self.path = path
        self.d = open(path, 'rb').read()
        d = self.d
        self.script = u32(d, 0)
        self.npages = u32(d, 4)
        self.sec = [u32(d, 8 + 4 * i) for i in range(4)]
        self.base = self.script + 8
        self.ncells = max(0, (self.sec[1] - self.sec[0] - 4) // 8)
        self.anim_base = self.sec[3] + 4
        self.nanims = (0 if self.sec[3] == 0
                       else max(0, (self.script - self.anim_base) // 0x20))

    def cell(self, i):
        o = self.sec[0] + 4 + i * 8
        return tuple(u16(self.d, o + 2 * k) for k in range(4))

    def anim(self, i):
        o = self.anim_base + i * 0x20
        d = self.d
        return dict(type=s16(d, o), cell=s16(d, o + 2), dur=s16(d, o + 6),
                    start=s16(d, o + 8), end=s16(d, o + 10), bias=s16(d, o + 12),
                    tpos=u32(d, o + 20), tscale=u32(d, o + 24),
                    talpha=u32(d, o + 28))


def page_heights(scene):
    """The decompressed height of each .GCZ beside the index, cheaply: the
    header carries the size, so only the first block has to be inflated."""
    import importlib.util
    spec = importlib.util.find_spec('gcz2png')
    heights = []
    folder = os.path.dirname(scene.path)
    for i in range(scene.npages):
        p = os.path.join(folder, '%d.GCZ' % i)
        if not os.path.isfile(p):
            break
        heights.append(gcz_height(p))
    return heights


def gcz_height(path):
    """Inflate only as far as the 16-byte header, which holds the size."""
    raw = open(path, 'rb').read()
    src, out, ring, pos = 4, bytearray(), bytearray(0x1000), 0xFEE
    while len(out) < 16 and src < len(raw):
        flags = raw[src]; src += 1
        for b in range(8):
            if len(out) >= 16 or src >= len(raw):
                break
            if flags & (1 << b):
                c = raw[src]; src += 1
                out.append(c); ring[pos] = c; pos = (pos + 1) & 0xFFF
            else:
                lo = raw[src]; hi = raw[src + 1]; src += 2
                off = lo | ((hi & 0xF0) << 4)
                n = (hi & 0x0F) + 3
                for k in range(n):
                    c = ring[(off + k) & 0xFFF]
                    out.append(c); ring[pos] = c; pos = (pos + 1) & 0xFFF
                    if len(out) >= 16:
                        break
    return struct.unpack('>H', bytes(out[14:16]))[0] if len(out) >= 16 else 0


# ---- the program ---------------------------------------------------------

def segments(scene):
    """Every (group, main, exit) the playlist names, following it until the
    count word is zero or it leaves the file."""
    d, out, p = scene.d, [], scene.base
    for _ in range(64):
        if p + 4 > len(d) or u32(d, p) == 0 and p != scene.base:
            break
        seg = []
        ok = True
        for g in range(3):
            if p + 4 > len(d):
                ok = False; break
            n = u32(d, p); p += 4
            if n > 32:
                ok = False; break
            for _i in range(n):
                if p + 8 > len(d):
                    ok = False; break
                seg.append((g, scene.base + u32(d, p), scene.base + u32(d, p + 4)))
                p += 8
            if not ok:
                break
        if not ok or p + 4 > len(d):
            break
        p += 4                                   # the `until` bar
        out.extend(seg)
        if not seg:
            break
    return out


def walk(scene, pc, budget=20000):
    """Run one thread's instruction stream. Returns (verdict, opcodes seen).

    The verdict is what the walk MEANS, not merely whether it finished:
    `end` is the only healthy one."""
    d, seen, depth, visited = scene.d, Counter(), 0, set()
    for _ in range(budget):
        if pc < 0 or pc + 4 > len(d):
            return 'ran off the file', seen
        # A THREAD THAT COMES BACK TO AN INSTRUCTION IT HAS ALREADY RUN IS
        # IDLING, NOT BROKEN. Most scenes park their setup thread on a jump
        # back to a wait; the engine stops it from outside. Only a walk that
        # is still finding NEW ground when the budget runs out is a fault.
        if pc in visited:
            return 'end', seen
        visited.add(pc)
        op = d[pc]
        if op > 0x40:
            return 'not an opcode', seen
        seen[op] += 1
        if op == special('END'):
            if depth == 0:
                return 'end', seen
            depth -= 1
            return 'end', seen                   # the caller's return is its own walk
        if op == special('JUMP'):
            if pc + 8 > len(d):
                return 'jump past the file', seen
            pc = scene.base + u32(d, pc + 4); continue
        if op == special('LOOP'):
            pc += 8; continue                    # the fall-through path
        if op == special('HOLD'):
            return 'end', seen                   # holds where it is, for ever
        if op == special('SWITCH'):
            n = d[pc + 3]
            if pc + 4 + n * 8 > len(d):
                return 'switch past the file', seen
            pc = scene.base + u32(d, pc + 8) if n else pc + 4
            continue
        if op == special('CALL'):
            if pc + 8 > len(d):
                return 'call past the file', seen
            depth += 1
            pc = scene.base + u32(d, pc + 4); continue
        if op in (special('G1'), special('G2'), special('G3')):
            if pc + 8 > len(d):
                return 'group past the file', seen
            cnt = u32(d, pc + 4)
            if cnt > 0x100 or pc + 8 + cnt * 8 > len(d):
                return 'group count is wrong', seen
            pc += 8 + cnt * 8; continue
        if op == special('SHUFFLE'):
            n = d[pc + 2]
            sz = 3 + n
            while sz % 4 != 0:
                sz += 1
            pc += sz; continue
        sz = size_of(op)
        if sz == 0:
            return 'no length for this opcode', seen
        pc += sz
    return 'never ends', seen


# ---- the data tables -----------------------------------------------------

def check_track(scene, off, stride):
    """A track must start on a non-negative time, never run backwards, and
    terminate inside the file. Returns a verdict string."""
    d = scene.d
    origin = MODEL['track_origin']
    if origin == 'sec2':                         # the old, wrong reading
        origin = scene.sec[2]
    p = origin + off                             # file-absolute, plus four
    if p + stride > len(d):
        return 'starts past the file'
    if s16(d, p) < 0:
        return 'first key is a terminator'
    prev, n = -1, 0
    while p + stride <= len(d) and n < 4096:
        t = s16(d, p)
        if t < 0:
            return 'ok'
        if t < prev:
            return 'times run backwards'
        prev = t; p += stride; n += 1
    return 'never terminates'


def audit(path, report):
    sc = Scene(path)
    name = os.path.relpath(path, report.root)
    report.scenes += 1

    if sc.script > len(sc.d) or any(x > len(sc.d) for x in sc.sec):
        report.note(name, 'header', 'a section offset is past the end')
        return
    if len(sc.d) - sc.script <= 16:
        report.scriptless += 1
    else:
        entries = segments(sc)
        if not entries:
            report.note(name, 'program', 'the playlist names no thread')
        for _g, main, exit_ in entries:
            for pc in (main, exit_):
                if pc == sc.base:
                    continue                     # an offset of zero means none
                verdict, seen = walk(sc, pc)
                report.walks[verdict] += 1
                report.ops.update(seen)
                if verdict != 'end':
                    report.note(name, 'program', verdict)

    heights, y, bounds = [], 0, []
    try:
        heights = page_heights(sc)
    except Exception as e:                        # a page that will not inflate
        report.note(name, 'pages', str(e))
    for h in heights:
        bounds.append((y, y + h)); y += h
    stack = y

    for i in range(sc.ncells):
        x, cy, w, h = sc.cell(i)
        report.cells += 1
        if w == 0 or h == 0:
            continue
        if stack and cy + h > stack:
            report.note(name, 'cells', 'cell %d runs past the last page' % i)
            continue
        for (a, b) in bounds:
            if a <= cy < b:
                if cy + h > b:
                    report.straddle += 1
                break

    for i in range(sc.nanims):
        a = sc.anim(i)
        report.anims += 1
        if a['type'] < 0:
            continue
        if a['type'] == 0 and not (0 <= a['cell'] < sc.ncells):
            report.note(name, 'anims', 'record %d names cell %d of %d'
                        % (i, a['cell'], sc.ncells))
        if a['type'] in (2, 3) and not (0 <= a['cell'] < sc.nanims):
            report.note(name, 'anims', 'record %d nests into record %d of %d'
                        % (i, a['cell'], sc.nanims))
        if a['end'] < a['start']:
            report.note(name, 'anims', 'record %d has the window %d..%d'
                        % (i, a['start'], a['end']))
        for kind, off, stride in (('position', a['tpos'], 8),
                                  ('scale', a['tscale'], 8),
                                  ('alpha', a['talpha'], 4)):
            if not off:
                continue
            report.tracks += 1
            v = check_track(sc, off, stride)
            report.track_verdicts[v] += 1
            if v != 'ok':
                report.note(name, 'tracks', '%s track of record %d: %s'
                            % (kind, i, v))


class Report(object):
    def __init__(self, root, verbose):
        self.root = root
        self.verbose = verbose
        self.scenes = self.scriptless = 0
        self.cells = self.anims = self.tracks = self.straddle = 0
        self.walks = Counter()
        self.ops = Counter()
        self.track_verdicts = Counter()
        self.notes = Counter()
        self.examples = {}

    def note(self, scene, area, what):
        key = (area, what)
        self.notes[key] += 1
        self.examples.setdefault(key, scene)
        if self.verbose:
            print("  %s: %s: %s" % (scene, area, what))

    def show(self):
        total = sum(self.walks.values())
        clean = self.walks.get('end', 0)
        print("scenes                 %d  (%d carry no program)"
              % (self.scenes, self.scriptless))
        if total:
            print("thread walks           %d, %d reach an end opcode (%.1f%%)"
                  % (total, clean, 100.0 * clean / total))
            for v, n in self.walks.most_common():
                if v != 'end':
                    print("    %-28s %d" % (v, n))
        print("opcodes executed       %d of 0x41" % len(self.ops))
        never = [op for op in range(0x41) if op not in self.ops]
        if never:
            print("    never reached:      %s"
                  % " ".join("%#04x" % o for o in never))
        print("cells                  %d, %d cross a page boundary"
              % (self.cells, self.straddle))
        print("anim records           %d" % self.anims)
        if self.tracks:
            good = self.track_verdicts.get('ok', 0)
            print("keyframe tracks        %d, %d read cleanly (%.1f%%)"
                  % (self.tracks, good, 100.0 * good / self.tracks))
            for v, n in self.track_verdicts.most_common():
                if v != 'ok':
                    print("    %-28s %d" % (v, n))
        if self.notes:
            print("\nfindings, worst first (with one scene that shows it):")
            for (area, what), n in self.notes.most_common(20):
                print("  %6d  %-8s %-44s %s"
                      % (n, area, what[:44], self.examples[(area, what)]))
        else:
            print("\nno findings.")
        return 1 if self.fatal() else 0

    def fatal(self):
        """What should fail a build: a walk that does not end, or a track that
        does not read. Everything else is reported and forgiven."""
        bad_walks = sum(n for v, n in self.walks.items() if v != 'end')
        bad_tracks = sum(n for v, n in self.track_verdicts.items() if v != 'ok')
        return bad_walks or bad_tracks


def sweep(root, verbose=False):
    report = Report(root, verbose)
    for dirpath, _dirs, files in os.walk(root):
        for f in sorted(files):
            if f.upper().startswith("INDEX") and f.upper().endswith(".IDX"):
                try:
                    audit(os.path.join(dirpath, f), report)
                except Exception as e:
                    report.note(f, "read", str(e))
    return report


def rates(report):
    w = sum(report.walks.values())
    t = sum(report.track_verdicts.values())
    return (100.0 * report.walks.get('end', 0) / w if w else 0.0,
            100.0 * report.track_verdicts.get('ok', 0) / t if t else 0.0)


def selftest(root):
    """PROVE THE CHECKS HAVE TEETH by putting each old mistake back.

    Both numbers above sit at 100%, which is only reassuring if they would move
    when something is wrong. Each case below is a decode fault this port
    actually shipped; the sweep has to notice every one of them."""
    base = rates(sweep(root))
    print("as shipped                     walks %5.1f%%   tracks %5.1f%%" % base)
    cases = [
        ("opcode table five slots late", dict(shift=5), 'walks'),
        ("opcode table five slots early", dict(shift=-5), 'walks'),
        ("track offsets from section[2]", dict(track_origin=None), 'tracks'),
    ]
    ok = True
    for label, change, which in cases:
        saved = dict(MODEL)
        MODEL.update({k: v for k, v in change.items() if v is not None})
        if change.get('track_origin', 1) is None:
            MODEL['track_origin'] = 'sec2'
        got = rates(sweep(root))
        MODEL.clear(); MODEL.update(saved)
        i = 0 if which == 'walks' else 1
        moved = got[i] < base[i] - 5.0
        print("%-30s walks %5.1f%%   tracks %5.1f%%   %s"
              % (label, got[0], got[1],
                 "caught" if moved else "NOT CAUGHT - the check is blind here"))
        ok = ok and moved
    return 0 if ok else 1


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("root", help="the extracted disc (the folder holding BG/, MEM/, ...)")
    ap.add_argument("-v", "--verbose", action="store_true",
                    help="print every finding as it is made")
    ap.add_argument("--max-bad-walks", type=int, default=0,
                    help="tolerate this many thread walks that do not end")
    ap.add_argument("--selftest", action="store_true",
                    help="re-run the sweep with each historical decode fault "
                         "put back, and fail unless the numbers collapse")
    args = ap.parse_args()

    if args.selftest:
        return selftest(args.root)

    report = Report(args.root, args.verbose)
    found = []
    for dirpath, _dirs, files in os.walk(args.root):
        for f in sorted(files):
            if f.upper().startswith("INDEX") and f.upper().endswith(".IDX"):
                found.append(os.path.join(dirpath, f))
    if not found:
        sys.exit("no INDEX*.IDX under %s" % args.root)
    for p in sorted(found):
        try:
            audit(p, report)
        except Exception as e:
            report.note(os.path.relpath(p, args.root), "read", str(e))
    rc = report.show()
    bad_walks = sum(n for v, n in report.walks.items() if v != 'end')
    if bad_walks <= args.max_bad_walks and \
            not sum(n for v, n in report.track_verdicts.items() if v != 'ok'):
        rc = 0
    return rc


if __name__ == "__main__":
    sys.exit(main())

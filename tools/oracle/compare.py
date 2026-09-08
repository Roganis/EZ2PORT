#!/usr/bin/env python3
"""Diff two screen-oracle recordings - the ORIGINAL's and the PORT's - frame
by frame, and write a report a person (or Claude) can read without either
game running.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../../LICENSE.

    compare.py RUN_DIR            (RUN_DIR/orig and RUN_DIR/port -> RUN_DIR/report)
    compare.py A_DIR B_DIR OUT    (any two recordings)

What is compared, per aligned frame:

  * the DRAW LIST - every quad the frame issued: texture (by asset name),
    combiner mode, blend factors, the four vertices and their colours. A
    draw present on one side only is reported with the nearest same-texture
    draw on the other side and the offset to it, which is the one number
    that says "three pixels low" rather than "different".
  * the PIXELS, when both sides dumped them: mean absolute RGB difference
    and the share of pixels off by more than 16, plus side-by-side PNGs for
    the worst frames of every screen.

Alignment is by SCREEN, then by frame within the screen: each side's
recording lists the screens it entered by canonical name (S lines), the
common subsequence is matched, and frame i of one screen pairs with frame i
of its partner. A screen only one side has is reported, not paired.
"""
import os
import struct
import sys
from collections import Counter, defaultdict

import numpy as np

DRAW_REC = 116
DRAW_DT = np.dtype([
    ("frame", "<u4"), ("type", "<u4"), ("fvf", "<u4"), ("tex0", "<u4"),
    ("tex1", "<u4"), ("mode", "<u4"), ("src", "<u4"), ("dst", "<u4"),
    ("nverts", "<u4"),
    ("v", [("x", "<f4"), ("y", "<f4"), ("u", "<f4"), ("v", "<f4"), ("c", "<u4")], (4,)),
])
assert DRAW_DT.itemsize == DRAW_REC

TOP_DIRS = ("system", "bg", "sound", "video")


def norm_tex(name):
    """One spelling for an asset on both sides: lower case, forward slashes,
    no extension, and nothing above the game's own top folders."""
    if not name or name in ("?", "-"):
        return name or ""
    n = name.replace("\\", "/").lower()
    parts = n.split("/")
    for i, p in enumerate(parts):
        if p in TOP_DIRS:
            parts = parts[i:]
            break
    n = "/".join(parts)
    base, ext = os.path.splitext(n)
    if ext in (".bmp", ".abm", ".dds", ".png", ".tga"):
        n = base
    # The original loads the credit plate and a few others by bare file
    # name ("Credits_mask.bmp"), the port by full path: match on the file
    # name, keep the path for the report.
    return n.rsplit("/", 1)[-1]


class Recording:
    def __init__(self, d):
        self.dir = d
        self.side = os.path.basename(d)
        self.frames = []        # dicts per F line
        self.screens = []       # (name, seq, frame_at_entry)
        self.inputs = []        # (frame, text)
        self.header = {}
        self.ended = None
        self.pixfmt = None
        self.tex = {}           # id -> normalised name
        self.tex_raw = {}
        self.draws = None
        self._pix = None
        self.load()

    def load(self):
        with open(os.path.join(self.dir, "frames.txt")) as f:
            for line in f:
                w = line.split()
                if not w:
                    continue
                if w[0] == "F":
                    self.frames.append(dict(
                        frame=int(w[1]), seq=int(w[2]), vft=w[3], fis=int(w[4]),
                        ms=int(w[5]), d0=int(w[6]), dn=int(w[7]), pix=int(w[8])))
                elif w[0] == "S" and w[2] == "enter":
                    name = {"channel": "select", "name": "ranking"}.get(w[4], w[4])   # older port recordings
                    self.screens.append((name, int(w[5]), int(w[1])))
                elif w[0] == "I":
                    self.inputs.append((int(w[1]), " ".join(w[2:])))
                elif w[0] == "#":
                    if len(w) > 1 and w[1] == "pixel_format":
                        self.pixfmt = dict(kv.split("=") for kv in w[2:])
                    elif len(w) > 1 and w[1] == "ended":
                        self.ended = " ".join(w[2:])
                    elif len(w) > 1 and w[1] == "side":
                        self.side = w[2]
        tp = os.path.join(self.dir, "textures.txt")
        if os.path.exists(tp):
            with open(tp, errors="replace") as f:
                for line in f:
                    w = line.rstrip("\r\n").split("\t")
                    if len(w) >= 2:
                        self.tex_raw[int(w[0])] = w[1]
                        self.tex[int(w[0])] = norm_tex(w[1])
        dp = os.path.join(self.dir, "draws.bin")
        if os.path.exists(dp):
            self.draws = np.fromfile(dp, dtype=DRAW_DT)
        else:
            self.draws = np.zeros(0, dtype=DRAW_DT)
        # frames by (screen seq) for pairing
        self.by_seq = defaultdict(list)
        for fr in self.frames:
            self.by_seq[fr["seq"]].append(fr)

    def texname(self, i):
        if i == 0:
            return ""
        return self.tex.get(int(i), "?%d" % i)

    def frame_draws(self, fr):
        return self.draws[fr["d0"]:fr["d0"] + fr["dn"]]

    def pixels(self, fr):
        """The frame as an HxWx3 uint8 RGB array, or None."""
        if fr["pix"] < 0 or not self.pixfmt:
            return None
        w, h = int(self.pixfmt["w"]), int(self.pixfmt["h"])
        bpp = int(self.pixfmt["bpp"])
        if self._pix is None:
            pr = os.path.join(self.dir, "pixels.raw")
            if not os.path.exists(pr):      # recorded with --pixels 0
                return None
            self._pix = np.memmap(pr, dtype=np.uint8, mode="r")
        n = w * h * (bpp // 8)
        off = fr["pix"] * n
        if off + n > self._pix.shape[0]:
            return None
        raw = np.array(self._pix[off:off + n]).reshape(h, w, bpp // 8)
        rmask = int(self.pixfmt.get("rmask", "00ff0000"), 16)
        if bpp == 32:
            if rmask == 0x000000ff:      # RGBA in memory (the port)
                return raw[:, :, :3]
            return raw[:, :, [2, 1, 0]]  # BGRX in memory (the original)
        if bpp == 16:
            v = raw[:, :, 0].astype(np.uint16) | (raw[:, :, 1].astype(np.uint16) << 8)
            r = ((v >> 11) & 31) << 3
            g = ((v >> 5) & 63) << 2
            b = (v & 31) << 3
            return np.stack([r, g, b], axis=-1).astype(np.uint8)
        return None


# The record's `type`: 5 a D3D triangle strip (both sides), 1 a DirectDraw
# Blt and 3 a BltFast (the original only), 2 a COLORFILL Blt (original) and
# 0 the port's ezFillRect. A blit and a quad of the same picture at the same
# place are the same draw for the comparison, so both fold to "q" and the
# two fills to "f"; the combiner and blend are meaningless for a blit and
# are not compared there.
def kind_of(t):
    return "f" if t in (0, 2) else "q"


# COORDINATES. Direct3D 7 puts a pixel's centre on the integer, so the
# original writes a sprite at x as a quad from x - 0.5; OpenGL puts it on the
# half, so the port writes the same sprite from x - 1 and lands on the same
# pixels (the warning screen compares pixel-identical). The port's vertex
# plus a half is the original's vertex for that family. The original's
# OTHER family (drawRect @0x40a4c0 and the digit draws through it) writes
# whole-pixel coordinates, x - 1, and the port's whole-pixel quad covers the
# same pixels; comparing after a floor() serves both families, where a
# half-pixel quantum reported every digit on the field as "+0.5, +0.5".
def canon_xy(rec, x, y):
    if rec.side == "port":
        return x + 0.5, y + 0.5
    return x, y


def quant(v):
    import math
    return float(math.floor(v + 1e-6))


import re
NUM_RE = re.compile(r"\d+")


def group_of(tex):
    """`srf_26`, `title0015`, `time_3` -> `srf_#`, `title#`, `time_#`: the
    offender table is per picture family, not per glyph."""
    return NUM_RE.sub("#", tex) if tex else tex


def draw_key(rec, d):
    """A hashable summary of one draw, coordinates to the half pixel and
    the vertices as a set, since the two sides wind their strips differently."""
    v = d["v"]
    t = int(d["type"])
    # A LINE (two vertices) carries the original's own one-pixel bias, not
    # the texture family's half: the port's line at x records at x - 1 as
    # the original's does, so it takes no half-pixel shift.
    # ...and so does an UNTEXTURED quad: the original's drawRect family
    # (m40a5a0 and kin) writes x - 1 like the lines, and the port's
    # ezDrawRect does the same, so neither takes the texture family's half.
    line = int(d["nverts"]) == 2 or (t == 5 and rec.texname(d["tex0"]) in ("", "-", "?"))
    cxy = (lambda x, y: (x, y)) if line else (lambda x, y: canon_xy(rec, x, y))
    verts = tuple(sorted((lambda xy: (quant(xy[0]), quant(xy[1])))(cxy(float(v[i]["x"]), float(v[i]["y"]))) + (
                          round(float(v[i]["u"]), 3), round(float(v[i]["v"]), 3),
                          int(v[i]["c"])) for i in range(min(4, int(d["nverts"])))))
    blit = t in (1, 2, 3)
    return (rec.texname(d["tex0"]), rec.texname(d["tex1"]) if not blit else "",
            kind_of(t), -1 if blit else int(d["mode"]),
            0 if blit else int(d["src"]), 0 if blit else int(d["dst"]), verts)


def draw_bbox(d):
    v = d["v"]
    n = min(4, int(d["nverts"]))
    xs = [float(v[i]["x"]) for i in range(n)]
    ys = [float(v[i]["y"]) for i in range(n)]
    return (min(xs), min(ys), max(xs), max(ys)) if n else (0, 0, 0, 0)


# VIDEO. The original's video player creates its surface ("VIDEOTEX") but
# under Proton never draws it - the WMV decode yields nothing - so a video
# background is black on that side and a moving picture on the port's
# ("pixels", the frame texture). Neither the draw nor the pixels can be
# compared there: the video quads are left out of the draw diff, and a frame
# that had one is flagged so its pixel numbers are read as "video present".
VIDEO_TEX = ("pixels", "videotex")


def is_video(rec, d):
    return rec.texname(d["tex0"]) in VIDEO_TEX


def compare_draws(A, fa, B, fb):
    """Multiset diff of the two frames' draws. Returns (common, onlyA, onlyB,
    offsets) where offsets lists (tex, dx, dy) for A-only draws that have a
    same-texture partner on B."""
    da, db = A.frame_draws(fa), B.frame_draws(fb)
    ka = Counter(draw_key(A, d) for d in da if not is_video(A, d))
    kb = Counter(draw_key(B, d) for d in db if not is_video(B, d))
    common = sum((ka & kb).values())
    onlyA = list((ka - kb).elements())
    onlyB = list((kb - ka).elements())
    # nearest same-texture partner for the unmatched, for an offset
    offsets = []
    b_by_tex = defaultdict(list)
    for k in onlyB:
        b_by_tex[k[0]].append(k)
    for k in onlyA:
        cands = b_by_tex.get(k[0])
        if not cands or not k[6]:
            continue
        ax, ay = k[6][0][0], k[6][0][1]
        best = min(cands, key=lambda c: abs(c[6][0][0] - ax) + abs(c[6][0][1] - ay) if c[6] else 1e9)
        if best[6]:
            offsets.append((k[0], best[6][0][0] - ax, best[6][0][1] - ay, k, best))
    return common, onlyA, onlyB, offsets


def pixel_diff(pa, pb):
    if pa is None or pb is None or pa.shape != pb.shape:
        return None
    d = np.abs(pa.astype(np.int16) - pb.astype(np.int16))
    mean = float(d.mean())
    share = float((d.max(axis=2) > 16).mean())
    return mean, share, d


def best_shift(A, fa_list, B, fb_list, span=150, samples=12):
    """For a screen keyed on time rather than frames (play), the frame
    offset of B against A that makes the pixels agree best: the median over
    a few sample frames of the shift with the least mean difference. Frames
    with a video quad are skipped. Returns (shift, mean diff at it) or None."""
    n = min(len(fa_list), len(fb_list))
    if n < span * 3:
        return None
    picks = [int(n * (k + 1) / (samples + 1)) for k in range(samples)]
    shifts = []
    for i in picks:
        pa = A.pixels(fa_list[i])
        if pa is None or any(is_video(A, d) for d in A.frame_draws(fa_list[i])):
            continue
        best = None
        for sft in range(-span, span + 1, 3):
            j = i + sft
            if j < 0 or j >= len(fb_list):
                continue
            pb = B.pixels(fb_list[j])
            if pb is None:
                continue
            m = float(np.abs(pa.astype(np.int16) - pb.astype(np.int16)).mean())
            if best is None or m < best[1]:
                best = (sft, m)
        if best:
            shifts.append(best)
    if not shifts:
        return None
    shifts.sort()
    mid = shifts[len(shifts) // 2]
    return mid


def align_screens(A, B):
    """Pairs of (screenA, screenB) by canonical name in order, longest common
    subsequence over the names both sides can produce."""
    na = [s[0] for s in A.screens]
    nb = [s[0] for s in B.screens]
    L = [[0] * (len(nb) + 1) for _ in range(len(na) + 1)]
    for i in range(len(na) - 1, -1, -1):
        for j in range(len(nb) - 1, -1, -1):
            if na[i] == nb[j]:
                L[i][j] = L[i + 1][j + 1] + 1
            else:
                L[i][j] = max(L[i + 1][j], L[i][j + 1])
    pairs, i, j = [], 0, 0
    while i < len(na) and j < len(nb):
        if na[i] == nb[j]:
            pairs.append((A.screens[i], B.screens[j]))
            i += 1
            j += 1
        elif L[i + 1][j] >= L[i][j + 1]:
            i += 1
        else:
            j += 1
    return pairs


def save_png(path, arr):
    from PIL import Image
    Image.fromarray(np.ascontiguousarray(arr)).save(path)


def side_by_side(pa, pb, d):
    h, w = pa.shape[:2]
    out = np.zeros((h, w * 3 + 8, 3), dtype=np.uint8)
    out[:, :w] = pa
    out[:, w + 4:2 * w + 4] = pb
    amp = np.clip(d.max(axis=2) * 4, 0, 255).astype(np.uint8)
    out[:, 2 * w + 8:, 0] = amp
    out[:, 2 * w + 8:, 1] = amp // 3
    out[:, 2 * w + 8:, 2] = amp // 3
    return out


def fmt_draw(k):
    tex, tex1, typ, mode, src, dst, verts = k
    if verts:
        xs = [v[0] for v in verts]
        ys = [v[1] for v in verts]
        box = "%g,%g-%g,%g" % (min(xs), min(ys), max(xs), max(ys))
        col = "%08x" % verts[0][4]
    else:
        box, col = "-", "-"
    return "%s%s %s m%d b%d/%d [%s] %s" % (tex or "(none)", "+" + tex1 if tex1 else "",
                                           typ, mode, src, dst, box, col)


def main(argv):
    if len(argv) == 1:
        run = argv[0]
        adir, bdir, out = os.path.join(run, "orig"), os.path.join(run, "port"), os.path.join(run, "report")
    elif len(argv) == 3:
        adir, bdir, out = argv
    else:
        sys.exit(__doc__)
    A, B = Recording(adir), Recording(bdir)
    os.makedirs(out, exist_ok=True)
    rep = []
    w = rep.append

    w("# Screen oracle report\n")
    w("| side | dir | frames | screens | ended |")
    w("|---|---|---|---|---|")
    for R in (A, B):
        w("| %s | %s | %d | %s | %s |" % (R.side, R.dir, len(R.frames),
                                         " > ".join(s[0] for s in R.screens), R.ended or "NOT ENDED"))
    w("")
    if A.inputs or B.inputs:
        w("## Script input as delivered\n")
        w("| %s frame | %s frame | action |" % (A.side, B.side))
        w("|---|---|---|")
        for (fa, ta), (fb, tb) in zip(A.inputs, B.inputs):
            w("| %d | %d | %s%s |" % (fa, fb, ta, "" if ta == tb else " / " + tb))
        if len(A.inputs) != len(B.inputs):
            w("\n%d vs %d actions delivered - the sides diverged in what they reached.\n"
              % (len(A.inputs), len(B.inputs)))
        w("")

    pairs = align_screens(A, B)
    onlyA = [s[0] for s in A.screens if s not in [p[0] for p in pairs]]
    onlyB = [s[0] for s in B.screens if s not in [p[1] for p in pairs]]
    if onlyA or onlyB:
        w("Screens without a partner: %s only %s; %s only %s.\n"
          % (A.side, onlyA or "-", B.side, onlyB or "-"))

    w("## Per screen\n")
    w("| screen | %s frames | %s frames | draw match | pixel mean diff | pixels off >16 | worst frame |"
      % (A.side, B.side))
    w("|---|---|---|---|---|---|---|")
    details = []
    shifts = {}
    for sa, sb in pairs:
        fa_list, fb_list = A.by_seq[sa[1]], B.by_seq[sb[1]]
        if sa[0] == "play":
            bs = best_shift(A, fa_list, B, fb_list)
            if bs and bs[0]:
                # the port's list is re-based so frame i pairs with i + shift
                shifts[(sa, sb)] = bs[0]
                if bs[0] > 0:
                    fb_list = fb_list[bs[0]:]
                else:
                    fa_list = fa_list[-bs[0]:]
        # THE CHART IS PAIRED BY ITS CLOCK, NOT BY FRAME INDEX. Both sides
        # stall - the original for whole seconds under Proton (frame 328 of
        # play5k_hits took 2.5 s), the port for a few hundred ms - and the
        # play screen is keyed on the stage clock, so frame i on one side is
        # a different chart time from frame i on the other. Each original
        # chart frame takes the port frame nearest in ms since the chart's
        # first present; the two clocks were zeroed at the same event (the
        # song's start) on both sides.
        if sa[0] == "chart" and fa_list and fb_list:
            ta0, tb0 = fa_list[0]["ms"], fb_list[0]["ms"]
            tb = [fr["ms"] - tb0 for fr in fb_list]

            def pair_at(offset, frames_a):
                out = []
                j = 0
                for fr in frames_a:
                    t = fr["ms"] - ta0 + offset
                    while j + 1 < len(tb) and abs(tb[j + 1] - t) <= abs(tb[j] - t):
                        j += 1
                    out.append(fb_list[j])
                return out

            # The two marks are not the same instant relative to their
            # zeros (the original's song clock starts some ms after the
            # hooked start() call): search a small clock offset on a sample
            # of frames and keep the one that pairs the most draws.
            sample = fa_list[100:3000:37]
            best = (None, 0)
            for off in range(-24, 25, 2):
                pb = pair_at(off, sample)
                common = sum(compare_draws(A, fa, B, fb)[0] for fa, fb in zip(sample, pb))
                if common > best[1]:
                    best = (off, common)
            shifts[(sa, sb)] = "%+d ms" % best[0]
            fb_list = pair_at(best[0], fa_list)
        n = min(len(fa_list), len(fb_list))
        tot_common = tot_a = tot_b = 0
        pix_means, pix_shares = [], []
        n_video = 0
        worst = (0.0, -1)
        tl_common, tl_total, tl_pix = Counter(), Counter(), defaultdict(list)
        offenders = Counter()
        offsets_by_tex = defaultdict(list)
        examples = {}
        for i in range(n):
            fa, fb = fa_list[i], fb_list[i]
            common, oa, ob, offs = compare_draws(A, fa, B, fb)
            tot_common += common
            tot_a += len(oa)
            tot_b += len(ob)
            for k in oa:
                offenders[("only-" + A.side, group_of(k[0]))] += 1
                examples.setdefault(("only-" + A.side, group_of(k[0])), (i, k))
            for k in ob:
                offenders[("only-" + B.side, group_of(k[0]))] += 1
                examples.setdefault(("only-" + B.side, group_of(k[0])), (i, k))
            for tex, dx, dy, ka, kb in offs:
                offsets_by_tex[group_of(tex)].append((dx, dy))
            # A frame with a video quad is compared OUTSIDE it: the port's
            # frame texture names where the movie lands, and everything
            # else on the frame - the field, the panels, the digits - is
            # still the game's own drawing on both sides.
            vboxes = [draw_bbox(d) for d in B.frame_draws(fb) if is_video(B, d)] + \
                     [draw_bbox(d) for d in A.frame_draws(fa) if is_video(A, d)]
            video = bool(vboxes)
            pa, pb = A.pixels(fa), B.pixels(fb)
            if video and pa is not None and pb is not None and pa.shape == pb.shape:
                mask = np.ones(pa.shape[:2], dtype=bool)
                for (x0, y0, x1, y1) in vboxes:
                    ys, ye = max(0, int(y0)), min(pa.shape[0], int(y1) + 1)
                    xs, xe = max(0, int(x0)), min(pa.shape[1], int(x1) + 1)
                    if ye > ys and xe > xs:
                        mask[ys:ye, xs:xe] = False
                if mask.any():
                    da = np.abs(pa.astype(np.int16) - pb.astype(np.int16))
                    dm = da[mask]
                    pd = (float(dm.mean()), float((dm.max(axis=1) > 16).mean()), da * mask[:, :, None])
                else:
                    pd = None
            else:
                pd = None if video else pixel_diff(pa, pb)
            if video:
                n_video += 1
            if pd:
                pix_means.append(pd[0])
                pix_shares.append(pd[1])
                if pd[0] > worst[0]:
                    worst = (pd[0], i)
            bucket = i // 60
            tl_common[bucket] += common
            tl_total[bucket] += common + max(len(oa), len(ob))
            if pd:
                tl_pix[bucket].append(pd[0])
        total = tot_common + max(tot_a, tot_b)
        match = (100.0 * tot_common / total) if total else 100.0
        pm = ("%.2f%s" % (np.mean(pix_means), " (outside the video)" if n_video else "")) if pix_means else ("video" if n_video else "-")
        ps = ("%.1f%%" % (100 * np.mean(pix_shares))) if pix_shares else "-"
        wf = ("%d (%.1f)" % (worst[1], worst[0])) if worst[1] >= 0 else "-"
        w("| %s | %d | %d | %.1f%% | %s | %s | %s |" % (sa[0], len(fa_list), len(fb_list), match, pm, ps, wf))
        details.append((sa, sb, n, offenders, offsets_by_tex, examples, worst, fa_list, fb_list,
                        (tl_common, tl_total, tl_pix)))
    w("")

    for sa, sb, n, offenders, offsets_by_tex, examples, worst, fa_list, fb_list, tl in details:
        w("## %s (%s seq %d, %s seq %d)\n" % (sa[0], A.side, sa[1], B.side, sb[1]))
        if sa[0] == "play":
            bs = best_shift(A, fa_list, B, fb_list)
            if bs:
                w("Timing: the port's frames agree best with the original's shifted by "
                  "%+d frames (mean pixel diff %.1f there). A shift of zero means the "
                  "chart starts on the same frame after the screen's entry. The draw "
                  "and pixel figures below are taken at that shift.\n" % bs)
        if len(fa_list) != len(fb_list):
            w("Length differs: %d vs %d frames; compared the first %d.\n" % (len(fa_list), len(fb_list), n))
        tl_common, tl_total, tl_pix = tl
        if tl_total:
            # one cell per second: draw match %, then the pixel mean diff
            cells = []
            for b in sorted(tl_total):
                m = 100.0 * tl_common[b] / tl_total[b] if tl_total[b] else 100.0
                px = ("%.0f" % np.mean(tl_pix[b])) if tl_pix.get(b) else "-"
                cells.append("%d:%.0f%%/%s" % (b, m, px))
            w("Timeline, one cell a second - `s:draw-match/pixel-diff`:\n")
            w("    " + "  ".join(cells) + "\n")
        if offenders:
            w("| where | texture | frames | typical offset (dx, dy) | example |")
            w("|---|---|---|---|---|")
            for (where, tex), cnt in offenders.most_common(30):
                offs = offsets_by_tex.get(tex)
                if offs:
                    dx = np.median([o[0] for o in offs])
                    dy = np.median([o[1] for o in offs])
                    off = "%+g, %+g" % (dx, dy)
                else:
                    off = "-"
                i, k = examples[(where, tex)]
                w("| %s | %s | %d | %s | f%d %s |" % (where, tex or "(none)", cnt, off, i, fmt_draw(k)))
            w("")
        else:
            w("Every draw matched on every compared frame.\n")
        # pictures: the worst frame and a few spread over the screen
        picks = sorted(set([worst[1]] + [int(n * t) for t in (0.0, 0.25, 0.5, 0.75)] + [n - 1]))
        for i in picks:
            if i < 0 or i >= n:
                continue
            pa, pb = A.pixels(fa_list[i]), B.pixels(fb_list[i])
            pd = pixel_diff(pa, pb)
            if not pd:
                continue
            name = "%s-%02d-f%04d.png" % (sa[0], sa[1], i)
            save_png(os.path.join(out, name), side_by_side(pa, pb, pd[2]))
            w("* frame %d: mean diff %.2f, %.1f%% off - ![%s](%s)" % (i, pd[0], 100 * pd[1], name, name))
        w("")

    with open(os.path.join(out, "report.md"), "w") as f:
        f.write("\n".join(rep) + "\n")
    print("\n".join(rep[:40]))
    print("compare: report in", os.path.join(out, "report.md"))


if __name__ == "__main__":
    main(sys.argv[1:])

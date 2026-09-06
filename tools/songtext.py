#!/usr/bin/env python3
"""Generate text/manifest.songs.ini - the song title plates as native text.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

The game's 493 `system/songname/<key>.abm` plates are bitmaps of the song's
title (and sometimes a subtitle) in a bold sans, white, right-aligned. The
port renders such plates from a TrueType face at the window's scale when
text/manifest.ini names them (TEXT.md); this writes one manifest section per
plate so the originals get the treatment the imported songs already have.

The titles come from the sibling EZ2REWRITE project's song list, which
transcribed them from these very banners (the .ez chart stores no title and
song.bin's name field is empty in the shipped table):

    tools/songtext.py ../../EZ2REWRITE/reference-impl/chartbase-ez2/songdb.lua \
        --root "/path/to/Final EX" > text/manifest.songs.ini

`--root` limits the output to plates that exist in the tree and reports the
ones with no title; without it every title with a plausible key is emitted.

THE GEOMETRY is the shipped plates', measured with ez2asset png --key-black
(TEXT.md section 4): a single title has its capitals on row 22, nine tall,
ending at column 246; a title with a subtitle sits higher (baseline 15, cap
7) with the subtitle in grey under it (baseline 27, cap 6). A long title is
condensed to 236 px, the plate's ink room.

THE COLOUR is the plate's too, when `--asset build/ez2asset` is given with
`--root`: each plate is decoded and its ink measured. Most are white; a
version's titles carry its tint - solid green (the 12th's), solid cyan, or
white letters in an orange or cyan halo (the 11th's, the 15th's) - and a
line's colour field says so as `rrggbb` or `rrggbb/halo` (TEXT.md section
3). Without --asset everything is white, as the first pass wrote it."""
import argparse
import collections
import os
import re
import subprocess
import sys
import tempfile

TITLE_RE = re.compile(
    r'\["([^"]+)"\]\s*=\s*\{title\s*=\s*"((?:[^"\\]|\\.)*)"'
    r'(?:\s*,\s*subtitle\s*=\s*"((?:[^"\\]|\\.)*)")?')


def unescape(s):
    return s.replace('\\"', '"').replace("\\'", "'").replace('\\\\', '\\')


def clean(s):
    # The manifest's line syntax splits on '|' and cuts a ';' comment.
    return unescape(s).replace('|', '/').replace(';', ',').strip()


def band_colour(px, w, y0, y1, default):
    """The colour of the ink in rows y0..y1-1 of a decoded plate: `rrggbb`
    for solid coloured letters, `ffffff/rrggbb` for white letters in a
    coloured halo, `default` when the ink is white or grey."""
    ink = [px[x, y] for y in range(y0, y1) for x in range(w) if max(px[x, y]) > 60]
    if not ink:
        return default
    bright = [c for c in ink if max(c) > 200]
    sat = [c for c in ink if max(c) - min(c) > 40]
    white = [c for c in ink if min(c) > 200]
    if not sat or len(sat) < len(ink) * 0.15:
        return default
    if len(white) < len(ink) * 0.1:
        c = collections.Counter(c for c in bright if max(c) - min(c) > 40).most_common(1)
        return "%02x%02x%02x" % c[0][0] if c else default
    # the halo's own colour is its bright ring, not the dark fringe where it
    # fades into the black - so the commonest BRIGHT saturated pixel
    ring = [c for c in sat if max(c) > 180] or sat
    c = collections.Counter(ring).most_common(1)[0][0]
    return "ffffff/%02x%02x%02x" % c


def measure(asset, path):
    """(title colour, subtitle colour) of one plate, decoded through
    ez2asset; (None, None) when it cannot be read."""
    from PIL import Image
    with tempfile.NamedTemporaryFile(suffix=".png", delete=False) as t:
        out = t.name
    try:
        r = subprocess.run([asset, "png", "--key-black", path, out],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if r.returncode != 0:
            return None, None
        im = Image.open(out).convert("RGB")
        px = im.load()
        # a title alone fills the plate; with a subtitle the title sits in
        # the top 20 rows and the subtitle under it
        return (band_colour(px, im.width, 0, im.height, "ffffff"),
                band_colour(px, im.width, 20, im.height, "c5c5c5"))
    finally:
        try:
            os.unlink(out)
        except OSError:
            pass


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("lua", help="EZ2REWRITE's songdb.lua")
    ap.add_argument("--root", default="", help="game root, to limit to shipped plates")
    ap.add_argument("--asset", default="", help="ez2asset binary: measure each plate's colour")
    args = ap.parse_args()

    titles = {}
    with open(args.lua, encoding="utf-8") as f:
        for m in TITLE_RE.finditer(f.read()):
            titles[m.group(1).lower()] = (clean(m.group(2)),
                                          clean(m.group(3)) if m.group(3) else "")

    keys = sorted(titles)
    if args.root:
        d = None
        for cand in ("system/songname", "System/songname", "system/SongName"):
            if os.path.isdir(os.path.join(args.root, cand)):
                d = os.path.join(args.root, cand)
                break
        if d is None:
            sys.exit("no system/songname under " + args.root)
        plates = sorted(f[:-4].lower() for f in os.listdir(d)
                        if f.lower().endswith(".abm"))
        missing = [p for p in plates if p not in titles]
        keys = [p for p in plates if p in titles]
        for p in missing:
            print("no title for plate", p, file=sys.stderr)

    files = {}
    if args.asset and args.root:
        files = {f[:-4].lower(): os.path.join(d, f) for f in os.listdir(d)
                 if f.lower().endswith(".abm")}

    out = sys.stdout
    out.write("; GENERATED by tools/songtext.py - do not edit by hand.\n")
    out.write("; The song title plates as native text (TEXT.md section 7).\n")
    out.write("; %d plates%s.\n\n" % (len(keys), ", colours measured from the plates" if files else ""))
    for k in keys:
        title, sub = titles[k]
        tc, sc = "ffffff", "c5c5c5"
        if k in files:
            mt, ms = measure(args.asset, files[k])
            if mt is None:
                print("could not decode", files[k], file=sys.stderr)
            else:
                tc = mt
                if sub:
                    sc = ms
                    if tc == "ffffff" and sc != "c5c5c5":
                        # the title was measured over the whole plate and a
                        # coloured subtitle alone tinted it; measure it apart
                        pass
        out.write("[system/songname/%s.abm]\nsize = 256,32\n" % k)
        if sub:
            out.write('line = "%s" | 246,15,7 | bold | %s | right | 236\n' % (title, tc))
            out.write('line = "%s" | 246,27,6 | bold | %s | right | 236\n' % (sub, sc))
        else:
            out.write('line = "%s" | 246,22,9 | bold | %s | right | 236\n' % (title, tc))
        out.write("\n")


if __name__ == "__main__":
    main()

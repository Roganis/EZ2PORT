#!/usr/bin/env python3
"""review.py - shoot every screen with and without a theme, side by side.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../../LICENSE.

    tools/theme/review.py --root "<game root>" --theme ~/.config/ez2port/themes/moon \
        --out build/theme/review [--screens title,mode,modeintro] [--play build/ez2play]

For each screen it runs ez2play twice, headless (SDL offscreen, dummy
audio), once plain and once with `--theme`, at the frame the screen's own
shot hook fires (THEMEGEN.md 3b: the title past the coin intro, the mode
select and the mode intro on their one frame), and writes
`<out>/<screen>.png` with the original on the left and the theme on the
right, plus `<out>/sheet.png` stacking them all. The recipe per screen is
in SCREENS below; add a screen by adding a row. NOTHING THIS WRITES MAY BE
COMMITTED: the pictures are the user's game data.
"""
import argparse, os, subprocess, sys
from PIL import Image, ImageDraw

# name -> (extra ez2play args, shot-skip)
SCREENS = {
    "title":     (["--select", "--fast", "--frames", "1"], 200),   # no --auto: it would START at frame 30
    "mode":      (["--select", "--auto", "--fast", "--frames", "1"], 0),
    "modeintro": (["--select", "--auto", "--fast", "--frames", "1"], 0),
}


def shoot(play, exe, root, theme, screen, skip, extra, out_bmp):
    env = dict(os.environ, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy")
    cmd = [play, "--exe", exe, "--root", root] + (["--theme", theme] if theme else []) + extra + \
          ["--screen", screen, "--shot-skip", str(skip), "--shot", out_bmp]
    try:
        r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=120)
        ok = "screenshot: written" in r.stdout
    except subprocess.TimeoutExpired:
        ok = os.path.exists(out_bmp)       # the title waits for START; the shot is already on disk
    return ok and os.path.exists(out_bmp)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--root", required=True)
    ap.add_argument("--exe", default=None, help="default <root>/EZ2AC_Unpacked.exe")
    ap.add_argument("--theme", required=True)
    ap.add_argument("--out", default="build/theme/review")
    ap.add_argument("--play", default="build/ez2play")
    ap.add_argument("--screens", default=",".join(SCREENS))
    a = ap.parse_args()
    exe = a.exe or os.path.join(a.root, "EZ2AC_Unpacked.exe")
    os.makedirs(a.out, exist_ok=True)
    rows = []
    for name in a.screens.split(","):
        extra, skip = SCREENS[name]
        pair = []
        for label, theme in (("original", None), ("theme", a.theme)):
            bmp = os.path.join(a.out, "%s-%s.bmp" % (name, label))
            if os.path.exists(bmp):
                os.unlink(bmp)
            if not shoot(a.play, exe, a.root, theme, name, skip, extra, bmp):
                print("%s %s: no shot" % (name, label), file=sys.stderr)
                pair.append(Image.new("RGB", (640, 480), (40, 0, 0)))
            else:
                pair.append(Image.open(bmp).convert("RGB").resize((640, 480), Image.LANCZOS))
        row = Image.new("RGB", (1280 + 8, 480 + 24), (16, 16, 16))
        row.paste(pair[0], (0, 24))
        row.paste(pair[1], (648, 24))
        d = ImageDraw.Draw(row)
        d.text((4, 4), name + " - original", fill=(220, 220, 220))
        d.text((652, 4), name + " - " + os.path.basename(a.theme.rstrip("/")), fill=(220, 220, 220))
        row.save(os.path.join(a.out, name + ".png"))
        rows.append(row)
        print("%-10s %s" % (name, os.path.join(a.out, name + ".png")))
    sheet = Image.new("RGB", (rows[0].width, sum(r.height for r in rows)), (16, 16, 16))
    y = 0
    for r in rows:
        sheet.paste(r, (0, y))
        y += r.height
    sheet.save(os.path.join(a.out, "sheet.png"))
    print("sheet     ", os.path.join(a.out, "sheet.png"))


if __name__ == "__main__":
    main()

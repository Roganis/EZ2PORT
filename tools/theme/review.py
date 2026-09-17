#!/usr/bin/env python3
"""review.py - shoot every screen with and without a theme, side by side.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../../LICENSE.

    tools/theme/review.py --root "<game root>" --theme ~/.config/ez2port/themes/moon \
        --out build/theme/review [--screens all | title,mode,...] [--play build/ez2play]

For each screen it runs ez2play twice, headless (SDL offscreen, dummy
audio), once plain and once with `--theme`, at the frame SCREENS names
(`ez2play --start NAME --shot-exit`: every screen alone, the select, play
and result through an autoplayed session), and writes
`<out>/<screen>.png` with the original on the left and the theme on the
right, plus `<out>/sheet.png` stacking them all. The recipe per screen is
in SCREENS below; add a screen by adding a row. NOTHING THIS WRITES MAY BE
COMMITTED: the pictures are the user's game data.
"""
import argparse, os, subprocess, sys
from PIL import Image, ImageDraw

# name -> (extra ez2play args, shot-skip). `--start` runs the screen alone
# (ez2play/main.c run_start_screen); a manifest screen shoots at frame N-1
# of `--frames N` (its natural shot is its LAST frame, black after the fade);
# the title shoots past the coin intro; the select / play / result are
# reached by an autoplayed 5KeyMix session.
SCREENS = {
    # name:        (ez2play args, shot-skip, the shot's screen name, manifest)
    "warning":      (["--start", "warning", "--frames", "90"], 0, "warning", "warning.ini"),
    "title":        (["--start", "title"], 200, "title", "title.ini"),
    "mode":         (["--start", "mode"], 0, "mode", "modeselect.ini"),
    "modeintro":    (["--start", "modeintro", "--frames", "90"], 0, "modeintro", "modeintro.ini"),
    "select":       (["--select", "--auto", "--mode", "5KeyMix"], 150, "select", "select.ini"),   # past the mode intro drawn over its first frames
    "play":         (["--select", "--auto", "--mode", "5KeyMix"], 600, "play", None),
    "result":       (["--select", "--auto", "--mode", "5KeyMix"], 0, "result", "result.ini"),
    "interlude":    (["--start", "interlude", "--frames", "90"], 0, "modeintro", "interlude.ini"),
    "gameover":     (["--start", "gameover", "--frames", "90"], 0, "gameover", "gameover.ini"),
    "ending":       (["--start", "ending", "--frames", "90"], 0, "ending", "ending.ini"),
    "name":         (["--start", "name", "--frames", "90"], 0, "name", "ranking.ini"),
    "test":         (["--start", "test", "--frames", "2"], 0, "test", "testmenu.ini"),
    "warningshort": (["--start", "warningshort", "--frames", "90"], 0, "warningshort", "warningshort.ini"),
    "tutorial":     (["--start", "tutorial", "--frames", "90"], 0, None, "tutorial.ini"),
}
# the screens `--screens` covers by default: the quick ones
DEFAULT = ["title", "mode", "modeintro", "gameover", "ending"]


def shot_cmd(play, exe, root, themes, screen, out_bmp):
    """The ez2play command line that writes `out_bmp` for `screen` and exits.
    `themes` is a list of theme folders, first wins. A screen not in SCREENS
    is taken as a custom manifest (screens/NAME.ini)."""
    extra, skip, want, _ = SCREENS.get(screen, (["--start", screen, "--frames", "90"], 0, None, None))
    cmd = [play, "--exe", exe, "--root", root]
    for t in themes or []:
        cmd += ["--theme", t]
    # no screen name: --start runs that one screen, so its first shot is it
    return cmd + ["--fast"] + extra + (["--screen", want] if want else []) + \
        ["--shot-skip", str(skip), "--shot", out_bmp, "--shot-exit"]


def manifest_of(screen):
    """screens/<file> for a screen name, or None (play has no manifest)."""
    if screen in SCREENS:
        return SCREENS[screen][3]
    return screen + ".ini"


def shoot(play, exe, root, theme, screen, out_bmp, timeout=120):
    env = dict(os.environ, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy")
    cmd = shot_cmd(play, exe, root, [theme] if theme else [], screen, out_bmp)
    try:
        r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=timeout)
        ok = "screenshot: written" in r.stdout
    except subprocess.TimeoutExpired:
        ok = False
    return ok and os.path.exists(out_bmp)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--root", required=True)
    ap.add_argument("--exe", default=None, help="default <root>/EZ2AC_Unpacked.exe")
    ap.add_argument("--theme", required=True)
    ap.add_argument("--out", default="build/theme/review")
    ap.add_argument("--play", default="build/ez2play")
    ap.add_argument("--screens", default=",".join(DEFAULT),
                    help="comma list, or 'all': " + " ".join(SCREENS))
    a = ap.parse_args()
    exe = a.exe or os.path.join(a.root, "EZ2AC_Unpacked.exe")
    os.makedirs(a.out, exist_ok=True)
    rows = []
    names = list(SCREENS) if a.screens == "all" else a.screens.split(",")
    for name in names:
        pair = []
        for label, theme in (("original", None), ("theme", a.theme)):
            bmp = os.path.join(a.out, "%s-%s.bmp" % (name, label))
            if os.path.exists(bmp):
                os.unlink(bmp)
            if not shoot(a.play, exe, a.root, theme, name, bmp):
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

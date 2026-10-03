#!/usr/bin/env python3
"""test_flow.py - a theme's skips and variants, played (MODDING.md 5.2 R1-R3).

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    tests/test_flow.py EZ2PLAY SCRATCH

tests/test_flowspec.c holds the flow file's reading; this holds what the
game does with it, driven by an oracle script (ez2/oscript.h) through a
whole credit with a throwaway config and theme in SCRATCH:

  1. a theme that skips the warning and the mode select (mode = 5KeyMix)
     and has no difficulty page: the title goes straight to the select,
     B4 raises the wheel's tier, B1 plays it - the HD chart - and a skip
     of the song select is refused with its reason;
  2. the same theme with `difficulty = page`: B1 opens the page and no
     stage starts;
  3. faithful mode: the warning runs and no flow line is printed.

It needs the game (EZ2_ROOT, EZ2_EXE) and skips without it.
"""
import os, shutil, subprocess, sys

FAILED = []


def check(ok, what, detail=""):
    print(("ok:   " if ok else "FAIL: ") + what + ((" - " + detail) if detail and not ok else ""))
    if not ok:
        FAILED.append(what)


def setup(scratch, variant):
    cfg = os.path.join(scratch, "cfg")
    shutil.rmtree(cfg, ignore_errors=True)
    screens = os.path.join(cfg, "ez2port", "themes", "flowtest", "screens")
    os.makedirs(screens)
    with open(os.path.join(cfg, "ez2port", "settings.ini"), "w") as f:
        f.write("[Port]\nThemes = flowtest\nCreditCoins = 0\n")
    with open(os.path.join(screens, "flow.ini"), "w") as f:
        f.write("[skip.no_warning]\nscreen = warning\n"
                "[skip.no_mode]\nscreen = mode\nmode = 5KeyMix\n"
                "[skip.bad]\nscreen = select\n"
                "[select]\ndifficulty = %s\n" % variant)
    return cfg


def run(ez2play, root, exe, cfg, script, scratch, extra_env=None):
    path = os.path.join(scratch, "run.osc")
    with open(path, "w") as f:
        f.write(script)
    env = dict(os.environ, XDG_CONFIG_HOME=cfg, EZ2_ORACLE_SCRIPT=path,
               EZ2_TRACE_SCREENS="1", SDL_VIDEODRIVER="offscreen",
               SDL_AUDIODRIVER="dummy")
    env.pop("EZ2_FAITHFUL", None)
    env.update(extra_env or {})
    try:
        r = subprocess.run([ez2play, "--exe", exe, "--root", root, "--select"],
                           capture_output=True, text=True, errors="replace",
                           env=env, timeout=120)
        out = r.stdout + r.stderr
    except subprocess.TimeoutExpired as e:
        out = (e.stdout or b"").decode("utf-8", "replace") + "\n(timed out)"
    lines = out.splitlines()
    screens = [l.split()[1] for l in lines if l.startswith("screen: ")]
    return lines, screens


def main():
    ez2play, scratch = sys.argv[1], sys.argv[2]
    root, exe = os.environ.get("EZ2_ROOT", ""), os.environ.get("EZ2_EXE", "")
    if not root or not exe:
        print("SKIP: the game (EZ2_ROOT and EZ2_EXE name it)")
        return 77
    os.makedirs(scratch, exist_ok=True)

    # 1. skips, and no difficulty page
    cfg = setup(scratch, "none")
    lines, screens = run(ez2play, root, exe, cfg,
                         "screen title\nat 120\npress start1 6\n"
                         "screen select\nat 300\npress p1k4 6\nat 360\npress p1k1 6\n"
                         "screen play\nat 30\nquit\n", scratch)
    check("flow: no_warning skips warning" in lines and "warning" not in screens,
          "the warning is skipped", " / ".join(screens))
    check("flow: no_mode skips mode" in lines and "mode" not in screens,
          "the mode select is skipped", " / ".join(screens))
    check(any(l.startswith("flow: [bad] ignored - that screen is never skipped") for l in lines),
          "a skip of the song select is refused")
    check("flow: select.difficulty = none" in lines, "the variant is read")
    stage = [l for l in lines if l.startswith("stage 1 of ")]
    check(len(stage) == 1 and "/5keymix1p-" in stage[0] and stage[0].endswith("-hd.ez"),
          "B4 then B1 plays the wheel's HD chart at once", stage[0] if stage else "no stage")
    check(screens[:3] == ["title", "select", "play"], "title > select > play",
          " / ".join(screens))

    # 2. the original's page: B1 opens it, nothing is played
    cfg = setup(scratch, "page")
    lines, screens = run(ez2play, root, exe, cfg,
                         "screen title\nat 120\npress start1 6\n"
                         "screen select\nat 300\npress p1k1 6\nat 600\nquit\n", scratch)
    check("flow: select.difficulty = page" in lines, "the original's variant is read")
    check(not any(l.startswith("stage 1 of ") for l in lines),
          "with the page, one B1 plays nothing")

    # 3. faithful mode reads no theme, so it skips nothing
    lines, screens = run(ez2play, root, exe, cfg, "screen warning\nat 30\nquit\n",
                         scratch, {"EZ2_FAITHFUL": "1"})
    check(screens[:1] == ["warning"], "faithful mode runs the warning", " / ".join(screens))
    check(not any(l.startswith("flow:") for l in lines), "faithful mode reads no flow")

    print("FAILED: " + ", ".join(FAILED) if FAILED else "PASSED")
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())

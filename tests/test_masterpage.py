#!/usr/bin/env python3
"""The test menu's MASTER SOUND page (tools/ez2play/mastertest.c), driven: a
passage of the game is mixed and heard, the meters move, a change is saved, and
the comparison changes the sound and not the settings.

  test_masterpage.py EZ2PLAY SCRATCH      (EZ2_ROOT and EZ2_EXE name the game)

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE."""
import os, re, shutil, struct, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_course import check, FAILED


def shades(path):
    """How many points of the picture are of each colour."""
    b = open(path, "rb").read()
    off, w, h = struct.unpack_from("<I", b, 10)[0], *struct.unpack_from("<ii", b, 18)
    bpp = struct.unpack_from("<H", b, 28)[0] // 8
    row, got = (w * bpp + 3) & ~3, {}
    for y in range(abs(h)):
        for x in range(w):
            c = b[off + y * row + x * bpp:off + y * row + x * bpp + 3][::-1]
            got[c] = got.get(c, 0) + 1
    return got


def main():
    ez2play, scratch = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    game, exe = os.environ.get("EZ2_ROOT", ""), os.environ.get("EZ2_EXE", "")
    if not game or not exe:
        print("SKIP: the game (EZ2_ROOT and EZ2_EXE name it)")
        return 77

    def run(name, script, frames, with_exe=True):
        d = os.path.join(scratch, name)
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(os.path.join(d, "ez2port"))
        ini, shot = os.path.join(d, "ez2port", "settings.ini"), os.path.join(d, "shot.bmp")
        with open(ini, "w") as f:
            f.write("[Port]\nVolume = 100\nCompressor = firm\nLimiter = clean\nUpdateCheck = off\nCardReader = off\n")
        with open(os.path.join(d, "run.osc"), "w") as f:
            f.write(script)
        env = dict(os.environ, XDG_CONFIG_HOME=d, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy",
                   EZ2_TEST_PAGE="master", EZ2_ORACLE_SCRIPT=os.path.join(d, "run.osc"))
        for k in ("EZ2_FAITHFUL", "EZ2_THEME", "EZ2_ORACLE_OUT"):
            env.pop(k, None)
        args = [ez2play, "--root", game, "--test", "--size", "640x480"]
        args += ["--exe", exe] if with_exe else []
        args += ["--frames", str(frames), "--shot", shot] if frames else []
        r = subprocess.run(args, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=100)
        text = open(ini).read()
        return (r.returncode, dict(re.findall(r"^(\w+)\s*= *(\S+)", text, re.M)),
                shades(shot) if frames and os.path.exists(shot) else {})

    OVER, OUT, DOWN = b"\xb0\x40\x30", b"\x30\xa8\xf0", b"\xff\xa0\x30"
    jobs = {
        "heard": lambda: run("heard", "", 900),
        "untouched": lambda: run("untouched", "at 30\npress fx3\n", 900),
        # down to the compressor and on one, the limiter back one, then out by BACK
        "set": lambda: run("set", "at 60\npress start2\nwait 10\npress fx1\nwait 10\npress start2\nwait 10\n"
                                  "press fx1\nwait 10\npress fx3\nwait 10\npress start2\nwait 10\npress start2\n"
                                  "wait 10\npress start2\nwait 10\npress fx4\nwait 10\npress start1\nwait 10\n"
                                  "press start2\nwait 10\npress start2\nwait 10\npress start2\nwait 10\npress test\n", 0),
    }
    with ThreadPoolExecutor(max_workers=3) as pool:
        out = dict(zip(jobs, pool.map(lambda n: jobs[n](), jobs)))
    rc, ini, on = out["heard"]
    check(rc == 0 and on.get(OUT, 0) > 5000, "a passage of the game plays", (rc, on.get(OUT)))
    check(on.get(OVER, 0) > 1000 and on.get(DOWN, 0) > 1000, "too loud coming in, and turned down",
          (on.get(OVER), on.get(DOWN)))
    rc, ini, off = out["untouched"]
    check(rc == 0 and off.get(OUT, 0) > on.get(OUT, 0) and off.get(DOWN, 0) < 4000 and
          ini["Compressor"] == "firm" and ini["Limiter"] == "clean",
          "EFFECT 3: the sound untouched, the settings kept", (off.get(OUT), on.get(OUT), off.get(DOWN), ini))
    rc, ini, _ = out["set"]
    check(rc == 0 and (ini["Compressor"], ini["Warmth"], ini["Air"], ini["Width"], ini["Limiter"]) ==
          ("punch", "low", "off", "off", "off"), "a change is saved, and BACK leaves", (rc, ini))
    print("test_masterpage: %s" % ("%d FAILED" % len(FAILED) if FAILED else "PASSED"))
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())

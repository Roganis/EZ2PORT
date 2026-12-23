#!/usr/bin/env python3
"""The screen oracle's driver: run a script through the ORIGINAL (injected
2EZ.dll, oracle_screen.cpp) and through the PORT (ez2play, ezoracle.c),
then diff the two recordings.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../../LICENSE.

    oracle.py orig    SCRIPT [--run NAME] [--pixels N]
    oracle.py port    SCRIPT [--run NAME] [--pixels N] [ez2play args...]
    oracle.py both    SCRIPT [--run NAME] [--pixels N]     orig, port, compare
    oracle.py compare RUN                                   (a run name or dir)

A run lives under $EZ2_ORACLE_RUNS (default /path/to/ez2oracle)
as RUN/orig, RUN/port and RUN/report. Nothing here goes into the repo:
recordings carry the game's own frames.

The original boots through the launcher exactly as a person would start it
(`launch-ez2ac.sh -skip-config`), on the real desktop, full screen, with
game-settings.json pointed at the script for the duration and restored
after. It steals the desktop for as long as the script runs.
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
PORT = os.path.abspath(os.path.join(HERE, "..", ".."))
GAME = os.environ.get("EZ2_GAME_DIR", "/path/to/Final EX")
RUNS = os.environ.get("EZ2_ORACLE_RUNS", "/path/to/ez2oracle")
EZ2PLAY = os.environ.get("EZ2PLAY", os.path.join(PORT, "build", "ez2play"))
EXE = os.environ.get("EZ2_EXE", os.path.join(os.environ.get("EZ2DECOMP", os.path.join(PORT, "..", "..", "EZ2DECOMP")), "original", "EZ2AC_Unpacked.exe"))
DLL_BUILT = os.path.join(PORT, "third_party", "2EZConfig-V2", "build", "linux-cross", "bin", "2EZ.dll")


def winpath(p):
    """A Linux path as the Proton prefix sees it: / is Z:."""
    p = os.path.abspath(p)
    return "Z:" + p.replace("/", "\\")


def run_dir(name, script):
    if not name:
        name = time.strftime("%Y%m%d-%H%M%S") + "-" + os.path.splitext(os.path.basename(script))[0]
    d = name if os.path.isabs(name) else os.path.join(RUNS, name)
    os.makedirs(d, exist_ok=True)
    return d


# The game process under Proton: its command line is the exe name the
# launcher's game-settings.json spells, upper case. Case matters - the port's
# own command line carries `EZ2AC_Unpacked.exe`, and a headless port run
# beside this must not read as the game.
GAME_PROC = r"EZ2AC_UNPACKED\.exe"


def game_running():
    r = subprocess.run(["pgrep", "-f", GAME_PROC], capture_output=True, text=True)
    return r.returncode == 0


def wait_gone(pattern, timeout, poll=1.0):
    """Wait until the game process is gone; True when it did go."""
    t0 = time.time()
    while time.time() - t0 < timeout:
        if not game_running():
            return True
        time.sleep(poll)
    return False


def wait_present(pattern, timeout, poll=0.5):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if game_running():
            return True
        time.sleep(poll)
    return False


def gpu_busy():
    try:
        with open("/sys/class/drm/card1/device/gpu_busy_percent") as f:
            return int(f.read().strip())
    except OSError:
        return -1


def deploy_dll():
    """Copy the freshly built 2EZ.dll over the game's, keeping one backup."""
    target = os.path.join(GAME, "2EZ.dll")
    if not os.path.exists(DLL_BUILT):
        print("oracle: no built DLL at", DLL_BUILT, "- using the deployed one")
        return
    if os.path.exists(target):
        with open(DLL_BUILT, "rb") as a, open(target, "rb") as b:
            if a.read() == b.read():
                return
        bak = target + ".pre-screen-oracle-bak"
        if not os.path.exists(bak):
            shutil.copy2(target, bak)
            print("oracle: backed up the deployed DLL to", bak)
    shutil.copy2(DLL_BUILT, target)
    print("oracle: deployed", DLL_BUILT)


def preread_song(script):
    """Pull the song's own files through the page cache before the game
    opens them: a 12 s stall fifteen frames into a stage was seen once,
    and a cold disk must not be a candidate for it."""
    song = None
    with open(script) as f:
        for line in f:
            m = re.search(r"^# \S+ / (\S+):", line)
            if m:
                song = m.group(1)
                break
    if not song:
        return
    n = 0
    for sub in ("sound", "video"):
        for root, dirs, files in os.walk(os.path.join(GAME, sub)):
            if os.path.basename(root).lower().startswith(song.lower().rstrip("0123456789") or song.lower()) \
               or song.lower() in root.lower():
                for fn in files:
                    try:
                        with open(os.path.join(root, fn), "rb") as f:
                            while f.read(1 << 20):
                                pass
                        n += 1
                    except OSError:
                        pass
    print("oracle: pre-read %d files of %s" % (n, song))


def restore_settings(settings_path, backup_path):
    """The launcher's settings as they were before a recording, if a driver
    died with its edit in place (a SIGTERM skips Python's finally)."""
    if os.path.exists(backup_path):
        with open(backup_path) as f:
            text = f.read()
        with open(settings_path, "w") as f:
            f.write(text)
        os.remove(backup_path)
        print("oracle: restored game-settings.json from a previous run's backup")


def run_orig(script, out, pixels, max_frames, timeout):
    if game_running():
        print("oracle: the game is already running - waiting for it")
        if not wait_gone("EZ2AC_UNPACKED", timeout):
            sys.exit("oracle: the game is still running")
    deploy_dll()
    os.makedirs(out, exist_ok=True)
    script_copy = os.path.join(out, "session.osc")
    shutil.copy2(script, script_copy)

    settings_path = os.path.join(GAME, "game-settings.json")
    backup_path = settings_path + ".oracle-bak"
    restore_settings(settings_path, backup_path)   # a driver killed mid-run left its edit
    with open(settings_path) as f:
        original_text = f.read()
    with open(backup_path, "w") as f:
        f.write(original_text)
    settings = json.loads(original_text)
    settings["skip_ui"] = True
    settings["trace_screens"] = True
    settings["oracle_screen"] = True
    settings["oracle_screen_out"] = winpath(out)
    settings["oracle_screen_script"] = winpath(script_copy)
    settings["oracle_screen_pixels"] = pixels
    settings["oracle_screen_max_frames"] = max_frames
    # The VSync Frame Pacing patch NOPs the game's own 17/17/16 ms Sleep pacer
    # and under DXVK the present does not wait either, so the game free-runs
    # (225 fps was measured). Frame-based screens then run four times too
    # fast against the wall clock, which the play screen keys on. The game's
    # own pacer is the reference behaviour; keep it for the recording.
    settings.setdefault("patches", {}).setdefault("ez2ac_fn_ex", {}).setdefault(
        "vsync_pacing", {})["enabled"] = False
    # THE LAUNCHER'S OWN ADDITIONS ARE NOT THE ORIGINAL. Instant keysound and
    # late input sampling change when a press is heard and read, and the 2P
    # ranking patch changes a screen: off. Point filtering and texel
    # alignment STAY ON: they restore Direct3D 7's own sampling under DXVK
    # (the game never sets a filter, and D3D7's default is POINT) - with
    # them off the warning screen, pixel-identical before, differed by 15.
    for key in ("instant_keysound", "late_input_sampling"):
        settings[key] = False
    for key in ("point_filtering", "texel_alignment"):
        settings[key] = True
    for patch in ("ranking_2p", "fix_spotlight_obo", "keyboard_fix", "timer_freeze"):
        settings["patches"]["ez2ac_fn_ex"].setdefault(patch, {})["enabled"] = False
    preread_song(script)
    busy = gpu_busy()
    if busy > 50:
        print("oracle: WARNING the GPU is %d%% busy with something else; the "
              "original may drop frames" % busy)
    try:
        with open(settings_path, "w") as f:
            json.dump(settings, f, indent=2)
        log = os.path.join(GAME, "2ez-logs.txt")
        if os.path.exists(log):
            os.remove(log)
        print("oracle: launching the original (this takes the desktop)")
        t0 = time.time()
        # THE DESKTOP IS 240 Hz. Full screen, the game's loop is paced by the
        # present alone (its own sleep pacer is windowed-only), so under vsync
        # it runs at the monitor's rate - 234 fps measured - and the play
        # screen, which keys on time, would see four frames per cabinet
        # frame. DXVK's limiter holds it at the cabinet's 60.
        env = dict(os.environ)
        env["DXVK_FRAME_RATE"] = "60"
        launcher = subprocess.Popen([os.path.join(GAME, "launch-ez2ac.sh"), "-skip-config"],
                                    cwd=GAME, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if not wait_present("EZ2AC_UNPACKED", 60):
            launcher.wait(timeout=5)
            sys.exit("oracle: the game never started")
        print("oracle: game up after %.1fs; waiting for the script to quit it" % (time.time() - t0))
        if not wait_gone("EZ2AC_UNPACKED", timeout):
            print("oracle: TIMEOUT - killing the game")
            subprocess.run(["pkill", "-f", GAME_PROC])
            wait_gone("EZ2AC_UNPACKED", 20)
        print("oracle: original done in %.1fs" % (time.time() - t0))
        try:
            launcher.wait(timeout=10)
        except subprocess.TimeoutExpired:
            launcher.kill()
        if os.path.exists(log):
            shutil.copy2(log, os.path.join(out, "2ez-logs.txt"))
    finally:
        with open(settings_path, "w") as f:
            f.write(original_text)
        if os.path.exists(backup_path):
            os.remove(backup_path)
    summary(out)


def run_port(script, out, pixels, max_frames, timeout, extra):
    os.makedirs(out, exist_ok=True)
    script_copy = os.path.join(out, "session.osc")
    shutil.copy2(script, script_copy)
    env = dict(os.environ)
    env.update({
        "SDL_VIDEODRIVER": "offscreen",
        "SDL_AUDIODRIVER": "dummy",
        "EZ2_ORACLE_OUT": out,
        "EZ2_ORACLE_SCRIPT": script_copy,
        "EZ2_ORACLE_PIXELS": str(pixels),
        "EZ2_ORACLE_MAX_FRAMES": str(max_frames),
        "EZ2_TRACE_SCREENS": "1",
        "EZ2_FAITHFUL": "1",
        # no late-present gate: one draw pass is one frame, as in the original
        "EZ2_VSYNC": "0",
    })
    cmd = [EZ2PLAY, "--root", GAME, "--exe", EXE, "--select", "--hd", "/nonexistent",
           "--wide", "0", "--windowed", "--text", "none"] + extra
    print("oracle: running the port:", " ".join(cmd))
    t0 = time.time()
    with open(os.path.join(out, "ez2play.log"), "wb") as logf:
        try:
            rc = subprocess.run(cmd, env=env, cwd=PORT, stdout=logf, stderr=subprocess.STDOUT,
                                timeout=timeout).returncode
        except subprocess.TimeoutExpired:
            print("oracle: TIMEOUT - the port did not quit")
            rc = -1
    print("oracle: port done in %.1fs (rc %d)" % (time.time() - t0, rc))
    summary(out)


def summary(out):
    frames = os.path.join(out, "frames.txt")
    if not os.path.exists(frames):
        print("oracle: NO RECORDING in", out)
        return
    n = 0
    screens = []
    ended = "not ended"
    first_ms = last_ms = None
    with open(frames) as f:
        for line in f:
            if line.startswith("F "):
                n += 1
                ms = int(line.split()[5])
                if first_ms is None:
                    first_ms = ms
                last_ms = ms
            elif line.startswith("S ") and " enter " in line:
                screens.append(line.split()[4])
            elif line.startswith("# ended"):
                ended = line.strip()
    fps = (1000.0 * (n - 1) / (last_ms - first_ms)) if n > 1 and last_ms > first_ms else 0.0
    print("oracle: %s: %d frames at %.1f fps, screens %s, %s"
          % (out, n, fps, " > ".join(screens), ended))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("what", choices=["orig", "port", "both", "compare"])
    ap.add_argument("target", help="the script (orig/port/both) or the run (compare)")
    ap.add_argument("--run", help="run name or directory")
    ap.add_argument("--pixels", type=int, default=3, help="dump pixels every N frames (0 = never)")
    ap.add_argument("--max-frames", type=int, default=36000)
    ap.add_argument("--timeout", type=int, default=900, help="seconds before a side is killed")
    ap.add_argument("extra", nargs="*", help="extra ez2play arguments (port)")
    a = ap.parse_args()

    if a.what == "compare":
        d = a.target if os.path.isdir(a.target) else os.path.join(RUNS, a.target)
        import compare
        compare.main([d])
        return

    if not os.path.exists(a.target):
        sys.exit("oracle: no script " + a.target)
    d = run_dir(a.run, a.target)
    print("oracle: run", d)
    if a.what in ("orig", "both"):
        run_orig(a.target, os.path.join(d, "orig"), a.pixels, a.max_frames, a.timeout)
    if a.what in ("port", "both"):
        run_port(a.target, os.path.join(d, "port"), a.pixels, a.max_frames, a.timeout, a.extra)
    if a.what == "both":
        import compare
        compare.main([d])


if __name__ == "__main__":
    sys.path.insert(0, HERE)
    main()

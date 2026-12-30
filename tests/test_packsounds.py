#!/usr/bin/env python3
"""tools/packsounds.py on a made-up song, heard back through the game's reader.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    test_packsounds.py TEST_SOUNDPACK SCRATCH
"""
import os
import shutil
import struct
import subprocess
import sys
import zipfile

try:
    import numpy as np
    ENC = subprocess.run(["ffmpeg", "-hide_banner", "-encoders"], capture_output=True, text=True).stdout
    assert "libvorbis" in ENC
except (ImportError, OSError, AssertionError):
    print("skipped: needs numpy and an ffmpeg with libvorbis")
    sys.exit(77)

DUMP, WORK = sys.argv[1], os.path.join(sys.argv[2], "packsounds")
TOOL = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools", "packsounds.py")
bad = 0


def check(ok, what):
    global bad
    print("%s %s" % ("ok:  " if ok else "FAIL:", what))
    bad += not ok


def ssf(path, pcm, rate=44100):
    d = pcm.astype("<i2").tobytes()
    with open(path, "wb") as f:
        f.write(struct.pack("<HIIHHI", 2, rate, rate * 4, 4, 16, len(d)) + d)


def heard(song, name):
    out = os.path.join(WORK, "out.ssf")
    if subprocess.run([DUMP, "--dump", song, name, out]).returncode:
        return None
    with open(out, "rb") as f:
        return np.frombuffer(f.read()[18:], "<i2").reshape(-1, 2)


def tool(*a):
    r = subprocess.run([sys.executable, "-B", TOOL, "--jobs", "2"] + list(a), capture_output=True, text=True)
    print("   |", (r.stdout + r.stderr).strip().replace("\n", "\n   | "))
    return r.returncode


def snapshot(d):
    return {f: open(os.path.join(d, f), "rb").read() for f in sorted(os.listdir(d))}


shutil.rmtree(WORK, ignore_errors=True)
song = os.path.join(WORK, "songs", "demo")
os.makedirs(song)
t = np.arange(44100 * 3) / 44100.0
tune = (9000 * np.sin(2 * np.pi * 220 * t) + 5000 * np.sin(2 * np.pi * 1870 * t))[:, None] * [1.0, 0.7]
rng = np.random.default_rng(1)
sounds = {
    "Tone.ssf": tune[:70001],
    "cut_a.ssf": tune[:40321],          # one recording in two pieces
    "cut_b.ssf": tune[40321:90000],
    "tiny.ssf": tune[:9],
    "short.ssf": tune[:900],
    "noise.ssf": rng.normal(0, 4000, (30000, 2)),
    "hush.ssf": np.zeros((50000, 2)),
}
for n, p in sounds.items():
    ssf(os.path.join(song, n), p)
ssf(os.path.join(song, "low.ssf"), tune[:20000], 22050)
ssf(os.path.join(song, "preview.ssf"), tune)
with open(os.path.join(song, "song.ini"), "wb") as f:
    f.write("[Song]\r\nTitle = 竹\r\nPreview = preview.ssf\r\nMovie = a.mp4\r\n".encode())
with open(os.path.join(song, "a.ez"), "wb") as f:
    f.write(b"chart")
was = snapshot(song)


def hear_all(d, what):
    worst = 99.0
    same = True
    for n, p in sounds.items():
        got, want = heard(d, n), p.astype("<i2")
        if got is None or len(got) != len(want):
            print("   |", n, None if got is None else len(got), len(want))
            same = False
            continue
        e = ((got - want.astype(float)) ** 2).mean()
        if e > 16:
            worst = min(worst, 10 * np.log10((want.astype(float) ** 2).mean() / e))
    check(same, what + ": every sound is as long as it was, to the frame")
    check(worst > 6, what + ": and is the same sound (%.1f dB at worst)" % worst)
    a, b = heard(d, "cut_a.ssf"), heard(d, "cut_b.ssf")
    both, want = np.concatenate([a, b]).astype(float), tune[:90000]
    e = np.abs(both - want)[40321 - 300:40321 + 300].max()
    check(e < 1500, what + ": two pieces of one recording meet without a click (%.0f)" % e)


out = os.path.join(WORK, "packed")
check(tool("--out", out, song) == 0, "--out runs")
check(snapshot(song) == was, "and leaves the song as it was")
new = snapshot(os.path.join(out, "demo"))
check(sorted(new) == ["a.ez", "preview.ogg", "song.ini", "sounds.zip"], "the copy: %s" % sorted(new))
check(new["song.ini"] == was["song.ini"].replace(b"preview.ssf", b"preview.ogg"), "song.ini names the new preview")
hear_all(os.path.join(out, "demo"), "copy")
low = heard(os.path.join(out, "demo"), "low.ssf")
check(low is not None and len(low) == 20000, "one at another rate is kept as it is")
check(heard("/", os.path.join(out, "demo", "preview.ogg")) is not None, "the preview plays")

check(tool("--in-place", os.path.join(WORK, "songs")) == 0, "--in-place takes a folder of songs")
check(sorted(os.listdir(song)) == sorted(new), "and the loose sounds are gone")
hear_all(song, "in place")
# a run stopped while it deleted, or a sound changed since
ssf(os.path.join(song, "Tone.ssf"), tune[100:5100])
check(tool("--in-place", song) == 0, "a second run")
got = heard(song, "tone.ssf")
check(got is not None and len(got) == 5000, "takes the loose sound that is there now")
got = heard(song, "cut_a.ssf")
check(got is not None and len(got) == 40321, "and keeps the others")
before = snapshot(song)
check(tool("--in-place", song) == 0 and snapshot(song) == before, "a third has nothing to do")

# a song whose source had Oggs: the very files go in, but not for a changed sound
src, one = os.path.join(WORK, "source"), os.path.join(WORK, "one")
os.makedirs(src)
os.makedirs(one)
shutil.copy(os.path.join(song, "song.ini"), one)
for n, name in (("Kick 01", "Kick_01"), ("cut", "cut"), ("tail", "tail_500_end")):
    ssf(os.path.join(WORK, "w.ssf"), tune[:44100])
    o = os.path.join(src, n + ".ogg")
    subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-f", "s16le", "-ar", "44100", "-ac", "2", "-i", "-",
                    "-c:a", "libvorbis", "-q:a", "3", o], input=tune[:44100].astype("<i2").tobytes(), check=True)
    pcm = np.frombuffer(subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-i", o, "-f", "s16le", "-ac", "2",
                                        "-ar", "44100", "-"], stdout=subprocess.PIPE, check=True).stdout,
                        "<i2").reshape(-1, 2)
    ssf(os.path.join(one, name + ".ssf"), pcm if n == "Kick 01" else pcm[:20000])
check(tool("--in-place", "--originals", src, one) == 0, "--originals runs")
with zipfile.ZipFile(os.path.join(one, "sounds.zip")) as z:
    check(z.read("Kick_01.ogg") == open(os.path.join(src, "Kick 01.ogg"), "rb").read(),
          "a sound that was an Ogg is that file")
    check(z.read("cut.ogg") != open(os.path.join(src, "cut.ogg"), "rb").read(), "one cut from it is not")
got = heard(one, "kick_01.ssf")
check(got is not None and len(got) == len(pcm) and np.abs(got.astype(int) - pcm).max() <= 2,
      "and is heard as it was")

ssf(os.path.join(song, "x.ssf"), tune[:5000])
os.makedirs(os.path.join(WORK, "clash"))
shutil.copy(os.path.join(song, "song.ini"), os.path.join(WORK, "clash"))
for n in ("K.ssf", "k.ssf"):
    ssf(os.path.join(WORK, "clash", n), tune[:5000])
if len(os.listdir(os.path.join(WORK, "clash"))) == 3:
    c = snapshot(os.path.join(WORK, "clash"))
    check(tool("--in-place", os.path.join(WORK, "clash")) == 1 and
          snapshot(os.path.join(WORK, "clash")) == c, "two names that differ in capitals: left alone")
check(tool("--in-place", WORK) != 0, "a folder with no song in it is refused")
shutil.rmtree(WORK)
print("FAILED" if bad else "packsounds: all checks passed")
sys.exit(bad != 0)

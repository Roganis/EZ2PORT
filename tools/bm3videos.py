#!/usr/bin/env python3
"""bm3videos - every beatmania III background in the bank, as a video with its
music: one .mp4 per song, for publishing.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    python3 tools/bm3videos.py --songs userdata/songs --out /path/BM3-videos \\
                               [--jobs 3] [--only KEY,...] [--limit N]

A BEATMANIA III BACKGROUND IS PLAYED, NOT WATCHED (BM3-BGA.md): most of its
movement is a reaction to notes hit. So each song is AUTOPLAYED - its hardest
single-play chart (StreetMix), or double-play (ClubMix) where it has none -
and what the stage draws behind the field is recorded, scene changes and all,
on the chart's own clock:

  1. `ez2render --ring` mixes the chart to a WAV, every sample played out;
  2. `ez2play --auto --fast --bga-out` runs the stage hidden (EZ2_HIDDEN) and
     pipes the 640x480 background, 60 frames a second, into ffmpeg;
  3. that ffmpeg scales it 3x nearest to 1920x1440 - whole pixels, and
     YouTube's 1440p tier - holds the last frame until the music ends, adds
     the WAV and the title, and writes HEVC.

Resumable: a song whose .mp4 exists is skipped. `index.tsv` beside the videos
lists what each one is (chart, length, scenes) - material for descriptions.
Renders nothing the game would not draw: the field, the judgements and the
interface are left out, the background is the whole picture.
"""
import argparse
import concurrent.futures as cf
import configparser
import os
import re
import shutil
import subprocess
import sys
import time
import wave

HERE = os.path.dirname(os.path.abspath(__file__))
PORT = os.path.dirname(HERE)
TIERS = ("EX", "SHD", "HD", "NM")
SCALE = 3                       # 640x480 -> 1920x1440, whole pixels
FADE = 1.0                      # seconds of fade to black at the very end


def read_ini(path):
    cp = configparser.ConfigParser(strict=False, interpolation=None,
                                   inline_comment_prefixes=None)
    cp.optionxform = str
    with open(path, encoding="utf-8", errors="replace") as f:
        cp.read_string(f.read())
    return cp


def pick_chart(pkg, cp):
    """(mode, tier, chart path): the hardest StreetMix chart, else ClubMix."""
    charts = cp["Charts"] if cp.has_section("Charts") else {}
    for mode in ("StreetMix", "ClubMix"):
        for tier in TIERS:
            v = charts.get("%s.%s" % (mode, tier))
            if v and ";" in v:
                f = os.path.join(pkg, v.split(";", 1)[1].strip())
                if os.path.isfile(f):
                    return mode, tier, f
    return None


def safe(s):
    s = re.sub(r'[<>:"/\\|?*\x00-\x1f]', "_", s).strip().rstrip(".")
    return s or "untitled"


def songs_in(root, only):
    out = []
    for key in sorted(os.listdir(root)):
        pkg = os.path.join(root, key)
        ini = os.path.join(pkg, "song.ini")
        if not os.path.isfile(ini):
            continue
        cp = read_ini(ini)
        song = cp["Song"] if cp.has_section("Song") else {}
        if song.get("Category", "").strip() != "BM3":
            continue
        if only and key not in only:
            continue
        out.append((key, pkg, cp))
    return out


def ffmeta(path, title, artist, genre, comment):
    def esc(s):
        return re.sub(r"([=;#\\\n])", r"\\\1", s)
    with open(path, "w", encoding="utf-8") as f:
        f.write(";FFMETADATA1\n")
        f.write("title=%s\n" % esc(title))
        f.write("artist=%s\n" % esc(artist))
        if genre:
            f.write("genre=%s\n" % esc(genre))
        f.write("comment=%s\n" % esc(comment))


def render(job, args):
    key, pkg, cp = job
    song = cp["Song"]
    title = song.get("Title", key).strip()
    artist = song.get("Artist", "").strip()
    genre = song.get("Genre", "").strip()
    entry = re.match(r"(\d{4})", key)
    name = "%s %s%s" % (entry.group(1) if entry else key, safe(title),
                        (" - " + safe(artist)) if artist else "")
    final = os.path.join(args.out, name + ".mp4")
    if os.path.exists(final):
        return key, "skip", name, None
    picked = pick_chart(pkg, cp)
    if not picked:
        return key, "fail", name, "no chart"
    mode, tier, chart = picked
    work = os.path.join(args.out, ".work", key)
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    wav = os.path.join(work, "audio.wav")
    meta = os.path.join(work, "meta.txt")
    tmp = os.path.join(work, "video.mp4")
    log = open(os.path.join(work, "log.txt"), "w")
    t0 = time.time()

    r = subprocess.run([args.ez2render, "--exe", args.exe, "--ring", chart, wav],
                       stdout=log, stderr=subprocess.STDOUT)
    if r.returncode != 0 or not os.path.isfile(wav):
        return key, "fail", name, "ez2render failed (%s)" % work
    with wave.open(wav) as w:
        dur = w.getnframes() / float(w.getframerate())
    scenes = cp["Bga"].get("Scenes", cp["Bga"].get("Scene", "")) \
        if cp.has_section("Bga") else ""
    ffmeta(meta, "%s - %s" % (title, artist) if artist else title, artist, genre,
           "beatmania III THE FINAL background animation, rendered by EZ2PORT "
           "from the %s %s chart" % (mode, tier))

    # inputs: 0 = the frames (ez2play's pipe), 1 = the music, 2 = the metadata
    vf = ("scale=%d:%d:flags=neighbor,tpad=stop_mode=clone:stop_duration=%d,"
          "fade=t=out:st=%.3f:d=%.3f" % (640 * SCALE, 480 * SCALE, int(dur) + 30,
                                         max(0.0, dur - FADE), FADE))
    enc = ("-i %s -i %s -map 0:v -map 1:a -map_metadata 2 -vf %s -t %.3f "
           "-c:v libx265 -preset %s -crf %d -pix_fmt yuv420p -tag:v hvc1 "
           "-x265-params log-level=error -c:a aac -b:a 320k -movflags +faststart"
           % (wav, meta, vf, dur, args.preset, args.crf))
    env = dict(os.environ, EZ2_HIDDEN="1", EZ2_VSYNC="0", SDL_AUDIO_DRIVER="dummy")
    r = subprocess.run([args.ez2play, "--exe", args.exe, "--root", args.root,
                        "--mode", mode.lower(), "--auto", "--fast", "--wide", "0",
                        "--windowed", "--scenes", "off", "--bga",
                        "--bga-out", tmp, "--bga-fps", "60", "--bga-full",
                        "--bga-encode", enc, chart],
                       stdout=log, stderr=subprocess.STDOUT, env=env, cwd=PORT)
    log.close()
    if r.returncode != 0 or not os.path.isfile(tmp) or os.path.getsize(tmp) < 10000:
        return key, "fail", name, "ez2play/ffmpeg failed (%s)" % work
    os.replace(tmp, final)
    nsc = len(scenes.split()) if scenes else 0
    with open(os.path.join(args.out, "index.tsv"), "a", encoding="utf-8") as f:
        f.write("%s\t%s\t%s\t%s\t%s %s\t%.1f\t%d\n"
                % (name + ".mp4", title, artist, genre, mode, tier, dur, nsc))
    shutil.rmtree(work, ignore_errors=True)
    return key, "done", name, "%.0f s of song in %.0f s" % (dur, time.time() - t0)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--songs", default=os.path.join(PORT, "userdata", "songs"))
    ap.add_argument("--out", required=True)
    ap.add_argument("--root", default=os.environ.get("EZ2_ROOT"))
    ap.add_argument("--exe", default=os.environ.get("EZ2_EXE"))
    ap.add_argument("--build", default=os.path.join(PORT, "build"))
    ap.add_argument("--jobs", type=int, default=3)
    ap.add_argument("--crf", type=int, default=24)
    ap.add_argument("--preset", default="fast")
    ap.add_argument("--only", default="")
    ap.add_argument("--limit", type=int, default=0)
    args = ap.parse_args()
    if not args.root:
        sys.exit("--root (or EZ2_ROOT) is the game's folder")
    if not args.exe:
        args.exe = os.path.join(args.root, "EZ2AC_Unpacked.exe")
    args.ez2play = os.path.join(args.build, "ez2play")
    args.ez2render = os.path.join(args.build, "ez2render")
    os.makedirs(args.out, exist_ok=True)
    idx = os.path.join(args.out, "index.tsv")
    if not os.path.isfile(idx):
        with open(idx, "w", encoding="utf-8") as f:
            f.write("file\ttitle\tartist\tgenre\tchart\tseconds\tscenes\n")

    only = set(k.strip() for k in args.only.split(",") if k.strip())
    jobs = songs_in(args.songs, only)
    if args.limit:
        jobs = jobs[:args.limit]
    print("%d songs -> %s" % (len(jobs), args.out), flush=True)
    done = fail = 0
    with cf.ThreadPoolExecutor(max_workers=args.jobs) as ex:
        for i, fut in enumerate(cf.as_completed([ex.submit(render, j, args) for j in jobs]), 1):
            key, status, name, why = fut.result()
            done += status == "done"
            fail += status == "fail"
            print("[%d/%d] %s %s%s" % (i, len(jobs), status, name,
                                       (" - " + why) if why else ""), flush=True)
    print("rendered %d, failed %d" % (done, fail))
    return 1 if fail else 0


if __name__ == "__main__":
    sys.exit(main())

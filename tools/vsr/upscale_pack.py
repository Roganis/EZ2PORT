#!/usr/bin/env python3
"""Upscale every `.spv` in the game tree into the HD pack's mirror.

    tools/vsr/upscale_pack.py --root "<game root>" --out build/hd
                              [--only system|video|<substring>]
                              [--res 512] [--lanczos-list tools/vsr/lanczos.txt]
                              [--list] [--force]

One `upscale_video.py` run per movie, writing `<out>/<the same relative path
with .mp4>` - which is exactly where `ezPathHdVideo` looks, so a movie is live
in the port the moment its file lands.  Resumable: a movie whose `.mp4`
already exists is skipped unless `--force`.

Order: the ten `system/` backdrops first (they are on screen before any song
is), then the songs shortest first, so the batch banks finished files early.

`--lanczos-list` names the movies (one substring per line, `#` comments) that
must NOT go through the model: SeedVR2 softens hard pixel edges and ghosts
scrolling backgrounds, which is ruinous on pixel art.  Those get a plain
sharp resize instead.
"""
import argparse, hashlib, os, shutil, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))


def digest(path):
    """The file's MD5. THE LIBRARY SHIPS ONE MOVIE UNDER MANY NAMES: of 162
    `.spv`, only 124 are distinct - one generic BGA is shared by 25 songs,
    another by 7, a third by 6, and three of the ten `system/` backdrops are
    the same file as another (Ranking_bg = VRanking_bg, TRCourse_bg =
    TotalResult, Course_BG = Result_bg, all of which were upscaled twice
    before this). Upscaling a movie once and copying the result to its other
    names is 38 files of the batch, and it is exact - the sources are
    BYTE-identical, not merely similar."""
    h = hashlib.md5()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def frames(path):
    """Frame count WITHOUT decoding - `-count_frames` is exact but costs a full
    decode, and 162 of those is half an hour just to print the plan. ASF does
    not carry nb_frames, so this falls back to duration x rate, which is exact
    for these (all constant-rate) and only orders the queue anyway."""
    out = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0",
                          "-show_entries", "stream=nb_frames,r_frame_rate:format=duration",
                          "-of", "default=nw=1:nk=1", path],
                         capture_output=True, text=True).stdout.split()
    n, fps, dur = 0, 0.0, 0.0
    for tok in out:
        try:
            if "/" in tok:
                a, b = tok.split("/")
                fps = float(a) / float(b) if float(b) else 0.0
            elif tok.isdigit():
                n = int(tok)
            else:
                dur = float(tok)
        except (ValueError, ZeroDivisionError):
            pass          # "N/A" for either field; the queue order copes
    return n if n else int(round(dur * fps))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", required=True); ap.add_argument("--out", required=True)
    ap.add_argument("--only", default=None)
    ap.add_argument("--res", type=int, default=512)
    ap.add_argument("--lanczos-list", default=os.path.join(HERE, "lanczos.txt"))
    ap.add_argument("--skip-list", default=os.path.join(HERE, "skip.txt"),
                    help="movies the port never draws")
    ap.add_argument("--list", action="store_true", help="print the plan and stop")
    ap.add_argument("--force", action="store_true")
    ap.add_argument("--hours", type=float, default=0,
                    help="stop after this long, between movies (0 = no limit)")
    ap.add_argument("--copies-only", action="store_true",
                    help="render nothing; only fan already-rendered movies out "
                         "to the other names holding the same file")
    a = ap.parse_args()

    lz = []
    if os.path.exists(a.lanczos_list):
        for line in open(a.lanczos_list):
            line = line.split("#")[0].strip()
            if line:
                lz.append(line.lower())
    skip = []
    if os.path.exists(a.skip_list):
        for line in open(a.skip_list):
            line = line.split("#")[0].strip()
            if line:
                skip.append(line.lower().replace("\\", "/"))

    spv = []
    for dirpath, _, names in os.walk(a.root):
        for f in names:
            if f.lower().endswith(".spv"):
                p = os.path.join(dirpath, f)
                rel = os.path.relpath(p, a.root)
                if a.only and a.only.lower() not in rel.lower():
                    continue
                if any(k in rel.lower().replace("\\", "/") for k in skip):
                    continue
                spv.append((rel, p))
    # system backdrops first, then songs shortest first
    spv.sort(key=lambda rp: (0 if rp[0].lower().startswith("system") else 1,
                             frames(rp[1])))

    todo, total, shared = [], 0, 0
    counted, done_src = set(), {}
    for rel, p in spv:
        outdir = os.path.join(a.out, os.path.dirname(rel))
        name = os.path.splitext(os.path.basename(rel))[0]
        dst = os.path.join(outdir, name + ".mp4")
        if os.path.exists(dst) and not a.force:
            if a.copies_only:
                done_src[digest(p)] = dst      # a rendered movie its twins can copy
            continue
        use_lz = any(k in rel.lower() for k in lz)
        n = frames(p)
        todo.append((rel, p, outdir, name, use_lz, n))
        d = digest(p)
        if not use_lz and d not in counted:
            counted.add(d)
            total += n
        elif not use_lz:
            shared += n

    print("%d movies to do, %d model frames (~%.1f GPU-hours at 0.7 s/frame)"
          "%s" % (len(todo), total, total * 0.7 / 3600,
                  "; %d frames skipped as duplicates of another name" % shared
                  if shared else ""), flush=True)
    if a.list:
        for rel, _, _, _, use_lz, n in todo:
            print("  %-56s %6d %s" % (rel, n, "lanczos" if use_lz else ""))
        return

    seen = dict(done_src)   # md5 -> the .mp4 already rendered for it
    t0 = time.time()
    for i, (rel, p, outdir, name, use_lz, n) in enumerate(todo):
        # A TIME BUDGET STOPS BETWEEN MOVIES, NEVER INSIDE ONE. A movie is
        # the resumable unit - its output file is written once, at the end -
        # so stopping here loses nothing, where a kill mid-render throws away
        # up to an hour and leaves a job running inside ComfyUI.
        if a.hours and time.time() - t0 > a.hours * 3600:
            print("time budget reached (%.1f h): %d of %d done, stopping "
                  "before %s" % ((time.time() - t0) / 3600, i, len(todo), rel),
                  flush=True)
            break
        os.makedirs(outdir, exist_ok=True)
        dst = os.path.join(outdir, name + ".mp4")
        d = digest(p)
        if d in seen and os.path.exists(seen[d]):
            shutil.copyfile(seen[d], dst)
            print("[%d/%d] %s -> copy of %s" % (i + 1, len(todo), rel,
                                                os.path.basename(seen[d])), flush=True)
            continue
        if a.copies_only:
            continue
        print("[%d/%d] %s (%d frames)%s" % (i + 1, len(todo), rel, n,
                                            " lanczos" if use_lz else ""), flush=True)
        cmd = [sys.executable, os.path.join(HERE, "upscale_video.py"), p, outdir,
               "--name", name, "--res", str(a.res), "--skip-existing"]
        if use_lz:
            cmd.append("--lanczos")
        r = subprocess.run(cmd)
        if r.returncode != 0:
            print("FAILED: %s (rc %d) - continuing" % (rel, r.returncode), flush=True)
            continue
        if os.path.exists(dst):
            seen[d] = dst


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Play a flipbook run as video, old pack beside new, to judge it by eye.

    tools/vsr/flippreview.py <run prefix> <out.mp4> [--fps 30] [--pack build/hd]
                             [--old build/hd-flipbook-backup] [--single]

    tools/vsr/flippreview.py system/title/titleloop/title /tmp/title.mp4

A flipbook lives in the pack as a few hundred BC3 `.dds` - the one form you
cannot look at. This decodes a run back into a video at the rate it plays, so
the thing the frames were upscaled FOR - temporal coherence - can actually be
watched. Side by side with the pack's previous copy unless `--single`.
"""
import argparse, glob, os, subprocess, sys, tempfile


def load(pattern):
    return sorted(glob.glob(pattern + "*.dds")) + sorted(glob.glob(pattern + "*.abm"))


def main():
    from PIL import Image
    ap = argparse.ArgumentParser()
    ap.add_argument("run"); ap.add_argument("out")
    ap.add_argument("--fps", type=float, default=30.0)
    ap.add_argument("--pack", default="build/hd")
    ap.add_argument("--old", default="build/hd-flipbook-backup")
    ap.add_argument("--single", action="store_true")
    a = ap.parse_args()

    new = load(os.path.join(a.pack, a.run))
    old = [] if a.single else load(os.path.join(a.old, a.run))
    if not new:
        raise SystemExit("no frames at " + os.path.join(a.pack, a.run))
    if old and len(old) != len(new):
        print("old pack has %d frames, new has %d - showing new alone"
              % (len(old), len(new)))
        old = []

    with tempfile.TemporaryDirectory(prefix="flippv_") as tmp:
        for i, p in enumerate(new):
            n = Image.open(p).convert("RGB")
            if old:
                o = Image.open(old[i]).convert("RGB")
                if o.size != n.size:
                    o = o.resize(n.size, Image.LANCZOS)
                f = Image.new("RGB", (n.width * 2 + 4, n.height), (24, 24, 24))
                f.paste(o, (0, 0)); f.paste(n, (n.width + 4, 0))
            else:
                f = n
            f.save(os.path.join(tmp, "%05d.png" % i))
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-framerate", "%.3f" % a.fps,
                        "-i", os.path.join(tmp, "%05d.png"),
                        "-c:v", "libx264", "-preset", "slow", "-crf", "16",
                        "-pix_fmt", "yuv420p", "-movflags", "+faststart", a.out],
                       check=True)
    print("%s: %d frames%s" % (a.out, len(new), " (old | new)" if old else ""))


if __name__ == "__main__":
    main()

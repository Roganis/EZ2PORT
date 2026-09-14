#!/usr/bin/env python3
"""Upscale one game `.spv` movie through SeedVR2 in the local ComfyUI.

usage: upscale_video.py <in.spv> <outdir> [--res 512] [--batch 33] [...]
       upscale_video.py <in.spv> <outdir> --lanczos          (no ComfyUI)

The output is `<outdir>/<name>.mp4` at the source frame rate and frame count,
which is what the HD pack's `video/` mirror wants (see port/UPSCALING.md).

---- why it is not simply "feed the file to the model" -----------------------

Three things sit between the .spv and the model, and each one is worth real
time or real quality:

* DUPLICATE FRAMES.  The library's 60 fps clips are usually 24 or 30 fps
  content stored with frames repeated - 10diamond is 2400 frames of which 744
  are unique.  The model is the expensive part and it does not care, so the
  unique frames are upscaled ONCE (`mpdecimate` finds them) and each result is
  held over its duplicates' span when the constant-rate output is rebuilt.
  15-25% off the whole batch, and the model sees real motion instead of
  stutter.
* SHOTS.  SeedVR2 is temporal: a batch that straddles a cut carries the old
  shot's detail into the new one.  So the clip is split on scene cuts first
  (and long shots into pieces of at most --maxseg frames, a multiple of the
  batch size so no batch is short).
* PIXEL ART.  The model softens hard pixel edges and ghosts scrolling
  backgrounds (9dream).  Those songs take `--lanczos` instead, which is why
  that path lives here rather than in the caller.

ComfyUI must already be running on http://127.0.0.1:8188 with the SeedVR2
node and models installed; see port/UPSCALING.md for the server line and the
ROCm settings this card needs.
"""
import argparse, json, os, subprocess, sys, time, urllib.request, uuid, glob, shutil

U = "http://127.0.0.1:8188"
COMFY = os.path.expanduser("~/ComfyUI")


def sh(cmd):
    return subprocess.run(cmd, check=True, capture_output=True, text=True).stdout


def ff(args):
    """ffmpeg, returning stderr - which is where -vf showinfo writes."""
    return subprocess.run(["ffmpeg", "-v", "info"] + args,
                          capture_output=True, text=True).stderr


def probe(path):
    out = sh(["ffprobe", "-v", "error", "-select_streams", "v:0", "-count_frames",
              "-show_entries", "stream=r_frame_rate,nb_read_frames", "-of", "csv=p=0", path]).strip()
    fr, n = out.split(",")
    num, den = fr.split("/")
    return float(num) / float(den), int(n)


def showinfo_frames(stderr, fps):
    """The source frame index of every frame showinfo let through."""
    out = []
    for line in stderr.splitlines():
        i = line.find("pts_time:")
        if i >= 0:
            out.append(int(round(float(line[i + 9:].split()[0]) * fps)))
    return out


def scene_cuts(path, fps, thr):
    e = ff(["-i", path, "-vf", "select='gt(scene,%g)',showinfo" % thr,
            "-fps_mode", "vfr", "-f", "null", "-"])
    return sorted(set(showinfo_frames(e, fps)))


# ---- duplicate frames -------------------------------------------------------
#
# `hi`/`lo` below are STRICTER than mpdecimate's defaults (64*12 / 64*5), but
# the thresholds are NOT what keeps this honest - see `has_duplicates`.  They
# are absolute, and "absolute" is meaningless across this library: one clip's
# real motion is smaller than another clip's noise.
DECIMATE = "mpdecimate=hi=%d:lo=%d:frac=0.33" % (64 * 8, 64 * 3)


def has_duplicates(path, verbose=True):
    """Does this clip look like it STORES duplicated frames? A REPORT, not a
    gate - `--dedup` is off by default and this only warns when it is asked
    for on a clip that does not look duplicated. See the note below on why it
    is not automatic.

    SongSelect_BG is the case that proves it: 1,978 frames of a backdrop so
    slow that its LARGEST inter-frame step in the whole clip is 0.65 out of
    255, and only 13 frames repeat the one before exactly.  mpdecimate, at
    thresholds tuned to be strict, dropped 109 - so 96 frames of genuine slow
    drift were replaced by a hold, and smooth motion became micro-judder.
    That is the "not temporally coherent" the owner saw, and it was the dedup,
    not the model.

    A clip that really is 30 fps content in a 60 fps container has a BIMODAL
    step distribution - half the steps near nothing, half real (10diamond:
    62% of steps under 0.1, and even-indexed steps average twice the
    odd-indexed ones).  A slow clip has a unimodal one, small throughout.  So
    the question is what fraction of steps sit far below THIS clip's own
    ninetieth percentile; nothing is deduplicated unless that fraction is
    large enough to be a pattern rather than a few still moments."""
    import numpy as np
    w = 64
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", path, "-vf",
                          "scale=%d:%d,format=gray" % (w, w), "-f", "rawvideo", "-"],
                         capture_output=True).stdout
    a = np.frombuffer(raw, dtype=np.uint8)
    a = a[:len(a) // (w * w) * (w * w)].reshape(-1, w * w).astype(np.float32)
    if len(a) < 3:
        return False
    d = np.abs(np.diff(a, axis=0)).mean(axis=1)
    p90 = float(np.percentile(d, 90))
    thr = max(0.02, 0.05 * p90)
    frac = float((d < thr).mean())
    if verbose:
        print("  motion: p90 step %.2f, %.0f%% of steps below %.2f -> %s"
              % (p90, 100 * frac, thr, "dedup" if frac >= 0.25 else "no dedup"),
              flush=True)
    return frac >= 0.25


def unique_frames(path, fps, uniq_mp4):
    """Write the unique frames to `uniq_mp4` losslessly and return their
    source frame indices, ascending, starting at 0."""
    e = ff(["-y", "-i", path, "-vf", DECIMATE + ",showinfo", "-fps_mode", "vfr",
            "-c:v", "libx264", "-qp", "0", "-pix_fmt", "yuv444p", "-an", uniq_mp4])
    keep = showinfo_frames(e, fps)
    if not keep:
        raise SystemExit("mpdecimate kept nothing from " + path)
    keep[0] = 0          # the first frame is always kept; pts rounding aside
    return keep


def segments(nframes, cuts, maxseg, minseg):
    bounds = [0]
    for c in cuts:
        if 0 < c < nframes and c - bounds[-1] >= minseg and nframes - c >= minseg:
            bounds.append(c)
    bounds.append(nframes)
    segs = []
    for a, b in zip(bounds, bounds[1:]):
        while b - a > maxseg:
            segs.append((a, a + maxseg)); a += maxseg
        if b > a:
            segs.append((a, b))
    return segs


def submit(inp, prefix, a):
    p = {
        "1": {"class_type": "LoadVideo", "inputs": {"file": inp}},
        "2": {"class_type": "GetVideoComponents", "inputs": {"video": ["1", 0]}},
        "3": {"class_type": "SeedVR2LoadDiTModel", "inputs": {
            "model": "seedvr2_ema_3b_fp16.safetensors", "device": "cuda:0", "blocks_to_swap": 0,
            "swap_io_components": False, "offload_device": "cpu", "cache_model": True, "attention_mode": "sdpa"}},
        "4": {"class_type": "SeedVR2LoadVAEModel", "inputs": {
            "model": "ema_vae_fp16.safetensors", "device": "cuda:0",
            # THE ENCODE IS SIZED BY THE *INPUT*, THE DECODE BY THE OUTPUT.
            # The movies are 256x256 in, so their encode is never tiled; a
            # sprite flipbook (flipbook.py) arrives at 512 and the encode is
            # what runs out of memory there, not the decode.
            "encode_tiled": getattr(a, "enc_tile", 0) > 0,
            "encode_tile_size": getattr(a, "enc_tile", 0) or 1024,
            "encode_tile_overlap": (getattr(a, "enc_tile", 0) or 1024) // 4,
            "decode_tiled": a.dec_tile > 0, "decode_tile_size": a.dec_tile or 1024,
            "decode_tile_overlap": (a.dec_tile or 1024) // 4,
            "tile_debug": "false", "offload_device": "cpu", "cache_model": True}},
        "5": {"class_type": "SeedVR2VideoUpscaler", "inputs": {
            "image": ["2", 0], "dit": ["3", 0], "vae": ["4", 0], "seed": 42, "resolution": a.res, "max_resolution": 0,
            "batch_size": a.batch, "uniform_batch_size": True, "color_correction": "lab",
            "temporal_overlap": a.overlap, "prepend_frames": 8, "input_noise_scale": 0.0, "latent_noise_scale": 0.0,
            "offload_device": "cpu", "enable_debug": False}},
        "6": {"class_type": "SaveImage", "inputs": {"images": ["5", 0], "filename_prefix": prefix}},
    }
    req = urllib.request.Request(U + "/prompt", data=json.dumps({"prompt": p, "client_id": str(uuid.uuid4())}).encode(),
                                 headers={"Content-Type": "application/json"})
    r = json.load(urllib.request.urlopen(req))
    if "prompt_id" not in r:
        raise SystemExit("REJECTED " + json.dumps(r)[:2000])
    return r["prompt_id"]


def wait(pid):
    while True:
        time.sleep(5)
        h = json.load(urllib.request.urlopen(U + "/history/" + pid))
        if pid in h:
            st = h[pid]["status"]
            if st.get("status_str") != "success":
                for m in st.get("messages", []):
                    if m[0] == "execution_error":
                        print(json.dumps(m[1])[:1500], flush=True)
                raise SystemExit("job failed")
            return sum(len(v.get("images", [])) for v in h[pid].get("outputs", {}).values())


def encode(frames, fps, out, crf):
    """Stitch a PNG per OUTPUT frame (duplicates already expanded) into mp4."""
    lst = out + ".frames.txt"
    with open(lst, "w") as f:
        for p in frames:
            f.write("file '%s'\n" % p)
    sh(["ffmpeg", "-v", "error", "-y", "-r", "%.6f" % fps, "-f", "concat", "-safe", "0", "-i", lst,
        "-c:v", "libx264", "-preset", "slow", "-crf", str(crf), "-pix_fmt", "yuv420p",
        "-movflags", "+faststart", out])
    os.remove(lst)


def lanczos(a, name, fps):
    """The pixel-art path: a plain sharp resize, no model, no dedup."""
    out = os.path.join(a.outdir, name + ".mp4")
    sh(["ffmpeg", "-v", "error", "-y", "-i", a.spv,
        "-vf", "scale=%d:%d:flags=lanczos" % (a.res, a.res),
        "-c:v", "libx264", "-preset", "slow", "-crf", str(a.crf), "-pix_fmt", "yuv420p",
        "-movflags", "+faststart", out])
    print("done (lanczos):", out, flush=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("spv"); ap.add_argument("outdir")
    ap.add_argument("--name", default=None, help="output basename (default: the input's)")
    ap.add_argument("--batch", type=int, default=33); ap.add_argument("--res", type=int, default=512)
    # A JOB BOUNDARY IS A HARD SEAM, so the aim is FEW, LONG jobs. The
    # blending `--overlap` buys is between BATCHES INSIDE one job; nothing
    # blends across two jobs, and it shows - SongSelect_BG's largest frame
    # steps sit at 607-643, just past its job boundary at 594.
    ap.add_argument("--maxseg", type=int, default=1782)
    # AND A STROBE IS NOT A CUT. At 0.3, Modeselect_BG reports 114 cuts in
    # 1500 frames and became 42 jobs; at 0.5 it reports 5, and at 0.7, one.
    # A cliff that steep between 0.3 and 0.5 is the flashing, not shots.
    ap.add_argument("--scene", type=float, default=0.5)
    # ...and a shot shorter than two seconds is merged into the one before it,
    # as a second guard on the same problem. A job also costs ~10 s of model
    # upload whatever its length: 42 jobs ran at 1.26 s/frame where a
    # 594-frame one runs at 0.55.
    ap.add_argument("--minseg", type=int, default=60)
    # BLEND THE BATCH BOUNDARY. The node stitches batches end to end at 0 and
    # the seam is measurable: SongSelect_BG changed 70% more than its source
    # at one phase of every 33 frames (peak +0.15 excess on a 0.21 baseline).
    # The node's own advice is 1-4. It costs `batch/(batch-overlap)` compute.
    ap.add_argument("--overlap", type=int, default=4)
    # untiled decode at 512 fits in 16 GB and is ~15% faster; 1024 needs 640
    ap.add_argument("--dec-tile", type=int, default=0)
    ap.add_argument("--crf", type=int, default=16)
    ap.add_argument("--lanczos", action="store_true", help="plain resize, for pixel art")
    # DEDUP IS OFF BY DEFAULT, AND THAT IS A CORRECTNESS DECISION.
    # Dropping frames a clip repeats and holding the upscaled one over their
    # span is exact WHEN THEY REALLY ARE REPEATS, and saves 15-25% of a
    # multi-day batch. But deciding which clips those are cannot be done
    # reliably: an absolute threshold ate 96 frames of SongSelect_BG's genuine
    # slow drift (its largest step in 1,978 frames is 0.65/255) and turned
    # smooth motion into micro-judder; a threshold relative to the clip's own
    # motion then said "no" to 10diamond, which really is 30 fps in a 60 fps
    # container; and periodicity does not separate stored duplicates from
    # quiet passages - 10chiara, genuine 30 fps, shows the same 42% near-zero
    # step fraction as clips that are duplicated.
    # The saving is compute; the cost of a wrong answer is a visible artifact
    # in the shipped asset. So it is opt-in, per clip, after looking.
    ap.add_argument("--dedup", action="store_true",
                    help="drop repeated frames and hold on rebuild; check the "
                         "clip first - see the note in the source")
    ap.add_argument("--skip-existing", action="store_true")
    a = ap.parse_args()

    name = a.name or os.path.splitext(os.path.basename(a.spv))[0]
    os.makedirs(a.outdir, exist_ok=True)
    final = os.path.join(a.outdir, name + ".mp4")

    indir = os.path.join(COMFY, "input", "vsr", "job", name)
    outsub = os.path.join("vsr", "job", name)
    outabs = os.path.join(COMFY, "output", outsub)

    # CLEAN UP THE INTERMEDIATES ON EVERY EXIT, NOT ONLY THE GOOD ONE. Every
    # job writes a PNG per frame and this used to leave them: 25 movies filled
    # 41 GB of ComfyUI/output plus 4.6 GB of input segments, on the ROOT
    # filesystem, which had 71 GB left. A batch that runs for days cannot leave
    # its intermediates behind - and the exits that leak are the ones a long
    # batch actually takes. upscale_pack.py CONTINUES past a movie that failed,
    # and every way this can fail after the first segment renders (an OOM
    # reported by wait(), the frame-count mismatch below, a raising encode)
    # exits with the PNGs on disk; a batch resumed after --hours returns at
    # `skip (exists)` below for every movie already rendered, so it never
    # reclaims what the run before it left.
    # Nothing in these two directories is ever an INPUT - uniq.mp4 and the
    # segments are both produced inside this run - so clearing them on the way
    # in is safe too, and that covers the lanczos and skip-existing returns
    # plus any earlier run that was killed outright.
    def cleanup():
        shutil.rmtree(outabs, ignore_errors=True)
        shutil.rmtree(indir, ignore_errors=True)

    cleanup()

    if a.skip_existing and os.path.exists(final):
        print("skip (exists):", final, flush=True); return

    fps, n = probe(a.spv)
    if a.lanczos:
        lanczos(a, name, fps); return

    os.makedirs(indir, exist_ok=True)

    try:
        # the frames the model actually sees, and where each one belongs in the output
        if not a.dedup:
            src = os.path.abspath(a.spv)
            keep = list(range(n))
        else:
            has_duplicates(a.spv)
            src = os.path.join(indir, "uniq.mp4")
            keep = unique_frames(a.spv, fps, src)

        cuts = scene_cuts(a.spv, fps, a.scene)
        # a cut is a SOURCE frame index; the segments are over the kept sequence
        pos = {f: i for i, f in enumerate(keep)}
        kcuts = sorted(set(pos[c] for c in cuts if c in pos))
        segs = segments(len(keep), kcuts, a.maxseg, a.minseg)
        print("%s: %d frames @ %.3f fps -> %d unique (%.0f%%), %d cuts, %d segments"
              % (name, n, fps, len(keep), 100.0 * len(keep) / n, len(cuts), len(segs)), flush=True)

        t0 = time.time(); done = 0
        for k, (s, e) in enumerate(segs):
            seg = os.path.join(indir, "seg%03d.mp4" % k)
            sh(["ffmpeg", "-v", "error", "-y", "-i", src, "-vf",
                "trim=start_frame=%d:end_frame=%d,setpts=PTS-STARTPTS" % (s, e),
                "-c:v", "libx264", "-qp", "0", "-pix_fmt", "yuv444p", "-an", seg])
            pid = submit(os.path.join("vsr", "job", name, "seg%03d.mp4" % k),
                         os.path.join(outsub, "seg%03d/f" % k), a)
            got = wait(pid)
            if got != e - s:
                raise SystemExit("frame count mismatch: wanted %d got %d" % (e - s, got))
            done += got
            el = time.time() - t0
            print("seg %d/%d unique %d-%d -> %d; %.2f s/frame; eta %.0f min"
                  % (k + 1, len(segs), s, e, got, el / done, (len(keep) - done) * el / done / 60), flush=True)

        # rebuild constant rate: hold each unique frame over its duplicates' span
        png = []
        for k in range(len(segs)):
            png += sorted(glob.glob(os.path.join(outabs, "seg%03d" % k, "f_*.png")))
        if len(png) != len(keep):
            raise SystemExit("have %d frames for %d unique" % (len(png), len(keep)))
        frames = []
        for i, f in enumerate(keep):
            nxt = keep[i + 1] if i + 1 < len(keep) else n
            frames += [png[i]] * max(1, nxt - f)
        encode(frames, fps, final, a.crf)
        print("done:", final, "%d frames, %.1f min" % (len(frames), (time.time() - t0) / 60), flush=True)
    finally:
        cleanup()


if __name__ == "__main__":
    main()

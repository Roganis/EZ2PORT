#!/usr/bin/env python3
"""Upscale the game's FLIPBOOKS - sprite runs that are really video - as video.

    tools/vsr/flipbook.py --root "<game root>" --pack build/hd [--list]
                          [--only SUBSTRING] [--scale 2] [--force]

---- what this is for -------------------------------------------------------

Some of the game's animation is not a `.spv` movie and not a tweened sprite:
it is a numbered RUN of full frames that a `.str` layer flips through, one
per frame - `system/title/titleloop/title0000.abm .. title0149.abm` is the
attract loop, 150 frames of 256x256, and there are 30-odd more (the mode
select transitions, the gameover sequence, the course-select backdrop). The
2005 hardware had no video decoder to spare, so a video was shipped as
textures.

The HD pack already upscales those textures - but ONE AT A TIME, with an
image model that cannot see the frame before or after. That is exactly the
case a temporal model is for, and the same SeedVR2 the `.spv` movies go
through (UPSCALING.md section 12) does better on a run than any per-image
model can: it carries detail across frames instead of inventing it afresh in
each, which is what stops a flipbook shimmering.

So each run is assembled into a video, upscaled as one, and **put back as
frames**. Nothing about playback changes: the `.str` still drives it, every
keyframe, blend and position still applies, and the pack simply holds better
texels. The alternative - baking the composite to a movie - would lose the
layer blends, the tweens and the resolution independence, and gain nothing.

---- the pieces -------------------------------------------------------------

* WHICH RUNS.  A run counts as a flipbook when a single `.str` draws every
  one of its frames (`ez2bga --blends` says which textures a clip draws).
  That is what separates `title0000..0149` from `Ranking/Font/r_fon_00..49`,
  which is a glyph atlas the CODE indexes - feeding a glyph set to a temporal
  model would smear one letter into the next. A similarity test was tried
  first and is not reliable: the title loop's consecutive frames differ as
  much as its distant ones (it strobes), and a digit font's do not.
* THE ALPHA IS NOT THE MODEL'S JOB.  SeedVR2 returns RGB. A keyed sprite's
  cutout is carried by a sharp resample of the alpha channel instead, which
  is exact for a hard edge, and the colour is bled before and unfringed
  after exactly as `hdpack.py` does it (its `bleed`/`unfringe` are imported,
  not reimplemented - the reasons they are bounded are in that file).
* THE OUTPUT IS THE PACK'S OWN FORM: 32-bit `.abm` through `ez2asset dds`
  into BC3 `.dds`, at an exact integer multiple of the source size.

ComfyUI must be running; see UPSCALING.md section 12.4. ONE JOB AT A TIME:
this and `upscale_pack.py` must not run together. ComfyUI serialises the
prompts, but the model stays cached in VRAM between them, and a sprite
doubled to 1024 then finds ~1.9 GB free where it needs 2.7 - it fails with
`HIP out of memory` while the other run carries on, so the failure looks
like a bad tile setting rather than contention. And KILLING A DRIVER DOES
NOT CANCEL ITS JOB - ComfyUI keeps running the prompt it was already given,
so a run started right afterwards queues behind a zombie:
`curl -X POST -d {} http://127.0.0.1:8188/interrupt` first.
"""
import argparse, collections, glob, hashlib, os, re, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))          # tools/, for hdpack
sys.path.insert(0, HERE)                           # for upscale_video
import hdpack
import upscale_video as uv

NUM = re.compile(r'^(.*?)(\d{2,5})\.abm$', re.I)
MINRUN = 8


def sh(cmd):
    return subprocess.run(cmd, check=True, capture_output=True, text=True).stdout


def str_texture_map(root, tool_bga, cache):
    """{ (dir, texture-stem) : the .str that draws it }, from ez2bga --blends.

    Cached: it is 3,286 `.str` and a few minutes."""
    if not os.path.exists(cache):
        strs = []
        for dp, _, fn in os.walk(root):
            for f in fn:
                if f.lower().endswith(".str"):
                    strs.append(os.path.join(dp, f))
        with open(cache, "w") as out:
            for s in strs:
                r = subprocess.run([tool_bga, "--blends", root, s],
                                   capture_output=True, text=True)
                rel = os.path.relpath(s, root)
                for line in r.stdout.splitlines():
                    out.write(rel + "|" + line + "\n")
    m, blends = {}, collections.defaultdict(set)
    for line in open(cache):
        parts = line.rstrip("\n").split("|")
        if len(parts) < 3:
            continue
        clip, d, tex = parts[0], parts[1], parts[2]
        k = (d.lower().replace("\\", "/"), os.path.splitext(tex)[0].lower())
        m[k] = clip
        if len(parts) > 3:
            blends[k].add(parts[3])
    return m, blends


def find_runs(root, texmap):
    """Numbered .abm runs that ONE .str draws every frame of."""
    runs = []
    for dp, _, fn in os.walk(root):
        rel = os.path.relpath(dp, root).replace("\\", "/")
        groups = collections.defaultdict(list)
        for f in fn:
            m = NUM.match(f)
            if m:
                groups[m.group(1)].append((int(m.group(2)), f))
        for stem, items in groups.items():
            if len(items) < MINRUN:
                continue
            items.sort()
            clips = set()
            for _, f in items:
                c = texmap.get((rel.lower(), os.path.splitext(f)[0].lower()))
                if c is None:
                    clips.add(None)
                    break
                clips.add(c)
            if len(clips) == 1 and None not in clips:
                runs.append((rel, stem, [f for _, f in items], clips.pop()))
    runs.sort()
    return runs


def upscale_sequence(pngs, scale, work, batch, maxseg, enc_tile=0, overlap=4):
    """PNGs in, upscaled RGB PNGs out (same order), through SeedVR2.

    The run is one temporal sequence, cut only where it is longer than a job
    (`maxseg`); a flipbook has no scene cuts to respect - it IS one shot, or
    the artist's cuts are frames apart and the model copes."""
    from PIL import Image
    w, h = Image.open(pngs[0]).size
    seqdir = os.path.join(work, "seq"); os.makedirs(seqdir, exist_ok=True)
    for i, p in enumerate(pngs):
        shutil.copy(p, os.path.join(seqdir, "%05d.png" % i))
    comfy_in = os.path.join(uv.COMFY, "input", "vsr", "flip")
    os.makedirs(comfy_in, exist_ok=True)
    out = []
    # THE VAE DECODE IS TILED ABOVE 512 OR IT WILL NOT FIT. Untiled is ~15%
    # faster and fine at 512, but a 1024 frame asks the decoder for another
    # 2.7 GiB and the card has 16 GB: the first run of this tool OOM'd on a
    # 512x512 sprite doubled (`HIP out of memory. Tried to allocate 2.66
    # GiB`). Sprites are bigger than the 256x256 movies, so this path meets
    # 1024 routinely where UPSCALING.md section 12 never does.
    res = scale * min(w, h)
    a = argparse.Namespace(res=res, batch=batch, overlap=overlap,
                           dec_tile=0 if res <= 512 else 640,
                           enc_tile=enc_tile)
    for s in range(0, len(pngs), maxseg):
        e = min(s + maxseg, len(pngs))
        clip = os.path.join(comfy_in, "seg.mp4")
        sh(["ffmpeg", "-v", "error", "-y", "-framerate", "30", "-start_number", str(s),
            "-i", os.path.join(seqdir, "%05d.png"), "-frames:v", str(e - s),
            "-c:v", "libx264", "-qp", "0", "-pix_fmt", "yuv444p", clip])
        prefix = os.path.join("vsr", "flip", "seg")
        outabs = os.path.join(uv.COMFY, "output", "vsr", "flip", "seg")
        if os.path.isdir(outabs):
            shutil.rmtree(outabs)
        pid = uv.submit(os.path.join("vsr", "flip", "seg.mp4"),
                        os.path.join(prefix, "f"), a)
        got = uv.wait(pid)
        if got != e - s:
            raise SystemExit("flipbook segment: wanted %d frames, got %d" % (e - s, got))
        got_paths = sorted(glob.glob(os.path.join(outabs, "f_*.png")))
        keep = os.path.join(work, "up"); os.makedirs(keep, exist_ok=True)
        for i, p in enumerate(got_paths):
            d = os.path.join(keep, "%05d.png" % (s + i))
            shutil.move(p, d)
            out.append(d)
    return out


def run_digest(root, rel, files):
    """THE SAME ART SHIPS UNDER SEVERAL NAMES HERE TOO: of 56 flipbook runs
    only 44 are distinct - one 8-frame panel effect appears in eleven
    folders (every 14radiomix and spacemix panel tier, plus CV2Mix's), and
    CV2's title and extra sequences each ship twice. Rendering one and
    copying the frames to the other names is exact; the sources are
    byte-identical."""
    h = hashlib.md5()
    for f in files:
        with open(os.path.join(root, rel, f), "rb") as fh:
            h.update(fh.read())
    return h.hexdigest()


def copy_run(pack, src_rel, dst_rel, files):
    n = 0
    for f in files:
        base = os.path.splitext(f)[0]
        for ext in (".dds", ".abm"):
            a = os.path.join(pack, src_rel, base + ext)
            if os.path.exists(a):
                b = os.path.join(pack, dst_rel, base + ext)
                os.makedirs(os.path.dirname(b), exist_ok=True)
                shutil.copyfile(a, b)
                n += 1
                break
    return n


def do_run(args, tool, rel, stem, files, work):
    from PIL import Image
    src_dir = os.path.join(args.root, rel)
    lo = os.path.join(work, "lo"); os.makedirs(lo)

    # THE BLEND DECIDES THE PREPARATION, and it is the same decision
    # UPSCALING.md section 10 makes for the pack's other textures: art every
    # clip draws ADDITIVE (D3DBLEND 2/2) is stored ON BLACK, its black is the
    # ground and not a colour key, so it is decoded raw and left opaque. The
    # title loop needs both rules at once - `title####` is drawn 2/1 and 2/2
    # and takes the key, `part####` is 2/2 alone and would come out 99.8%
    # transparent if it were keyed.
    pairs = set()
    for f in files:
        pairs |= args.blends.get((rel.lower(), os.path.splitext(f)[0].lower()), set())
    on_black = bool(pairs) and pairs == {"2/2"}

    keyed, cutouts, sizes = [], [], set()
    for i, f in enumerate(files):
        p = os.path.join(lo, "%05d.png" % i)
        r = subprocess.run([tool, "png"] + (["--no-key"] if on_black else ["--key-black"])
                           + [os.path.join(src_dir, f), p],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if r.returncode != 0 or not os.path.exists(p):
            return "undecodable"
        im = Image.open(p).convert("RGBA")
        if on_black:
            im.putalpha(255)
        sizes.add(im.size)
        cutouts.append(hdpack.source_is_cutout(im) and not on_black)
        keyed.append(im)
    # A RUN CAN END IN PLACEHOLDERS, AND THAT IS NOT A MIXED RUN. Ten of the
    # mode-select transitions carry a TAIL of 8x8 stubs - bgform01_ is 19
    # frames of 512x256 then seven 8x8 - which is the artist padding the
    # sequence out to a fixed length, not part of the animation. Bailing on
    # the whole run for that lost 230 frames. The run is split into maximal
    # CONTIGUOUS stretches of one size instead, and each is upscaled as its
    # own sequence; the stubs fall out on the size floor below and keep the
    # pack entry they already have.
    groups, i = [], 0
    while i < len(files):
        j = i + 1
        while j < len(files) and keyed[j].size == keyed[i].size:
            j += 1
        groups.append((i, j))
        i = j
    if len(groups) > 1:
        parts = [do_group(args, tool, rel, files[a:b], keyed[a:b], cutouts[a:b],
                          on_black, lo, work, a) for a, b in groups]
        ok = [p for p in parts if p.startswith("ok")]
        return ("ok (%d of %d frames in %d stretches: %s)"
                % (sum(int(p.split()[1][1:]) for p in ok), len(files), len(groups),
                   "; ".join(parts)) if ok else "; ".join(parts))
    return do_group(args, tool, rel, files, keyed, cutouts, on_black, lo, work, 0)


def do_group(args, tool, rel, files, keyed, cutouts, on_black, lo, work, base):
    """One contiguous stretch of same-sized frames: the actual pipeline."""
    from PIL import Image
    w, h = keyed[0].size
    # 2x, LIKE THE REST OF THE PACK. hdpack.py builds small art at 4x and big
    # at 2x, but hdshrink.py then HALVES the 4x ones on the way to BC3, so
    # what the pack actually stores is 2x everywhere - checked against it:
    # in01_ 512 -> 1024, title 256x512 -> 512x1024, part 256 -> 512. Going
    # straight to 2x is also four times cheaper than 4x-then-halve, and no
    # softer: the halving is a resample the model's own output does not need.
    scale = args.scale
    if min(w, h) * scale < 128:
        return "too small for the model"

    # A RUN OF TYPE GOES ROUND THE MODEL, WHOLE. hdpack.py sends a texture
    # that looks like text to a sharp resample because the model invents
    # strokes in small type (UPSCALING.md section 9), and some flipbooks are
    # captions - a STAGE FAILED sequence is animation AND lettering. The
    # decision is per RUN, not per frame: a run with some frames modelled and
    # some resampled would change texture halfway through the animation.
    # ...but NOT on an ADDITIVE layer. `looks_like_text` asks whether thin ink
    # sits on a flat ground, and on a 2/2 layer everything bright IS thin ink
    # on black: the title's `part####` sparkle field came back "79/150 frames
    # read as text" and went round the model, which is the opposite of what
    # the rule is for. A caption is drawn opaque or alpha-blended; an
    # additive-only run is a light or particle effect.
    text = sum(1 for im in keyed if hdpack.looks_like_text(im))
    plain = not args.no_text_rule and not on_black and text * 2 >= len(keyed)

    if plain:
        up = []
        for i, im in enumerate(keyed):
            p = os.path.join(lo, "up%05d.png" % (base + i))
            hdpack.plain_resize(args, im if on_black else hdpack.bleed(im, 2),
                                scale).save(p)
            up.append(p)
    else:
        # colour: bled, then the model, as one sequence
        rgb = []
        for i, im in enumerate(keyed):
            p = os.path.join(lo, "rgb%05d.png" % (base + i))
            (im if on_black else hdpack.bleed(im, 2)).convert("RGB").save(p)
            rgb.append(p)
        up = upscale_sequence(rgb, scale, os.path.join(work, "g%d" % base),
                              args.batch, args.maxseg, args.enc_tile, args.overlap)

    n_ok = 0
    for i, f in enumerate(files):
        hi = Image.open(up[i])
        if hi.size != (w * scale, h * scale):
            hi = hi.resize((w * scale, h * scale), Image.LANCZOS)
        out = hi.convert("RGBA")
        if on_black:
            out.putalpha(255)
        elif not plain:
            # alpha: a SHARP RESAMPLE, not the model - a cutout is a hard edge
            # and SeedVR2 returns no alpha channel at all, so `convert("RGBA")`
            # on its output would make every keyed sprite fully opaque
            al = hdpack.sharp_resize(keyed[i].split()[3].convert("RGB"), scale).split()[0]
            out.putalpha(al)
        out = (hdpack.unfringe(out, 2 * scale) if cutouts[i]
               else hdpack.bleed(out, 2 * scale))
        dst_abm = os.path.join(args.pack, rel, os.path.splitext(f)[0] + ".abm")
        dst_dds = dst_abm[:-4] + ".dds"
        os.makedirs(os.path.dirname(dst_abm), exist_ok=True)
        hdpack.write_abm32(dst_abm, out.tobytes(), out.size[0], out.size[1])
        r = subprocess.run([tool, "dds", dst_abm, dst_dds],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if r.returncode == 0 and os.path.exists(dst_dds):
            os.remove(dst_abm)          # the pack stores BC3; see hdshrink.py
            n_ok += 1
        else:
            n_ok += 1                   # the raw .abm is a valid pack entry too
    return "ok (%d frames, %dx%d -> %dx%d%s%s)" % (
        n_ok, w, h, w * scale, h * scale, " on-black" if on_black else "",
        ", PLAIN: %d/%d frames read as text" % (text, len(keyed)) if plain
        else (", %d frames read as text" % text if text else ""))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", required=True); ap.add_argument("--pack", required=True)
    ap.add_argument("--only", default=None)
    ap.add_argument("--scale", type=int, default=2)
    ap.add_argument("--keep", default=os.path.join(HERE, "keep.txt"),
                    help="runs to leave to the pack's existing upscale")
    ap.add_argument("--overlap", type=int, default=4,
                    help="frames blended between consecutive batches; 0 leaves "
                         "a measurable seam at every batch stride")
    ap.add_argument("--enc-tile", type=int, default=0,
                    help="tile the VAE ENCODE at this size; needed only if "
                         "conv_max_mem in the node's main.yaml is not low enough")
    ap.add_argument("--no-text-rule", action="store_true")
    ap.add_argument("--plain-filter", default="sharp")
    ap.add_argument("--batch", type=int, default=33)
    ap.add_argument("--maxseg", type=int, default=198)
    ap.add_argument("--asset", default=None)
    ap.add_argument("--bga", default=os.path.join(os.getcwd(), "build", "ez2bga"))
    ap.add_argument("--cache", default="/tmp/ez2_strtex.txt")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--force", action="store_true")
    a = ap.parse_args()
    a.root = os.path.expanduser(a.root)
    tool = hdpack.find_asset_tool(a.asset)

    texmap, blends = str_texture_map(a.root, a.bga, a.cache)
    runs = find_runs(a.root, texmap)
    a.blends = blends
    if a.only:
        runs = [r for r in runs if a.only.lower() in (r[0] + "/" + r[1]).lower()]
    print("%d flipbook runs, %d frames" % (len(runs), sum(len(r[2]) for r in runs)))
    if a.list:
        for rel, stem, files, clip in runs:
            print("  %-52s %4d  <- %s" % (rel + "/" + stem + "*", len(files), clip))
        return

    # RESUME BY A MARKER, NOT BY "DOES THE FILE EXIST". Every frame here
    # already has a pack entry from the per-texture build - that is the point,
    # this run REPLACES it - so presence proves nothing. The runs finished by
    # this tool are listed in the pack instead, and a stopped batch picks up
    # where it left off. ~2 GPU-hours is long enough to be interrupted.
    done_path = os.path.join(a.pack, ".flipbook-done")
    done = set()
    if os.path.exists(done_path) and not a.force:
        done = set(l.strip() for l in open(done_path) if l.strip())

    # AND SOME RUNS THE MODEL MUST NOT TOUCH. The pack's per-texture upscale
    # wins on content dense enough that SeedVR2 shimmers - see keep.txt for
    # the measurement and the attract loop, which is the one that failed.
    # This is checked even under --force: it is a verdict, not a cache.
    keep = set()
    if os.path.exists(a.keep):
        for line in open(a.keep):
            line = line.split("#")[0].strip()
            if line:
                keep.add(line)

    seen = {}          # md5 of the source frames -> the rel that was rendered
    for rel, stem, files, clip in runs:
        key = rel + "/" + stem
        if key in keep:
            print("%-52s skip (keep.txt: the pack's own copy wins)" % key, flush=True)
            continue
        if key in done:
            print("%-52s skip (done)" % key, flush=True)
            continue
        d = run_digest(a.root, rel, files)
        if d in seen:
            n = copy_run(a.pack, seen[d], rel, files)
            print("%-52s copy of %s (%d frames)" % (key, seen[d], n), flush=True)
            with open(done_path, "a") as fh:
                fh.write(key + "\n")
            continue
        with tempfile.TemporaryDirectory(prefix="flip_") as work:
            print("%-52s %4d frames ..." % (key, len(files)), end="", flush=True)
            try:
                r = do_run(a, tool, rel, stem, files, work)
                print(" " + r, flush=True)
                if r.startswith("ok"):
                    seen[d] = rel
                    with open(done_path, "a") as fh:
                        fh.write(key + "\n")
            except SystemExit as e:
                print(" FAILED: %s" % e, flush=True)


if __name__ == "__main__":
    main()

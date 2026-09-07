#!/usr/bin/env python3
"""Dial a flipbook run back from the model toward a sharp resample.

    tools/vsr/temper.py --root "<game root>" --pack build/hd
                        [--run system/title/titleloop/title] [--factor 0.5]
                        [--list tools/vsr/temper.txt]

---- why this exists, and why it needs no GPU -------------------------------

SeedVR2's detail and its temporal instability are the same thing. On dense
content it invents fine texture and re-invents it slightly differently each
frame: the attract loop's 150 frames move 7.4% MORE between frames than the
source does (excess +1.04 against a source step of 14.04), where the pack's
old per-frame upscale moved slightly LESS (-0.12) because it smooths. The
owner watched both and preferred the model on `gameover` and the old pack's
steadiness on `titleloop` - and both readings are right, because the two runs
are different content.

The excess is BROADBAND, not at the batch seams (stride-29 peak +1.71 against
a mean of +1.04), so `--overlap` cannot fix it. What can is meeting the
conservative resample part of the way:

    out = (1 - F) * model + F * sharp_resize(source)

and that is a linear dial on the instability - measured on the attract loop,
excess by F: 0.00 +1.04, 0.20 +0.80, 0.35 +0.62, 0.50 +0.45, 0.70 +0.25,
1.00 -0.03.

THE MODEL'S OUTPUT IS ALREADY IN THE PACK, so this is a CPU blend of two
things on disk. A run can be re-dialled, or undone, in seconds without
running SeedVR2 again - which is why the factor is a list to be revised by
eye rather than a decision to get right the first time.

The pack's ALPHA is kept as it is: it never came from the model (flipbook.py
takes it from a sharp resample of the source), so there is nothing to temper.
"""
import argparse, glob, os, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)
import hdpack
import flipbook as fb


def read_list(path):
    """`<run prefix> <factor>` per line, `#` comments."""
    out = []
    if path and os.path.exists(path):
        for line in open(path):
            line = line.split("#")[0].strip()
            if line:
                parts = line.split()
                out.append((parts[0], float(parts[1]) if len(parts) > 1 else 0.5))
    return out


def temper_run(args, tool, run, F, blends):
    from PIL import Image
    rel, stem = os.path.split(run)
    src_dir = os.path.join(args.root, rel)
    pack = sorted(glob.glob(os.path.join(args.pack, run) + "*.dds")) or \
           sorted(glob.glob(os.path.join(args.pack, run) + "*.abm"))
    if not pack:
        return "no pack frames at " + run
    n_ok = 0
    for p in pack:
        base = os.path.splitext(os.path.basename(p))[0]
        src = os.path.join(src_dir, base + ".abm")
        if not os.path.exists(src):
            continue
        pairs = blends.get((rel.lower(), base.lower()), set())
        on_black = pairs == {"2/2"}
        lo = "/tmp/temper_src.png"
        r = subprocess.run([tool, "png"] + (["--no-key"] if on_black else ["--key-black"])
                           + [src, lo], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if r.returncode != 0:
            continue
        s = Image.open(lo).convert("RGBA")
        if on_black:
            s.putalpha(255)
        else:
            s = hdpack.bleed(s, 2)
        cur = Image.open(p).convert("RGBA")
        scale = cur.width // s.width
        plain = hdpack.sharp_resize(s, scale).convert("RGB")
        if plain.size != cur.size:
            plain = plain.resize(cur.size, Image.LANCZOS)
        out = Image.blend(cur.convert("RGB"), plain, F).convert("RGBA")
        out.putalpha(cur.split()[3])          # the alpha was never the model's
        abm = os.path.join(os.path.dirname(p), base + ".abm")
        hdpack.write_abm32(abm, out.tobytes(), out.width, out.height)
        dds = os.path.join(os.path.dirname(p), base + ".dds")
        r = subprocess.run([tool, "dds", abm, dds],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if r.returncode == 0 and os.path.exists(dds) and abm != p:
            os.remove(abm)
        n_ok += 1
    return "ok (%d frames tempered to %.2f)" % (n_ok, F)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", required=True); ap.add_argument("--pack", required=True)
    ap.add_argument("--run", default=None); ap.add_argument("--factor", type=float, default=0.5)
    ap.add_argument("--list", default=os.path.join(HERE, "temper.txt"))
    ap.add_argument("--asset", default=None)
    ap.add_argument("--bga", default=os.path.join(os.getcwd(), "build", "ez2bga"))
    ap.add_argument("--cache", default="/tmp/ez2_strtex.txt")
    a = ap.parse_args()
    a.root = os.path.expanduser(a.root)
    tool = hdpack.find_asset_tool(a.asset)
    _, blends = fb.str_texture_map(a.root, a.bga, a.cache)

    runs = [(a.run, a.factor)] if a.run else read_list(a.list)
    if not runs:
        raise SystemExit("nothing to do: give --run or fill " + a.list)
    for run, F in runs:
        print("%-52s F=%.2f ..." % (run, F), end="", flush=True)
        print(" " + temper_run(a, tool, run, F, blends), flush=True)


if __name__ == "__main__":
    main()

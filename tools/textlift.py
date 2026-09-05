#!/usr/bin/env python3
"""textlift.py - take the words out of a plate, keep the art, render the words back.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

A plate like system/Common/freeplay.abm is a box with FREE PLAY painted on
it. Upscaled whole, the model reinvents the letters; resampled plainly, they
stay pixels. This lifts the words off:

  1. decode the plate with the game's key (ez2asset png --key-black);
  2. read the words and their boxes with tesseract, on an inverted 4x copy;
  3. mask the ink inside those boxes and fill it through ComfyUI's
     Resynthesize node (a content-aware fill - no diffusion model);
  4. write the cleaned plate as <src>/<rel>.png, which hdpack.py --src takes
     as the source to upscale instead of the game's file;
  5. append a manifest section (`base = pack`) with one line per text line,
     geometry measured off the boxes, and the words as strings keys - so the
     loader renders them over the pack's copy at its scale (TEXT.md 9).

    tools/textlift.py --root "<game root>" --src port/build/hdsrc \
        --manifest port/text/manifest.lift.ini --strings port/text/strings.ini \
        --asset port/build/ez2asset  system/Common/freeplay.abm ...

    ... --list FILE      relative paths, one per line
    ... --review         print what was read and where, write nothing

ComfyUI must be up at --comfy (default http://127.0.0.1:8188) with
comfyui-resynthesizer loaded; tesseract with `eng` (TESSDATA_PREFIX).
"""
import argparse, csv, json, os, subprocess, sys, time, uuid, urllib.request, urllib.parse
import numpy as np
from PIL import Image, ImageOps


def decode(tool, src, out):
    r = subprocess.run([tool, "png", "--key-black", src, out], capture_output=True)
    return r.returncode == 0 and os.path.exists(out)


def ocr(png_rgba, tmpbase):
    """Words with boxes in the plate's own pixels: [(text, x, y, w, h, line)]."""
    im = Image.open(png_rgba).convert("RGBA")
    a = np.asarray(im)
    # bright ink on the keyed black reads best inverted and enlarged
    g = Image.fromarray(a[:, :, :3]).convert("L").resize((im.width * 4, im.height * 4), Image.LANCZOS)
    ImageOps.invert(g).save(tmpbase + ".png")
    subprocess.run(["tesseract", tmpbase + ".png", tmpbase, "-l", "eng", "--psm", "6",
                    "-c", "tessedit_create_tsv=1"], capture_output=True)
    words = []
    if not os.path.exists(tmpbase + ".tsv"):
        return words
    for row in csv.DictReader(open(tmpbase + ".tsv", encoding="utf-8"), delimiter="\t"):
        t = row["text"].strip()
        if not t or float(row["conf"]) < 40:
            continue
        x, y, w, h = [int(row[k]) / 4.0 for k in ("left", "top", "width", "height")]
        words.append((t, x, y, w, h, (int(row["block_num"]), int(row["par_num"]), int(row["line_num"]))))
    return words


def text_mask(a, words, pad=2, grow=2):
    rgb = a[:, :, :3].astype(np.int16)
    ink = (a[:, :, 3] > 0) & (rgb.max(axis=2) > 40)
    m = np.zeros(ink.shape, bool)
    for t, x, y, w, h, ln in words:
        x0, y0 = max(0, int(x) - pad), max(0, int(y) - pad)
        x1, y1 = int(x + w) + pad + 1, int(y + h) + pad + 1
        m[y0:y1, x0:x1] |= ink[y0:y1, x0:x1]
    for _ in range(grow):
        g = m.copy()
        for dy in (-1, 0, 1):
            for dx in (-1, 0, 1):
                g |= np.roll(np.roll(m, dy, 0), dx, 1)
        m = g
    return m


def comfy_upload(host, path):
    name = os.path.basename(path)
    data = open(path, "rb").read()
    b = "----ez2" + uuid.uuid4().hex
    body = (("--%s\r\nContent-Disposition: form-data; name=\"image\"; filename=\"%s\"\r\n"
             "Content-Type: image/png\r\n\r\n" % (b, name)).encode() + data +
            ("\r\n--%s\r\nContent-Disposition: form-data; name=\"overwrite\"\r\n\r\ntrue\r\n--%s--\r\n"
             % (b, b)).encode())
    req = urllib.request.Request(host + "/upload/image", data=body,
                                 headers={"Content-Type": "multipart/form-data; boundary=" + b})
    return json.load(urllib.request.urlopen(req, timeout=60))["name"]


def comfy_resynth(host, img_png, mask_png, out_png):
    i = comfy_upload(host, img_png)
    m = comfy_upload(host, mask_png)
    cid = uuid.uuid4().hex
    prompt = {
        "1": {"class_type": "LoadImage", "inputs": {"image": i, "upload": "image"}},
        "2": {"class_type": "LoadImage", "inputs": {"image": m, "upload": "image"}},
        "3": {"class_type": "Resynthesize", "inputs": {
            "image": ["1", 0], "mask": ["2", 0], "makeTileable": False,
            "context": "Brushfire (inward)", "mapWeight": 0.5,
            "sensitivityToOutliers": 0.117, "patchSize": 30, "maxProbeCount": 400}},
        "4": {"class_type": "SaveImage", "inputs": {"images": ["3", 0],
                                                    "filename_prefix": "ez2lift/" + cid[:8]}},
    }
    req = urllib.request.Request(host + "/prompt",
                                 data=json.dumps({"prompt": prompt, "client_id": cid}).encode(),
                                 headers={"Content-Type": "application/json"})
    pid = json.load(urllib.request.urlopen(req, timeout=60))["prompt_id"]
    for _ in range(1200):
        time.sleep(0.5)
        h = json.load(urllib.request.urlopen(host + "/history/" + pid, timeout=30))
        if pid in h:
            st = h[pid].get("status", {})
            if st.get("status_str") == "error":
                raise RuntimeError("comfy: " + json.dumps(st)[:400])
            o = h[pid]["outputs"]["4"]["images"][0]
            q = "filename=%s&subfolder=%s&type=%s" % (urllib.parse.quote(o["filename"]),
                                                     urllib.parse.quote(o.get("subfolder", "")), o["type"])
            open(out_png, "wb").write(urllib.request.urlopen(host + "/view?" + q, timeout=60).read())
            return True
    raise RuntimeError("comfy: timeout")


def ink_colour(a, m):
    """The words' colour: the brightest common colour under the mask."""
    px = a[m][:, :3]
    if len(px) == 0:
        return "ffffff"
    lum = px.astype(int).sum(axis=1)
    top = px[lum >= np.percentile(lum, 85)]
    r, g, b = np.median(top, axis=0).astype(int)
    return "%02x%02x%02x" % (r, g, b)


def lines_of(words, plate_w):
    """Group the words by OCR line; per line the text, the ink box, and the
    alignment: centred when the box straddles the plate's centre within a
    few pixels, else left."""
    groups = {}
    for t, x, y, w, h, ln in words:
        groups.setdefault(ln, []).append((t, x, y, w, h))
    out = []
    for ln in sorted(groups):
        ws = sorted(groups[ln], key=lambda q: q[1])
        text = " ".join(q[0] for q in ws)
        x0 = min(q[1] for q in ws); x1 = max(q[1] + q[3] for q in ws)
        y0 = min(q[2] for q in ws); y1 = max(q[2] + q[4] for q in ws)
        centre = (x0 + x1) / 2.0
        out.append((text, x0, y0, x1, y1, abs(centre - plate_w / 2.0) <= 3))
    return out


def twin_of(root, rel):
    """The plate's mask twin in the tree - `X_m.abm`, `X_mask.abm` - or None."""
    d, base = os.path.split(rel)
    stem = os.path.splitext(base)[0].lower()
    try:
        names = os.listdir(os.path.join(root, d))
    except OSError:
        return None
    for f in names:
        if f.lower() in (stem + "_m.abm", stem + "_mask.abm"):
            return d + "/" + f
    return None


def word_colour(a, x, y, w, h):
    """The ink colour of one word: its brightest common colour."""
    x0, y0, x1, y1 = max(0, int(x)), max(0, int(y)), int(x + w) + 1, int(y + h) + 1
    sub = a[y0:y1, x0:x1]
    px = sub[(sub[:, :, 3] > 0) & (sub[:, :, :3].max(axis=2) > 40)][:, :3]
    if len(px) == 0:
        return "ffffff"
    lum = px.astype(int).sum(axis=1)
    top = px[lum >= np.percentile(lum, 85)]
    r, g, b = np.median(top, axis=0).astype(int)
    return "%02x%02x%02x" % (r, g, b)


def runs_of(a, words, plate_w):
    """PLAIN plates: per OCR line, consecutive words of one colour form a run
    (PRESS START BUTTON is a yellow word and two white ones on one line).
    Returns [(text, colour, x0, y0, x1, y1, centred)]; a line of one run that
    straddles the plate's centre is centred, everything else is left."""
    groups = {}
    for t, x, y, w, h, ln in words:
        groups.setdefault(ln, []).append((t, x, y, w, h))
    out = []
    for ln in sorted(groups):
        ws = sorted(groups[ln], key=lambda q: q[1])
        runs = []
        for t, x, y, w, h in ws:
            c = word_colour(a, x, y, w, h)
            if runs and near_colour(runs[-1][1], c):
                r = runs[-1]
                runs[-1] = (r[0] + " " + t, r[1], r[2], min(r[3], y), x + w, max(r[5], y + h))
            else:
                runs.append((t, c, x, y, x + w, y + h))
        for t, c, x0, y0, x1, y1 in runs:
            centred = len(runs) == 1 and abs((x0 + x1) / 2.0 - plate_w / 2.0) <= 3
            out.append((t, c, x0, y0, x1, y1, centred))
    return out


def near_colour(a, b):
    ra, ga, ba = int(a[0:2], 16), int(a[2:4], 16), int(a[4:6], 16)
    rb, gb, bb = int(b[0:2], 16), int(b[2:4], 16), int(b[4:6], 16)
    return abs(ra - rb) + abs(ga - gb) + abs(ba - bb) < 90


def key_for(rel, i):
    """The key carries the PATH, not the bare stem: SongSelect/Stage/stage_3
    is EXTRA STAGE and result/Stage/stage_3 is FINAL STAGE, and keyed by the
    stem the second overwrote the first."""
    stem = os.path.splitext(rel.replace("\\", "/"))[0].lower()
    if stem.startswith("system/"):
        stem = stem[len("system/"):]
    stem = "".join(c if c.isalnum() else "_" for c in stem)
    return "lift.%s%s" % (stem, "" if i == 0 else "_%d" % (i + 1))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("rels", nargs="*")
    ap.add_argument("--list", default="")
    ap.add_argument("--root", required=True)
    ap.add_argument("--src", required=True, help="where the cleaned sources go (hdpack --src)")
    ap.add_argument("--manifest", required=True, help="text/manifest.lift.ini, appended")
    ap.add_argument("--strings", required=True, help="text/strings.ini, appended")
    ap.add_argument("--asset", default="build/ez2asset")
    ap.add_argument("--comfy", default="http://127.0.0.1:8188")
    ap.add_argument("--face", default="bold")
    ap.add_argument("--review", action="store_true")
    ap.add_argument("--plain", action="store_true",
                    help="PURE TEXT plates: no fill, no source written - a manifest section "
                         "without `base`, its `_m`/`_mask` twin declared as the mask twin, one "
                         "line per run of one colour. For text on black whose twin is the "
                         "words' own shadow.")
    ap.add_argument("--tmp", default="/tmp/textlift")
    args = ap.parse_args()
    rels = list(args.rels)
    if args.list:
        rels += [l.strip() for l in open(args.list) if l.strip()]
    os.makedirs(args.tmp, exist_ok=True)

    man, strs = [], []
    for rel in rels:
        rel = rel.replace("\\", "/")
        src = os.path.join(args.root, rel)
        base = os.path.join(args.tmp, os.path.basename(rel))
        png = base + ".src.png"
        if not decode(args.asset, src, png):
            print("%-48s cannot decode" % rel); continue
        words = ocr(png, base + ".ocr")
        if not words:
            print("%-48s no words read" % rel); continue
        a = np.asarray(Image.open(png).convert("RGBA"))
        h, w = a.shape[:2]
        m = text_mask(a, words)
        col = ink_colour(a, m)
        lines = lines_of(words, w)
        print("%-48s %dx%d  %s" % (rel, w, h, " | ".join(
            "'%s' box %d,%d-%d,%d %s" % (t, x0, y0, x1, y1, "centre" if c else "left")
            for t, x0, y0, x1, y1, c in lines)))
        if args.review:
            continue
        if args.plain:
            twin = twin_of(args.root, rel)
            man.append("[%s]\nsize = %d,%d\n" % (rel, w, h))
            if twin:
                man.append("mask = %s\n" % twin)
            for i, (t, c, x0, y0, x1, y1, centred) in enumerate(runs_of(a, words, w)):
                cap = int(round(y1 - y0))
                baseline = int(round(y1)) - 1
                if centred:
                    man.append("line = %s | %d,%d,%d | %s | %s | center | %d\n"
                               % (key_for(rel, i), w // 2, baseline, cap, args.face, c, int(x1 - x0) + 4))
                else:
                    man.append("line = %s | %d,%d,%d | %s | %s | left | %d\n"
                               % (key_for(rel, i), int(x0), baseline, cap, args.face, c, int(x1 - x0) + 4))
                strs.append("%s = %s\n" % (key_for(rel, i), t))
            man.append("\n")
            continue
        Image.fromarray(a[:, :, :3]).save(base + ".rgb.png")
        Image.fromarray((m * 255).astype(np.uint8)).convert("RGB").save(base + ".mask.png")
        comfy_resynth(args.comfy, base + ".rgb.png", base + ".mask.png", base + ".clean.png")
        clean = np.asarray(Image.open(base + ".clean.png").convert("RGB"))
        out = a.copy()
        out[:, :, :3] = clean
        # a keyed texel stays keyed; where the words were on keyed ground the
        # fill is still black there and the key says so
        outp = os.path.join(args.src, rel + ".png")
        os.makedirs(os.path.dirname(outp), exist_ok=True)
        Image.fromarray(out).save(outp)
        man.append("[%s]\nsize = %d,%d\nbase = pack\n" % (rel, w, h))
        for i, (t, x0, y0, x1, y1, centred) in enumerate(lines):
            cap = int(round(y1 - y0))
            baseline = int(round(y1)) - 1
            if centred:
                man.append("line = %s | %d,%d,%d | %s | %s | center | %d\n"
                           % (key_for(rel, i), w // 2, baseline, cap, args.face, col, int(x1 - x0) + 4))
            else:
                man.append("line = %s | %d,%d,%d | %s | %s | left | %d\n"
                           % (key_for(rel, i), int(x0), baseline, cap, args.face, col, int(x1 - x0) + 4))
            strs.append("%s = %s\n" % (key_for(rel, i), t))
        man.append("\n")
    if args.review or not man:
        return
    with open(args.manifest, "a", encoding="utf-8") as f:
        if os.path.getsize(args.manifest) == 0 if os.path.exists(args.manifest) else True:
            f.write("; GENERATED by tools/textlift.py - lifted plates (TEXT.md section 9).\n\n")
        f.writelines(man)
    with open(args.strings, "a", encoding="utf-8") as f:
        f.write("\n; lifted plates (tools/textlift.py)\n")
        f.writelines(strs)
    print("wrote %d plate(s): %s, %s" % (len(rels), args.manifest, args.strings))


if __name__ == "__main__":
    main()

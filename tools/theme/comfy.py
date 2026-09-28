#!/usr/bin/env python3
"""comfy.py - the theme generator's ComfyUI client: Z-Image Turbo, text-to-image
and image-to-image, over the local server's HTTP API.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../../LICENSE.

The graph is the stock Z-Image-Turbo template (UNETLoader int8 -> AuraFlow
shift 3 -> KSampler 8 steps, cfg 1, res_multistep/simple, the negative
zeroed) with an optional VAEEncode of an uploaded picture for img2img. The
caller gets PNG bytes back; nothing here knows about the game.

    comfy.py "prompt" out.png [--size 1024x512] [--seed N] [--init in.png --denoise 0.55]
"""
import argparse, io, json, os, sys, time, urllib.request, uuid

URL = os.environ.get("COMFY_URL", "http://127.0.0.1:8188")
UNET = "z_image_turbo_int8_convrot.safetensors"
CLIP = "qwen_3_4b_fp8_mixed.safetensors"
VAE = "ae.safetensors"


def _post(path, obj):
    req = urllib.request.Request(URL + path, data=json.dumps(obj).encode(),
                                 headers={"Content-Type": "application/json"})
    return json.load(urllib.request.urlopen(req))


def upload(png_bytes, name):
    """Multipart upload into ComfyUI's input folder; returns the stored name."""
    boundary = "----ez2theme" + uuid.uuid4().hex
    body = (("--%s\r\nContent-Disposition: form-data; name=\"image\"; filename=\"%s\"\r\n"
             "Content-Type: image/png\r\n\r\n") % (boundary, name)).encode() + png_bytes + \
           ("\r\n--%s\r\nContent-Disposition: form-data; name=\"overwrite\"\r\n\r\ntrue\r\n--%s--\r\n"
            % (boundary, boundary)).encode()
    req = urllib.request.Request(URL + "/upload/image", data=body,
                                 headers={"Content-Type": "multipart/form-data; boundary=" + boundary})
    return json.load(urllib.request.urlopen(req))["name"]


def graph(prompt, w, h, seed, steps=8, init_name=None, denoise=1.0, negative=""):
    g = {
        "1": {"class_type": "UNETLoader", "inputs": {"unet_name": UNET, "weight_dtype": "default"}},
        "2": {"class_type": "CLIPLoader", "inputs": {"clip_name": CLIP, "type": "lumina2", "device": "default"}},
        "3": {"class_type": "VAELoader", "inputs": {"vae_name": VAE}},
        "4": {"class_type": "ModelSamplingAuraFlow", "inputs": {"model": ["1", 0], "shift": 3.0}},
        "5": {"class_type": "CLIPTextEncode", "inputs": {"clip": ["2", 0], "text": prompt}},
        "6": {"class_type": "ConditioningZeroOut", "inputs": {"conditioning": ["5", 0]}},
        "8": {"class_type": "KSampler", "inputs": {
            "model": ["4", 0], "positive": ["5", 0], "negative": ["6", 0], "latent_image": ["7", 0],
            "seed": seed, "steps": steps, "cfg": 1.0, "sampler_name": "res_multistep",
            "scheduler": "simple", "denoise": denoise}},
        "9": {"class_type": "VAEDecode", "inputs": {"samples": ["8", 0], "vae": ["3", 0]}},
        "10": {"class_type": "SaveImage", "inputs": {"images": ["9", 0], "filename_prefix": "ez2theme/out"}},
    }
    if init_name:
        g["11"] = {"class_type": "LoadImage", "inputs": {"image": init_name}}
        g["7"] = {"class_type": "VAEEncode", "inputs": {"pixels": ["11", 0], "vae": ["3", 0]}}
    else:
        g["7"] = {"class_type": "EmptySD3LatentImage", "inputs": {"width": w, "height": h, "batch_size": 1}}
    return g


def free(unload=True):
    """Ask the server to drop its models and caches - between prompts on a
    machine whose RAM cannot hold the offloaded weights (THEMEGEN.md 3b)."""
    try:
        _post("/free", {"unload_models": unload, "free_memory": True})
    except Exception:
        pass


def run(prompt, w, h, seed, init_png=None, denoise=1.0, steps=8, timeout=None):
    """Generate; returns PNG bytes. `init_png` is bytes of an RGB(A) PNG whose
    size sets the output size (img2img)."""
    timeout = timeout or int(os.environ.get("COMFY_TIMEOUT", "1800"))
    init_name = upload(init_png, "ez2theme-%s.png" % uuid.uuid4().hex) if init_png else None
    cid = uuid.uuid4().hex
    pid = _post("/prompt", {"prompt": graph(prompt, w, h, seed, steps, init_name, denoise), "client_id": cid})["prompt_id"]
    t0 = time.time()
    while time.time() - t0 < timeout:
        h = json.load(urllib.request.urlopen(URL + "/history/" + pid))
        if pid in h:
            st = h[pid].get("status", {})
            if st.get("status_str") == "error":
                msgs = [m for m in st.get("messages", []) if m[0] == "execution_error"]
                raise RuntimeError("ComfyUI: " + json.dumps(msgs)[:800])
            for node in h[pid]["outputs"].values():
                for im in node.get("images", []):
                    q = urllib.parse.urlencode({"filename": im["filename"], "subfolder": im.get("subfolder", ""), "type": im["type"]})
                    png = urllib.request.urlopen(URL + "/view?" + q).read()
                    if os.environ.get("COMFY_FREE_BETWEEN"):
                        free()
                    return png
        time.sleep(0.5)
    raise RuntimeError("ComfyUI: timed out waiting for " + pid)


def run_batch(jobs, timeout=None):
    """Several pictures in ONE prompt, so the text encoder and the model are
    loaded once for the whole run instead of once per texture - the only
    thing that works on a box whose VRAM and RAM the desktop shares
    (THEMEGEN.md 3b). `jobs` is a list of dicts with the arguments of
    run(); returns a list of PNG bytes (None where a job failed)."""
    timeout = timeout or int(os.environ.get("COMFY_TIMEOUT", "1800"))
    g = {
        "1": {"class_type": "UNETLoader", "inputs": {"unet_name": UNET, "weight_dtype": "default"}},
        "2": {"class_type": "CLIPLoader", "inputs": {"clip_name": CLIP, "type": "lumina2", "device": "default"}},
        "3": {"class_type": "VAELoader", "inputs": {"vae_name": VAE}},
        "4": {"class_type": "ModelSamplingAuraFlow", "inputs": {"model": ["1", 0], "shift": 3.0}},
    }
    saves = []
    for i, j in enumerate(jobs):
        b = "j%d_" % i
        init_name = upload(j["init_png"], "ez2theme-%s.png" % uuid.uuid4().hex) if j.get("init_png") else None
        g[b + "enc"] = {"class_type": "CLIPTextEncode", "inputs": {"clip": ["2", 0], "text": j["prompt"]}}
        g[b + "neg"] = {"class_type": "ConditioningZeroOut", "inputs": {"conditioning": [b + "enc", 0]}}
        if init_name:
            g[b + "img"] = {"class_type": "LoadImage", "inputs": {"image": init_name}}
            g[b + "lat"] = {"class_type": "VAEEncode", "inputs": {"pixels": [b + "img", 0], "vae": ["3", 0]}}
        else:
            g[b + "lat"] = {"class_type": "EmptySD3LatentImage", "inputs": {"width": j["w"], "height": j["h"], "batch_size": 1}}
        g[b + "ks"] = {"class_type": "KSampler", "inputs": {
            "model": ["4", 0], "positive": [b + "enc", 0], "negative": [b + "neg", 0], "latent_image": [b + "lat", 0],
            "seed": j["seed"], "steps": j.get("steps", 8), "cfg": 1.0, "sampler_name": "res_multistep",
            "scheduler": "simple", "denoise": j.get("denoise", 1.0) if init_name else 1.0}}
        # tiled: the plain decode of a 1024x1024 latent OOMed with 1.1 GB short
        g[b + "dec"] = {"class_type": "VAEDecodeTiled", "inputs": {"samples": [b + "ks", 0], "vae": ["3", 0],
                                                                   "tile_size": 512, "overlap": 64,
                                                                   "temporal_size": 64, "temporal_overlap": 8}}
        g[b + "save"] = {"class_type": "SaveImage", "inputs": {"images": [b + "dec", 0], "filename_prefix": "ez2theme/batch%d" % i}}
        saves.append(b + "save")
    pid = _post("/prompt", {"prompt": g, "client_id": uuid.uuid4().hex})["prompt_id"]
    t0 = time.time()
    while time.time() - t0 < timeout:
        h = json.load(urllib.request.urlopen(URL + "/history/" + pid))
        if pid in h:
            st = h[pid].get("status", {})
            if st.get("status_str") == "error":
                # keep what was saved before the failing node; the caller retries the rest
                msgs = [m for m in st.get("messages", []) if m[0] == "execution_error"]
                print("comfy: batch error, keeping the finished pictures: " +
                      json.dumps(msgs)[:300], file=sys.stderr)
            out = []
            for sid in saves:
                ims = h[pid]["outputs"].get(sid, {}).get("images", [])
                if ims:
                    q = urllib.parse.urlencode({"filename": ims[0]["filename"], "subfolder": ims[0].get("subfolder", ""), "type": ims[0]["type"]})
                    out.append(urllib.request.urlopen(URL + "/view?" + q).read())
                else:
                    out.append(None)
            return out
        time.sleep(1.0)
    raise RuntimeError("ComfyUI: timed out waiting for batch " + pid)


import urllib.parse  # noqa: E402  (used in run)

if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("prompt"); ap.add_argument("out")
    ap.add_argument("--size", default="1024x1024"); ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--init"); ap.add_argument("--denoise", type=float, default=0.55)
    ap.add_argument("--steps", type=int, default=8)
    a = ap.parse_args()
    w, h = map(int, a.size.split("x"))
    init = open(a.init, "rb").read() if a.init else None
    png = run(a.prompt, w, h, a.seed, init, a.denoise if init else 1.0, a.steps)
    open(a.out, "wb").write(png)
    print("wrote", a.out, len(png), "bytes")

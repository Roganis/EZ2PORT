#!/usr/bin/env python3
"""Submit a FlashVSR upscale (AILab_FlashVSR_Advanced) to the local ComfyUI and wait.
usage: run_flashvsr.py <input relative to ComfyUI/input> <output prefix> [scale=2] [model=Full|Tiny|TinyLong] [tiling=0|1] [tile=384] [stability=11]"""
import json, sys, time, urllib.request, uuid, os
inp, prefix = sys.argv[1], sys.argv[2]
scale = int(sys.argv[3]) if len(sys.argv) > 3 else 2
model = {"Full": "Full (Best Quality)", "Tiny": "Tiny (Fast)", "TinyLong": "Tiny Long (Low VRAM)"}[sys.argv[4] if len(sys.argv) > 4 else "Full"]
tiling = (sys.argv[5] == "1") if len(sys.argv) > 5 else False
tile = int(sys.argv[6]) if len(sys.argv) > 6 else 384
stab = int(sys.argv[7]) if len(sys.argv) > 7 else 11
U = "http://127.0.0.1:8188"
p = {
 "1": {"class_type": "LoadVideo", "inputs": {"file": inp}},
 "2": {"class_type": "GetVideoComponents", "inputs": {"video": ["1", 0]}},
 "5": {"class_type": "AILab_FlashVSR_Advanced", "inputs": {
        "frames": ["2", 0], "model_version": model, "scale": scale,
        "enable_tiling": tiling, "tile_size": tile, "tile_overlap": 48,
        "speed_optimization": 2.0, "quality_boost": 2.0, "stability_level": stab,
        "color_fix": True, "vae_tiling": tiling, "unload_model": False,
        "sageattention": "disable", "device": os.environ.get("FLASH_DEVICE", "auto"),
        "precision": "bf16", "seed": 1}},
 "6": {"class_type": "SaveImage", "inputs": {"images": ["5", 0], "filename_prefix": prefix}},
}
cid = str(uuid.uuid4())
req = urllib.request.Request(U + "/prompt", data=json.dumps({"prompt": p, "client_id": cid}).encode(),
                             headers={"Content-Type": "application/json"})
r = json.load(urllib.request.urlopen(req))
if "prompt_id" not in r:
    print("REJECTED", json.dumps(r, indent=1)[:3000]); sys.exit(1)
pid = r["prompt_id"]; print("queued", pid, "scale", scale, model, "tiling", tiling, tile, "stability", stab, flush=True)
t0 = time.time()
while True:
    time.sleep(5)
    h = json.load(urllib.request.urlopen(U + "/history/" + pid))
    if pid in h:
        st = h[pid]["status"]; dt = time.time() - t0
        print("status", st.get("status_str"), "elapsed %.0fs" % dt)
        for m in st.get("messages", []):
            if m[0] == "execution_error":
                print(json.dumps(m[1], indent=1)[:4000])
        n = sum(len(v.get("images", [])) for v in h[pid].get("outputs", {}).values())
        print("frames written", n, "-> %.2f s/frame (incl. model load)" % (dt / n if n else 0))
        break
    if time.time() - t0 > 4 * 3600:
        print("timeout"); break

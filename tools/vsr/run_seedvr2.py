#!/usr/bin/env python3
"""Submit a SeedVR2 video upscale to the local ComfyUI and wait for it.
usage: run_seedvr2.py <input file relative to ComfyUI/input> <output prefix> [batch] [res] [overlap] [prepend] [blocks_to_swap] [model]"""
import json, sys, time, urllib.request, uuid, os
COMPILE=os.environ.get("COMPILE","0")=="1"; CACHE=os.environ.get("CACHE","0")=="1"
ENC=os.environ.get("ENC_TILE","0"); DEC=os.environ.get("DEC_TILE","256")
inp, prefix = sys.argv[1], sys.argv[2]
batch = int(sys.argv[3]) if len(sys.argv) > 3 else 25
res = int(sys.argv[4]) if len(sys.argv) > 4 else 1024
overlap = int(sys.argv[5]) if len(sys.argv) > 5 else 3
prepend = int(sys.argv[6]) if len(sys.argv) > 6 else 8
swap = int(sys.argv[7]) if len(sys.argv) > 7 else 0
model = sys.argv[8] if len(sys.argv) > 8 else "seedvr2_ema_3b_fp16.safetensors"
U = "http://127.0.0.1:8188"
p = {
 "1": {"class_type": "LoadVideo", "inputs": {"file": inp}},
 "2": {"class_type": "GetVideoComponents", "inputs": {"video": ["1", 0]}},
 "3": {"class_type": "SeedVR2LoadDiTModel", "inputs": {"model": model, "device": "cuda:0",
        "blocks_to_swap": swap, "swap_io_components": False, "offload_device": "cpu",
        "cache_model": CACHE, "attention_mode": "sdpa"}},
 "4": {"class_type": "SeedVR2LoadVAEModel", "inputs": {"model": "ema_vae_fp16.safetensors", "device": "cuda:0",
        "encode_tiled": ENC!="0", "encode_tile_size": int(ENC) or 512, "encode_tile_overlap": (int(ENC) or 512)//4,
        "decode_tiled": DEC!="0", "decode_tile_size": int(DEC) or 512, "decode_tile_overlap": (int(DEC) or 512)//4,
        "tile_debug": "false", "offload_device": "cpu" if CACHE else "none", "cache_model": CACHE}},
 "5": {"class_type": "SeedVR2VideoUpscaler", "inputs": {"image": ["2", 0], "dit": ["3", 0], "vae": ["4", 0],
        "seed": 42, "resolution": res, "max_resolution": 0, "batch_size": batch, "uniform_batch_size": True,
        "color_correction": "lab", "temporal_overlap": overlap, "prepend_frames": prepend,
        "input_noise_scale": 0.0, "latent_noise_scale": 0.0, "offload_device": "cpu", "enable_debug": True}},
 "7": {"class_type": "SeedVR2TorchCompileSettings", "inputs": {"backend": "inductor", "mode": "default", "fullgraph": False, "dynamic": False, "dynamo_cache_size_limit": 64, "dynamo_recompile_limit": 128}},
 "6": {"class_type": "SaveImage", "inputs": {"images": ["5", 0], "filename_prefix": prefix}},
}
if COMPILE:
    p["3"]["inputs"]["torch_compile_args"] = ["7", 0]; p["4"]["inputs"]["torch_compile_args"] = ["7", 0]
else:
    del p["7"]
cid = str(uuid.uuid4())
req = urllib.request.Request(U + "/prompt", data=json.dumps({"prompt": p, "client_id": cid}).encode(),
                             headers={"Content-Type": "application/json"})
r = json.load(urllib.request.urlopen(req))
if "prompt_id" not in r:
    print("REJECTED", json.dumps(r, indent=1)[:3000]); sys.exit(1)
pid = r["prompt_id"]; print("queued", pid, "enc_tile", ENC, "dec_tile", DEC, "batch", batch, "res", res, "overlap", overlap, "prepend", prepend, "swap", swap, model, flush=True)
t0 = time.time()
while True:
    time.sleep(10)
    h = json.load(urllib.request.urlopen(U + "/history/" + pid))
    if pid in h:
        st = h[pid]["status"]; dt = time.time() - t0
        print("status", st.get("status_str"), "elapsed %.0fs" % dt)
        for m in st.get("messages", []):
            if m[0] == "execution_error":
                print(json.dumps(m[1], indent=1)[:4000])
        outs = h[pid].get("outputs", {})
        n = sum(len(v.get("images", [])) for v in outs.values())
        print("frames written", n, "-> %.2f s/frame (incl. model load)" % (dt / n if n else 0))
        break
    if time.time() - t0 > 4 * 3600:
        print("timeout"); break

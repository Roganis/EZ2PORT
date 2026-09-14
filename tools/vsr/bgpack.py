#!/usr/bin/env python3
"""Build the HD pack for a song's still BGA, routing each texture by CONTENT.

    tools/vsr/bgpack.py --root "<game root>" --song Feel --pack build/hd

One model over a whole BGA is what made the first attempt unsatisfying: a
song like Feel holds four different kinds of picture and each wants a
different treatment (UPSCALING.md section 14).

    mask (-m, _m, _mask)   sharp resample, NEVER a model
        A mask is ALPHA, drawn at DESTCOLOR. Only a plain resample keeps its
        floor: on Feel's s04-m, Lanczos holds the level at 8.03 where
        x4plus moves it to 2.58 and x4plus-anime crushes it to 0.17, which
        changes the composite everywhere the mask is nominally transparent.
    photo plate            CCSR
        A GAN invents texture a photograph does not have, and invents it
        DIFFERENTLY for each repeat of an architectural element - the owner
        spotted it on the receding window bays. Measured as the repeat
        autocorrelation of the facade, UltraSharp scores 0.312 and SeedVR2
        0.288 against the SOURCE's own 0.348: both make the bays LESS alike
        than the low-resolution original. CCSR is the only one that improves
        on the source (0.396), because it declines to invent.
    illustration           x4plus-anime
    greyscale twin (-g)    whatever its colour twin got

THE MASK SUFFIX MAY USE A DASH. hdpack.py's pair_masks only matches `_m`,
`_mask` and `_m_`; Feel names its masks `s04-m`, and 73 masks across 9 songs
use that form. Unpaired they go through the model as sprites.
"""
import argparse, glob, json, os, re, shutil, subprocess, sys, urllib.request, uuid
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE)); sys.path.insert(0, HERE)
import hdpack
import upscale_video as uv
from PIL import Image

PHOTO_SONGS = set()
MASK = re.compile(r'(.*?)[-_](m|mask)$', re.I)
GREY = re.compile(r'(.*?)-g$', re.I)

def blend_map(root, song, bga):
    """{texture stem: set of D3DBLEND pairs} for one song, via ez2bga --blends."""
    out = {}
    strs = sorted(glob.glob(os.path.join(root,'bg',song,'*.str')))
    if not strs: return out
    r = subprocess.run([bga,'--blends',root]+strs, capture_output=True, text=True)
    for line in r.stdout.splitlines():
        parts=line.split('|')
        if len(parts)>=3:
            out.setdefault(os.path.splitext(parts[1])[0].lower(), set()).add(parts[2] if len(parts)==3 else parts[-1])
    return out

def row_noise(a):
    """Adjacent-row correlation. ART is ~1; a per-row NOISE pattern is ~0.

    `tvnoise2` in minus2 is a CRT/TV-noise overlay - one random intensity per
    row - and its whole content IS that independence. Upscaled by the model it
    came back as blurred runs with invented contrast spikes (source rows
    23 53 153 72 15 ... became 7 7 9 15 169 222 88 ...), which reads in game as
    irregular streaks where the original has an even scanline field.
    Measured on minus2: tvnoise2 -0.15 and `line` -0.35, against +0.38..+0.94
    for every piece of real art in the folder. A wide, honest separation - one
    of the few this project has found - because the property is binary."""
    g = a.mean(axis=2)
    if g.shape[0] < 4: return 1.0
    x, y = g[:-1].ravel(), g[1:].ravel()
    if x.std() < 1e-6 or y.std() < 1e-6: return 1.0
    return float(np.corrcoef(x, y)[0, 1])

def load_list(path):
    out=set()
    if path and os.path.exists(path):
        for line in open(path):
            line=line.split('#')[0].strip()
            if line: out.add(line.lower())
    return out

def classify(stem, photo_pat, all_photo=False):
    base = stem
    g = GREY.match(stem)
    if g: base = g.group(1)               # a -g twin takes its twin's route
    if MASK.match(base): return 'mask', base
    if photo_pat and re.search(photo_pat, base, re.I): return 'photo', base
    # A SONG ON THE PHOTO LIST IS PHOTOGRAPHIC THROUGHOUT (tools/vsr/photo-songs.txt)
    if all_photo: return 'photo', base
    return 'illustration', base

def esrgan(indir, outdir, model, scale):
    os.makedirs(outdir, exist_ok=True)
    subprocess.run(['realesrgan-ncnn-vulkan','-i',indir,'-o',outdir,
                    '-s',str(scale),'-n',model], capture_output=True)

def ccsr(indir, outdir):
    os.makedirs(outdir, exist_ok=True)
    cin = os.path.join(uv.COMFY,'input','bgp'); os.makedirs(cin, exist_ok=True)
    for p in sorted(glob.glob(indir+'/*.png')):
        n = os.path.basename(p)
        # CCSR IS BROKEN ON NON-SQUARE INPUT: it ignores scale_by, rescales so
        # the SHORT side is 256, and returns an all-black image. Measured
        # directly - 256x256 in gives 512x512 at mean 156.8, while 256x144 in
        # gives 455x256 at mean 0.0. Feel's plates are all square, which is why
        # the model passed the trial that selected it and why this went unseen
        # until 2,124 textures across 74 songs had been written black.
        # So pad to a square, restore, and cut the region back out.
        im = Image.open(p).convert('RGB')
        w, h = im.size
        # ...AND THE SIZE IS ERRATIC, NOT A THRESHOLD. Measured on one image:
        # 96x96 ok, 128x128 BLACK, 192x192 nearly black (mean 9.5), 256x256 and
        # 320x320 ok. That is the tiled sampler (tile 512 / stride 256) failing
        # below its own tile size, so the cure is to hand it a canvas at least
        # as big as a known-good one. 256 is the smallest proven size.
        side = max(w, h, 256)
        if (w, h) != (side, side):
            sq = Image.new('RGB', (side, side))
            sq.paste(im.resize((side, side), Image.LANCZOS))   # fill, then overlay
            sq.paste(im, ((side-w)//2, (side-h)//2))
            sq.save(os.path.join(cin, n))
        else:
            shutil.copy(p, os.path.join(cin, n))
        cout = os.path.join(uv.COMFY,'output','bgp'); shutil.rmtree(cout, ignore_errors=True)
        prompt = {
          "1":{"class_type":"LoadImage","inputs":{"image":"bgp/"+n}},
          "2":{"class_type":"DownloadAndLoadCCSRModel","inputs":{"model":"real-world_ccsr-fp16.safetensors"}},
          "3":{"class_type":"CCSR_Upscale","inputs":{
                "ccsr_model":["2",0],"image":["1",0],"resize_method":"lanczos","scale_by":2.0,
                "steps":45,"t_max":0.6667,"t_min":0.3333,"sampling_method":"ccsr_tiled_mixdiff",
                "tile_size":512,"tile_stride":256,"vae_tile_size_encode":1024,
                "vae_tile_size_decode":1024,"color_fix_type":"adain",
                # FREE THE MODEL BETWEEN IMAGES. ComfyUI caches in system RAM,
                # and keeping CCSR resident alongside whatever else a session
                # has loaded is what OOM-killed this machine (31 GB, with
                # SeedVR2 6.8 + CCSR 3.3 + SUPIR 2.5 + SDXL 6.5 all cached).
                # A BGA is a few dozen 256px plates; reloading costs seconds.
                "keep_model_loaded":False,"seed":123}},
          "4":{"class_type":"SaveImage","inputs":{"images":["3",0],"filename_prefix":"bgp/f"}},
        }
        req = urllib.request.Request(uv.U+"/prompt",
              data=json.dumps({"prompt":prompt,"client_id":str(uuid.uuid4())}).encode(),
              headers={"Content-Type":"application/json"})
        r = json.load(urllib.request.urlopen(req))
        if "prompt_id" not in r: raise SystemExit("REJECTED "+json.dumps(r)[:600])
        uv.wait(r["prompt_id"])
        got = sorted(glob.glob(cout+'/f_*.png'))
        if not got: continue
        out = Image.open(got[-1]).convert('RGB')
        if (w, h) != (side, side):
            k = out.width / float(side)                 # what CCSR actually did
            x0, y0 = int(round((side-w)//2 * k)), int(round((side-h)//2 * k))
            out = out.crop((x0, y0, x0+int(round(w*k)), y0+int(round(h*k))))
        # AND VERIFY WHAT CAME BACK. CCSR fails by returning BLACK rather than
        # by erroring, which is how 2,124 textures across 74 songs reached the
        # pack unnoticed. A model that can fail silently must be checked, not
        # trusted: if the result is black where the source was not, that
        # texture falls back to the plain resample.
        a = np.asarray(out.convert('RGB'))
        src = np.asarray(im.convert('RGB'))
        if a.max() == 0 and src.max() > 8:
            print("   CCSR returned black for %s (%dx%d) - falling back to resample"
                  % (n, w, h), flush=True)
            hdpack.sharp_resize(Image.open(p).convert('RGBA'), 2).convert('RGB').save(
                os.path.join(outdir, n))
            continue
        out.save(os.path.join(outdir, n))

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--root', required=True)
    ap.add_argument('--song', default=None, help="one song; omit with --all")
    ap.add_argument('--all', action='store_true', help="every song under bg/, resumable")
    ap.add_argument('--force', action='store_true')
    ap.add_argument('--pack', required=True); ap.add_argument('--scale', type=int, default=2)
    ap.add_argument('--photo-pattern', default=r'(-|_)(bg|back|photo)$',
                    help="names matching this are PHOTO plates; Feel marks them -bg")
    ap.add_argument('--photo-songs', default=os.path.join(HERE,'photo-songs.txt'),
                    help="songs whose BGA is photographic throughout")
    ap.add_argument('--asset', default=None)
    ap.add_argument('--bga', default=os.path.join(os.getcwd(),'build','ez2bga'))
    a = ap.parse_args()
    a.root = os.path.expanduser(a.root)
    global PHOTO_SONGS
    PHOTO_SONGS = load_list(a.photo_songs)
    print("%d songs listed as photographic" % len(PHOTO_SONGS), flush=True)
    tool = hdpack.find_asset_tool(a.asset)
    if a.all:
        bg = os.path.join(a.root, 'bg')
        songs = sorted(d for d in os.listdir(bg) if os.path.isdir(os.path.join(bg, d)))
        done_path = os.path.join(a.pack, '.bgpack-done')
        done = set(l.strip() for l in open(done_path)) if os.path.exists(done_path) and not a.force else set()
        print("%d songs, %d already done" % (len(songs), len(done)), flush=True)
        for i, sg in enumerate(songs):
            if sg in done:
                continue
            print("[%d/%d] %s" % (i+1, len(songs), sg), flush=True)
            a.song = sg
            try:
                one_song(a, tool)
                with open(done_path, 'a') as fh: fh.write(sg + "\n")
            except SystemExit as e:
                print("   FAILED: %s - continuing" % e, flush=True)
            except Exception as e:
                print("   FAILED: %r - continuing" % (e,), flush=True)
        return
    one_song(a, tool)

def one_song(a, tool):
    src_dir = os.path.join(a.root,'bg',a.song)
    # WORK ON REAL DISK, AND CLEAN UP AFTER EVERY SONG.
    # This used to be /tmp/bgpack_<song>, which is a tmpfs here - so the
    # intermediates were eating RAM, not disk - and it only removed the
    # CURRENT song's directory on the way in, so every song before it stayed.
    # 16 GB of tmpfs filled, PNG writes started failing ("image file is
    # truncated (0 bytes not processed)"), and the box was heading for the
    # same OOM that killed the session earlier. Same defect the code review
    # found in upscale_video.py: cleanup on the way IN, and only for one case.
    work = os.path.join(os.path.dirname(os.path.abspath(a.pack)), 'bgpack-work', a.song)
    shutil.rmtree(work, ignore_errors=True)
    blends = blend_map(a.root, a.song, a.bga)
    groups = {}
    nfail = 0
    nsrc = len(glob.glob(src_dir+'/*.abm'))
    for p in sorted(glob.glob(src_dir+'/*.abm')):
        stem = os.path.splitext(os.path.basename(p))[0]
        kind,_ = classify(stem, a.photo_pattern, a.song.lower() in PHOTO_SONGS)
        orig_kind = kind
        d = os.path.join(work,'in',kind); os.makedirs(d, exist_ok=True)
        out = os.path.join(d, stem+'.png')
        if subprocess.run([tool,'png','--key-black',p,out],capture_output=True).returncode:
            nfail += 1
            continue
        # THE BLEND DECIDES THE PREPARATION (UPSCALING.md section 10), and this
        # tool was missing the rule flipbook.py already had: art every clip
        # draws ADDITIVE (2/2) is stored ON BLACK - its black is the ground,
        # not a colour key - so it is decoded raw and left opaque.
        pairs = blends.get(stem.lower(), set())
        on_black = bool(pairs) and pairs == {'2/2'}
        if on_black:
            subprocess.run([tool,'png','--no-key',p,out],capture_output=True)
        im = Image.open(out).convert('RGBA')
        if on_black:
            im.putalpha(255)
        # TYPE GOES ROUND THE MODEL (UPSCALING.md section 9). hdpack.py and
        # flipbook.py have both had this rule for weeks; this tool never did,
        # so every lyric and credit plate baked into a song's BGA went through
        # the anime model and came back with its stroke ends rounded and its
        # edges soft - `theboy/text02` is the owner's example. The native text
        # manifest does NOT cover these: BGA lettering is artwork, often
        # stylised or animated, and rendering it from a font would restyle the
        # song. So it takes the sharp resample, which is exactly faithful.
        if hdpack.looks_like_text(im):
            kind = 'plain'
        # A PER-ROW NOISE FIELD IS NOT ART - see row_noise().
        if row_noise(np.asarray(im.convert('RGB')).astype(np.float32)) < 0.15:
            kind = 'noise'
        # SIZE DECIDES TOO, NOT ONLY CONTENT.
        #  - Below 64px a model has nothing to recover and CCSR cannot even
        #    run: its VAE dies on a 2x2 plate ("input (H: 2, W: 2) output
        #    (H: 0, W: 0)"). These take the plain resample.
        #  - A PHOTOGRAPHIC PLATE IS A BIG ONE. `5darkness` is on the photo
        #    list because its backdrop is a rock face, but the folder holds
        #    288 textures and the rest are small sprites over it. Only plates
        #    of 128px or more take the photo route.
        w, h = im.size
        if kind != 'noise' and min(w, h) < 64:
            kind = 'plain'
        elif kind == 'photo' and min(w, h) < 128:
            kind = 'illustration'
        if kind != orig_kind:
            os.makedirs(os.path.join(work,'in',kind), exist_ok=True)
            newout = os.path.join(work,'in',kind, stem+'.png')
            os.replace(out, newout); out = newout
        # bleed before any filter, as hdpack does (UPSCALING.md 6.3)
        (im if on_black else hdpack.bleed(im,2)).save(out)
        groups.setdefault(kind,[]).append(stem)
    for k,v in sorted(groups.items()): print("  %-13s %d textures" % (k,len(v)), flush=True)
    outs = {}

    for k in ('mask','plain','noise'):
        if k not in groups: continue
        d=os.path.join(work,'out',k); os.makedirs(d, exist_ok=True)
        for sname in groups[k]:
            im=Image.open(os.path.join(work,'in',k,sname+'.png')).convert('RGBA')
            if k == 'noise':
                # NEAREST, so one scanline row becomes exactly two at 2x -
                # which is what the rest of the image does as well.
                im.resize((im.width*a.scale, im.height*a.scale), Image.NEAREST
                          ).save(os.path.join(d,sname+'.png'))
            else:
                hdpack.sharp_resize(im,a.scale).save(os.path.join(d,sname+'.png'))
        outs[k]=d; print("  %s -> sharp resample (%d)" % (k,len(groups[k])), flush=True)
    if 'illustration' in groups:
        d=os.path.join(work,'out','illustration')
        esrgan(os.path.join(work,'in','illustration'), d,'realesrgan-x4plus-anime',4)
        outs['illustration']=d; print("  illustration -> x4plus-anime", flush=True)
    if 'photo' in groups:
        d=os.path.join(work,'out','photo')
        ccsr(os.path.join(work,'in','photo'), d)
        outs['photo']=d; print("  photo -> CCSR", flush=True)

    n=0
    for kind,d in outs.items():
        for s in groups[kind]:
            p=os.path.join(d,s+'.png')
            if not os.path.exists(p): print("   MISSING",s); continue
            src=Image.open(os.path.join(work,'in',kind,s+'.png')).convert('RGBA')
            up=Image.open(p).convert('RGBA')
            tw,th=src.width*a.scale, src.height*a.scale
            if up.size!=(tw,th): up=up.resize((tw,th), Image.LANCZOS)
            al=hdpack.sharp_resize(src.split()[3].convert('RGB'),a.scale).split()[0]
            up.putalpha(al)
            # EVERY MODEL ROUTE IS CHECKED HERE, NOT JUST CCSR's. The black
            # guard first went inside ccsr() because that is where the failure
            # was seen; the anime model then crushed 49 very dark textures to
            # pure black on its own (a dim star field peaking at 53, a loop at
            # 90 with 48 brighter pixels) and nothing caught them. A check that
            # only covers the route you already debugged is not a check.
            # AND THE TEST IS RELATIVE, NOT "== 0". A model does not have to
            # return zeros to destroy a dark texture: 9north's loop01_0000
            # peaks at 90 and came back peaking at 1, which then quantised to
            # pure black in BC3. The absolute test never fired, so 43 textures
            # were lost after the guard was supposedly in place. Compare what
            # came back against what went in.
            umax = int(np.asarray(up.convert('RGB')).max())
            smax = int(np.asarray(src.convert('RGB')).max())
            if smax > 8 and umax < 0.25 * smax:
                print("   %s/%s: peak %d -> %d, resampling instead"
                      % (a.song, s, smax, umax), flush=True)
                up = hdpack.sharp_resize(src, a.scale)
            up = hdpack.unfringe(up,2*a.scale) if hdpack.source_is_cutout(src) else hdpack.bleed(up,2*a.scale)
            dst=os.path.join(a.pack,'bg',a.song,s+'.abm'); os.makedirs(os.path.dirname(dst),exist_ok=True)
            hdpack.write_abm32(dst,up.tobytes(),up.width,up.height)
            dds=dst[:-4]+'.dds'
            if subprocess.run([tool,'dds',dst,dds],capture_output=True).returncode==0 and os.path.exists(dds):
                os.remove(dst)
            n+=1
    print("  wrote %d pack textures to %s%s" % (n, os.path.join(a.pack,'bg',a.song),
          " (%d undecodable)" % nfail if nfail else ""), flush=True)
    shutil.rmtree(work, ignore_errors=True)
    # A SONG THAT HAS TEXTURES AND WROTE NONE DID NOT SUCCEED. When /tmp filled,
    # every `ez2asset png` write failed, the decode loop skipped each one, and
    # 49 songs were recorded as done having produced nothing at all. A silent
    # zero is worse than a crash: the resume list says the work is finished.
    if nsrc and not n:
        raise SystemExit("%s: %d source textures and NOTHING written (%d undecodable)"
                         % (a.song, nsrc, nfail))

if __name__ == '__main__':
    main()

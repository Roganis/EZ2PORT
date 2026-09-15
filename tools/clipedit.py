#!/usr/bin/env python3
"""clipedit - the visual clip editor (MODDING.md 2.7): a local page over the
JSON form, previewed through the port's own renderer.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    python3 tools/clipedit.py --root "/path/to/Final EX" --theme ~/.config/ez2port/themes/mine \\
                              "system\\title\\Common\\InsertCoin.str" [--port 8765]
    python3 tools/clipedit.py --root ... --theme ... "bg\\Complex\\Complex.scr"     # a SCENE

Opens http://127.0.0.1:8765/ - a timeline with the layers as rows and the
keyframes as markers (drag one along the timeline to move it, click to edit
every field of it, shift-click a row to add one), the layer's texture list
with a picker over the clip's folder, and a preview of any frame rendered by
`ez2bga` - the same combiner recipes the game uses, so what the author sees
is what the port draws. Save writes `<theme>/<game path>.str.json`, which
a running `ez2play --theme <theme>` (with F12's inspector) reloads in place
within half a second; Export writes the binary `.str` beside it.

A `.scr` SCENE opens the same page in its scene mode: the ten sections as
rows on a tick axis (a tick is a frame at 60 Hz), the events as markers -
drag, click to edit its tick, type, name and the decoration bytes of a flag
or cloth record, shift-click a row to add a clip record - a picker over the
scene folder's clips, and the preview at any second from `ez2bga`. Save
writes `<theme>/<game path>.scr.json`, which the port plays in the scene's
place (its clips stay the game's, beside the original).

No dependency beyond Python 3 and a browser: the page is served by this
script, the conversions are `ez2asset to-json / from-json`, the preview is
`ez2bga --shot`. Nothing here reads or writes the game tree - only the
theme's folder and a scratch folder for previews of unsaved edits.
"""
import argparse
import http.server
import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import urllib.parse
import webbrowser

HERE = os.path.dirname(os.path.abspath(__file__))
PORT_DIR = os.path.abspath(os.path.join(HERE, ".."))


def find_tool(name):
    for d in ("build", "build-check", "."):
        p = os.path.join(PORT_DIR, d, name)
        if os.path.exists(p) or os.path.exists(p + ".exe"):
            return p
    return name


def resolve_ci(root, rel):
    """The game's path walked case-insensitively, one component at a time."""
    cur = root
    for comp in [c for c in rel.replace("\\", "/").split("/") if c and c != "."]:
        try:
            names = os.listdir(cur)
        except OSError:
            return None
        hit = comp if comp in names else next((n for n in names if n.lower() == comp.lower()), None)
        if hit is None:
            return None
        cur = os.path.join(cur, hit)
    return cur


class State:
    def __init__(self, a):
        self.root = a.root
        self.theme = os.path.abspath(a.theme)
        self.exe = a.exe
        self.rel = a.clip.replace("\\", "/").strip("/")
        if self.rel.lower().endswith(".json"):
            self.rel = self.rel[:-5]
        self.is_scene = self.rel.lower().endswith(".scr")
        self.game_file = resolve_ci(self.root, self.rel)
        self.theme_json = os.path.join(self.theme, *self.rel.split("/")) + ".json"
        self.theme_str = os.path.join(self.theme, *self.rel.split("/"))
        self.scratch = tempfile.mkdtemp(prefix="clipedit_")
        self.asset = find_tool("ez2asset")
        self.bga = find_tool("ez2bga")
        self.lock = threading.Lock()
        self.doc = self.load()

    def load(self):
        if os.path.exists(self.theme_json):
            with open(self.theme_json, encoding="utf-8") as f:
                return json.load(f)
        src = self.theme_str if os.path.exists(self.theme_str) else self.game_file
        if not src:
            sys.exit("clipedit: %s is neither in the theme nor in the game tree" % self.rel)
        out = subprocess.run([self.asset, "to-json", src], capture_output=True, text=True)
        if out.returncode != 0:
            sys.exit("clipedit: ez2asset to-json failed: %s" % out.stderr.strip())
        return json.loads(out.stdout)

    def save(self, doc):
        os.makedirs(os.path.dirname(self.theme_json), exist_ok=True)
        with open(self.theme_json, "w", encoding="utf-8") as f:
            json.dump(doc, f, indent=1)
        self.doc = doc
        # prove it parses back, the way the port will read it
        chk = subprocess.run([self.asset, "from-json", self.theme_json,
                              os.path.join(self.scratch, "check.scr" if self.is_scene else "check.str")],
                             capture_output=True, text=True)
        return chk.returncode == 0, (chk.stderr or chk.stdout).strip()

    def export(self):
        out = subprocess.run([self.asset, "from-json", self.theme_json, self.theme_str],
                             capture_output=True, text=True)
        return out.returncode == 0, (out.stderr or out.stdout).strip() or self.theme_str

    def preview(self, doc, frame):
        """The frame rendered by ez2bga from a scratch copy of the (unsaved) doc,
        placed at the clip's own game path under a scratch theme so its
        textures resolve as they will in the port."""
        scratch_json = os.path.join(self.scratch, *self.rel.split("/")) + ".json"
        os.makedirs(os.path.dirname(scratch_json), exist_ok=True)
        with open(scratch_json, "w", encoding="utf-8") as f:
            json.dump(doc, f)
        shot = os.path.join(self.scratch, "preview.bmp")
        if self.is_scene:
            cmd = [self.bga, "--root", self.root, "--theme", self.scratch, "--theme", self.theme,
                   "--scene", scratch_json, "--at", "%.4f" % (frame / 60.0), "--shot", shot]
        else:
            cmd = [self.bga, "--root", self.root, "--theme", self.scratch, "--theme", self.theme,
                   scratch_json, "--frame", str(frame), "--shot", shot]
        env = dict(os.environ, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy")
        out = subprocess.run(cmd, capture_output=True, text=True, env=env, timeout=60)
        if out.returncode != 0 or not os.path.exists(shot):
            return None, (out.stderr or out.stdout).strip()
        with open(shot, "rb") as f:
            return f.read(), ""

    def textures(self):
        """Files a record may name beside the clip or scene - the theme's folder
        and the game's: textures for a clip, clips (and textures) for a scene."""
        names = set()
        kinds = ("str", "abm", "bmp") if self.is_scene else ("abm", "bmp", "dds", "png")
        for d in (os.path.dirname(self.theme_json),
                  os.path.dirname(self.game_file) if self.game_file else None):
            if d and os.path.isdir(d):
                for n in os.listdir(d):
                    if n.lower().rsplit(".", 1)[-1] in kinds:
                        names.add(n)
        # a scene's picker leads with the clips its records name
        return sorted(names, key=lambda n: (not n.lower().endswith(".str"), n.lower()))


PAGE = r"""<!doctype html>
<html><head><meta charset="utf-8"><title>clipedit</title>
<style>
 body{margin:0;font:13px system-ui,sans-serif;background:#1b1d22;color:#ddd;display:grid;
      grid-template-rows:auto 1fr auto;grid-template-columns:220px 1fr 300px;height:100vh}
 #bar{grid-column:1/4;padding:6px 10px;background:#262a33;display:flex;gap:10px;align-items:center}
 #bar input[type=range]{flex:1}
 button{background:#3a4152;color:#eee;border:1px solid #555;border-radius:3px;padding:4px 10px;cursor:pointer}
 button:hover{background:#4a5266}
 #layers{overflow:auto;border-right:1px solid #333;padding:6px}
 #layers div.l{padding:4px 6px;cursor:pointer;border-radius:3px}
 #layers div.l.sel{background:#3a5a8a}
 #mid{display:flex;flex-direction:column;min-width:0}
 #timeline{background:#111;flex:0 0 auto}
 #preview{flex:1;display:flex;align-items:center;justify-content:center;background:#000;min-height:0}
 #preview img{max-width:100%;max-height:100%;image-rendering:pixelated}
 #props{overflow:auto;border-left:1px solid #333;padding:6px}
 #props label{display:grid;grid-template-columns:90px 1fr;gap:6px;margin:3px 0;align-items:center}
 #props input,#props select{background:#111;color:#eee;border:1px solid #444;padding:2px 4px;width:100%;box-sizing:border-box}
 #status{grid-column:1/4;padding:4px 10px;background:#262a33;color:#9c9;white-space:pre}
 h4{margin:8px 0 4px;color:#9ab}
 .tex{padding:2px 4px;cursor:pointer}.tex.sel{background:#3a5a8a}
</style></head><body>
<div id="bar">
 <b id="title"></b>
 <button onclick="save()">Save (.str.json)</button>
 <button onclick="exportStr()">Export .str</button>
 <label>frame <input id="frame" type="range" min="0" max="0" value="0" oninput="onFrame()"> <span id="fnum">0</span></label>
 <button onclick="toggle()">Play</button>
</div>
<div id="layers"></div>
<div id="mid"><canvas id="timeline" height="160"></canvas><div id="preview"><img id="shot"></div></div>
<div id="props"></div>
<div id="status">ready</div>
<script>
let doc=null, sel={layer:0,key:-1}, drag=null, playing=false, previewTimer=null, dirty=false, scene=false;
const KEYFIELDS=["framenum","frametype","pos","uv0","uv1","quad","texture_id","anim_type","anim_delta","rotation","color","src_blend","dst_blend","stage_mode"];
const EVFIELDS=["tick","type","name","deco"];
/* SCENE MODE: the ten sections stand in for the layers, the events for the
   keys, and a tick (a frame at 60 Hz) for a frame. rows() / keysOf() /
   frameOf() are the one seam; everything else is shared. */
function rows(){return scene?doc.sections:doc.layers;}
function keysOf(i){return scene?doc.sections[i]:doc.layers[i].keys;}
function frameOf(k){return scene?(k.tick||0):(k.framenum||0);}
function setFrame(k,f){if(scene)k.tick=f;else k.framenum=f;}
function totalFrames(){if(!scene)return Math.max(1,doc.frame_count||1);let m=0;doc.sections.forEach(s=>s.forEach(e=>{m=Math.max(m,e.tick||0);}));return m+600;}
async function load(){
  const r=await fetch("/clip"); const j=await r.json(); doc=j.json; scene=(doc.format==="scr");
  document.getElementById("title").textContent=j.path+(scene?"  (scene: ticks at 60 Hz)":"");
  const fr=document.getElementById("frame"); fr.max=Math.max(1,totalFrames()-1);
  renderLayers(); renderTimeline(); renderProps(); preview();
}
function st(s,ok=true){const e=document.getElementById("status");e.textContent=s;e.style.color=ok?"#9c9":"#f88";}
function renderLayers(){
  const el=document.getElementById("layers"); el.innerHTML=scene?"<h4>sections</h4>":"<h4>layers</h4>";
  rows().forEach((L,i)=>{const d=document.createElement("div");d.className="l"+(i===sel.layer?" sel":"");
    d.textContent=scene?`${i}: ${L.length} events`:`${i}: ${L.textures.length} tex, ${L.keys.length} keys`;
    d.onclick=()=>{sel={layer:i,key:-1};renderLayers();renderTimeline();renderProps();};el.appendChild(d);});
  if(scene)return;
  const b=document.createElement("button");b.textContent="+ layer";b.style.marginTop="8px";
  b.onclick=()=>{doc.layers.push({textures:[],keys:[]});dirty=true;renderLayers();renderTimeline();};el.appendChild(b);
  const b2=document.createElement("button");b2.textContent="- layer";b2.style.marginLeft="6px";
  b2.onclick=()=>{if(doc.layers.length>1){doc.layers.splice(sel.layer,1);sel={layer:0,key:-1};dirty=true;renderLayers();renderTimeline();renderProps();}};el.appendChild(b2);
}
function tlGeom(){const c=document.getElementById("timeline");const w=c.parentElement.clientWidth;c.width=w;
  return {c,w,left:40,rowH:Math.max(14,Math.min(28,(c.height-30)/Math.max(1,rows().length))),frames:totalFrames()};}
function xOf(g,f){return g.left+(f/g.frames)*(g.w-g.left-10);}
function fOf(g,x){return Math.max(0,Math.min(g.frames-1,Math.round((x-g.left)/(g.w-g.left-10)*g.frames)));}
function renderTimeline(){
  const g=tlGeom(), ctx=g.c.getContext("2d"); ctx.fillStyle="#111";ctx.fillRect(0,0,g.w,g.c.height);
  ctx.strokeStyle="#333"; for(let f=0;f<=g.frames;f+=Math.max(1,Math.round(g.frames/12))){const x=xOf(g,f);ctx.beginPath();ctx.moveTo(x,20);ctx.lineTo(x,g.c.height);ctx.stroke();ctx.fillStyle="#666";ctx.fillText(f,x+2,12);}
  rows().forEach((L,i)=>{const y=25+i*g.rowH+g.rowH/2; ctx.fillStyle=i===sel.layer?"#9ab":"#666";ctx.fillText(i,6,y+4);
    ctx.strokeStyle=i===sel.layer?"#345":"#222";ctx.beginPath();ctx.moveTo(g.left,y);ctx.lineTo(g.w-10,y);ctx.stroke();
    keysOf(i).forEach((k,j)=>{const x=xOf(g,frameOf(k));ctx.fillStyle=(i===sel.layer&&j===sel.key)?"#ff8":(scene?({clip:"#6c9",loop:"#6cf",control:"#c66",flag:"#fc6",cloth:"#c9f"}[k.type]||"#999"):(k.frametype?"#8bd":"#6c9"));
      ctx.beginPath();ctx.moveTo(x,y-6);ctx.lineTo(x+5,y);ctx.lineTo(x,y+6);ctx.lineTo(x-5,y);ctx.closePath();ctx.fill();});});
  const cur=+document.getElementById("frame").value; ctx.strokeStyle="#f55";ctx.beginPath();ctx.moveTo(xOf(g,cur),18);ctx.lineTo(xOf(g,cur),g.c.height);ctx.stroke();
}
function hit(ev){const g=tlGeom();const r=g.c.getBoundingClientRect();const x=ev.clientX-r.left,y=ev.clientY-r.top;
  const li=Math.floor((y-25)/g.rowH); if(li<0||li>=rows().length)return {layer:-1};
  let best=-1,bd=8; keysOf(li).forEach((k,j)=>{const d=Math.abs(xOf(g,frameOf(k))-x);if(d<bd){bd=d;best=j;}});
  return {layer:li,key:best,frame:fOf(g,x)};}
const tl=document.getElementById("timeline");
tl.onmousedown=ev=>{const h=hit(ev);if(h.layer<0)return;
  if(h.key<0&&ev.shiftKey){const K=keysOf(h.layer);
    const src=scene?{tick:0,type:"clip",name:""}:(K.length?K[K.length-1]:{framenum:0,frametype:0,pos:[0,0],uv0:[0,0,1,1],uv1:[0,0,1,1],quad:[0,0,0,0,0,0,0,0],texture_id:0,anim_type:0,anim_delta:0,rotation:0,color:[255,255,255,255],src_blend:5,dst_blend:6,stage_mode:0});
    const k=JSON.parse(JSON.stringify(src));setFrame(k,h.frame);K.push(k);K.sort((a,b)=>frameOf(a)-frameOf(b));h.key=K.indexOf(k);dirty=true;}
  sel={layer:h.layer,key:h.key}; if(h.key>=0)drag={layer:h.layer,key:h.key}; renderLayers();renderTimeline();renderProps();};
tl.onmousemove=ev=>{if(!drag)return;const g=tlGeom();const r=g.c.getBoundingClientRect();const f=fOf(g,ev.clientX-r.left);
  const k=keysOf(drag.layer)[drag.key]; if(frameOf(k)!==f){setFrame(k,f);dirty=true;renderTimeline();renderProps();schedulePreview();}};
window.onmouseup=()=>{if(drag){const K=keysOf(drag.layer);const k=K[drag.key];K.sort((a,b)=>frameOf(a)-frameOf(b));sel.key=K.indexOf(k);drag=null;renderTimeline();renderProps();}};
function renderProps(){
  const el=document.getElementById("props"); el.innerHTML="";
  if(scene){renderSceneProps(el);return;}
  const L=doc.layers[sel.layer]; if(!L)return;
  el.insertAdjacentHTML("beforeend","<h4>layer "+sel.layer+" textures</h4>");
  L.textures.forEach((t,i)=>{const d=document.createElement("div");d.className="tex";d.textContent=i+": "+t;
    d.onclick=()=>{if(sel.key>=0){L.keys[sel.key].texture_id=i;dirty=true;renderProps();schedulePreview();}};
    const x=document.createElement("span");x.textContent=" ✖";x.style.cursor="pointer";x.onclick=e=>{e.stopPropagation();L.textures.splice(i,1);dirty=true;renderProps();renderLayers();};d.appendChild(x);el.appendChild(d);});
  const pick=document.createElement("select");pick.innerHTML="<option value=''>+ add texture...</option>";
  (window.texlist||[]).forEach(n=>{const o=document.createElement("option");o.value=n;o.textContent=n;pick.appendChild(o);});
  pick.onchange=()=>{if(pick.value){L.textures.push(pick.value);dirty=true;renderProps();renderLayers();}};el.appendChild(pick);
  if(sel.key<0){el.insertAdjacentHTML("beforeend","<h4>no key selected</h4><div>click a marker; shift-click a row to add one</div>");return;}
  const k=L.keys[sel.key]; el.insertAdjacentHTML("beforeend","<h4>key "+sel.key+" @ "+k.framenum+"</h4>");
  KEYFIELDS.forEach(f=>{const lab=document.createElement("label");lab.textContent=f;const inp=document.createElement("input");
    inp.value=Array.isArray(k[f])?k[f].join(", "):(k[f]===undefined?"":k[f]);
    inp.onchange=()=>{let v=inp.value.trim();
      if(Array.isArray(k[f]))v=v.split(",").map(s=>{const n=Number(s);return isNaN(n)?s.trim():n;});
      else{const n=Number(v);v=(v!==""&&!isNaN(n))?n:v;}
      k[f]=v;dirty=true;renderTimeline();schedulePreview();};
    lab.appendChild(inp);el.appendChild(lab);});
  const del=document.createElement("button");del.textContent="delete key";del.onclick=()=>{L.keys.splice(sel.key,1);sel.key=-1;dirty=true;renderTimeline();renderProps();renderLayers();schedulePreview();};el.appendChild(del);
}
function renderSceneProps(el){
  const K=keysOf(sel.layer); el.insertAdjacentHTML("beforeend","<h4>section "+sel.layer+" - "+K.length+" events</h4>");
  if(sel.key<0){el.insertAdjacentHTML("beforeend","<div>click a marker; shift-click a row to add a clip record</div>");return;}
  const k=K[sel.key]; el.insertAdjacentHTML("beforeend","<h4>event "+sel.key+" @ tick "+k.tick+" ("+((k.tick||0)/60).toFixed(2)+" s)</h4>");
  EVFIELDS.forEach(f=>{if(f==="deco"&&!(k.type==="flag"||k.type==="cloth"))return;
    const lab=document.createElement("label");lab.textContent=f;let inp;
    if(f==="type"){inp=document.createElement("select");["control","clip","loop","flag","cloth"].forEach(t=>{const o=document.createElement("option");o.value=t;o.textContent=t;if(k.type===t)o.selected=true;inp.appendChild(o);});
      inp.onchange=()=>{k.type=inp.value;if((k.type==="flag"||k.type==="cloth")&&!k.deco)k.deco=new Array(28).fill(0);dirty=true;renderTimeline();renderProps();schedulePreview();};}
    else if(f==="name"){inp=document.createElement("select");const cur=k.name||"";const opts=[""].concat(window.texlist||[]);if(cur&&!opts.includes(cur))opts.push(cur);
      opts.forEach(n=>{const o=document.createElement("option");o.value=n;o.textContent=n||"(none)";if(n===cur)o.selected=true;inp.appendChild(o);});
      inp.onchange=()=>{k.name=inp.value;dirty=true;renderLayers();schedulePreview();};}
    else{inp=document.createElement("input");inp.value=Array.isArray(k[f])?k[f].join(", "):(k[f]===undefined?"":k[f]);
      inp.onchange=()=>{let v=inp.value.trim();if(f==="deco")v=v.split(",").map(x=>Number(x)|0);else v=Number(v)|0;k[f]=v;dirty=true;renderTimeline();renderProps();schedulePreview();};}
    lab.appendChild(inp);el.appendChild(lab);});
  const del=document.createElement("button");del.textContent="delete event";del.onclick=()=>{K.splice(sel.key,1);sel.key=-1;dirty=true;renderTimeline();renderProps();renderLayers();schedulePreview();};el.appendChild(del);
}
function onFrame(){const v=document.getElementById("frame").value;document.getElementById("fnum").textContent=scene?(v+" ("+(v/60).toFixed(2)+" s)"):v;renderTimeline();schedulePreview();}
function schedulePreview(){clearTimeout(previewTimer);previewTimer=setTimeout(preview,250);}
async function preview(){const f=+document.getElementById("frame").value;
  const r=await fetch("/preview?frame="+f,{method:"POST",body:JSON.stringify(doc)});
  if(r.ok){const b=await r.blob();document.getElementById("shot").src=URL.createObjectURL(b);}else st("preview: "+await r.text(),false);}
async function save(){const r=await fetch("/save",{method:"POST",body:JSON.stringify(doc)});const t=await r.text();st(t,r.ok);if(r.ok)dirty=false;}
async function exportStr(){const r=await fetch("/export",{method:"POST"});st(await r.text(),r.ok);}
function toggle(){playing=!playing;if(playing)tick();}
function tick(){if(!playing)return;const fr=document.getElementById("frame");fr.value=(+fr.value+(scene?30:1))%(+fr.max+1);onFrame();setTimeout(tick,scene?500:1000/(doc.fps||60)*4);}
fetch("/textures").then(r=>r.json()).then(j=>{window.texlist=j;}).then(load);
window.onbeforeunload=()=>dirty?"unsaved edits":null;
window.onresize=renderTimeline;
</script></body></html>
"""


def make_handler(state):
    class H(http.server.BaseHTTPRequestHandler):
        def log_message(self, *a):
            pass

        def send(self, code, body, ctype="text/plain; charset=utf-8"):
            if isinstance(body, str):
                body = body.encode("utf-8")
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def body_json(self):
            n = int(self.headers.get("Content-Length", "0") or 0)
            return json.loads(self.rfile.read(n).decode("utf-8")) if n else None

        def do_GET(self):
            u = urllib.parse.urlparse(self.path)
            if u.path == "/":
                self.send(200, PAGE, "text/html; charset=utf-8")
            elif u.path == "/clip":
                self.send(200, json.dumps({"path": state.rel, "theme": state.theme, "json": state.doc}),
                          "application/json")
            elif u.path == "/textures":
                self.send(200, json.dumps(state.textures()), "application/json")
            else:
                self.send(404, "not here")

        def do_POST(self):
            u = urllib.parse.urlparse(self.path)
            with state.lock:
                if u.path == "/save":
                    ok, msg = state.save(self.body_json())
                    self.send(200 if ok else 400, "saved %s%s" % (state.theme_json, ("\n" + msg) if msg else "")
                              if ok else "NOT saved as a valid clip: " + msg)
                elif u.path == "/export":
                    ok, msg = state.export()
                    self.send(200 if ok else 400, ("exported " if ok else "export failed: ") + msg)
                elif u.path == "/preview":
                    q = urllib.parse.parse_qs(u.query)
                    frame = int(q.get("frame", ["0"])[0])
                    img, err = state.preview(self.body_json(), frame)
                    if img is None:
                        self.send(500, err or "no image")
                    else:
                        self.send(200, img, "image/bmp")
                else:
                    self.send(404, "not here")
    return H


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("clip", help="the clip's GAME path, e.g. system\\title\\Common\\InsertCoin.str")
    ap.add_argument("--root", default=os.environ.get("EZ2_ROOT"), help="the game data folder")
    ap.add_argument("--theme", required=True, help="the theme folder to write into")
    ap.add_argument("--exe", default=os.environ.get("EZ2_EXE"))
    ap.add_argument("--port", type=int, default=8765)
    ap.add_argument("--no-browser", action="store_true")
    a = ap.parse_args()
    if not a.root:
        sys.exit("clipedit: --root or EZ2_ROOT is needed")
    state = State(a)
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", a.port), make_handler(state))
    url = "http://127.0.0.1:%d/" % a.port
    print("clipedit: %s -> %s\n          %s" % (state.rel, state.theme_json, url))
    if not a.no_browser:
        threading.Timer(0.5, lambda: webbrowser.open(url)).start()
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        shutil.rmtree(state.scratch, ignore_errors=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())

"""assets.py : every picture, the keys and the two typefaces -> main/assets.bin, and main/assets.h that says where each thing is in it.
The pictures are drawn here; only the lane covers come from art/cover (the port's own drawings, ez2/lanecover.c).
Needs numpy, Pillow and rsvg-convert. Pictures are 5-6-5 (little-endian) with a separate alpha of 0..32; letters are alpha only.
Keys are drawn at every height they are used at, 17 across: the middle column is stretched. SPDX-License-Identifier: GPL-3.0-or-later"""
import os,io,subprocess,struct,numpy as np; from PIL import Image,ImageFont,ImageDraw
A=os.path.dirname(os.path.abspath(__file__)); M=A+'/../main/'; blob=bytearray(); out=['#pragma once','/* Made by art/assets.py. Offsets are into assets.bin. */','#include "gfx.h"']
def put(b):
    while len(blob)%4: blob.append(0)
    o=len(blob); blob.extend(b); return o
def c565(a): a=a.astype(np.float32); return ((np.floor(a[...,0]/255*31+.5)).astype(int)<<11|(np.floor(a[...,1]/255*63+.5)).astype(int)<<5|(np.floor(a[...,2]/255*31+.5)).astype(int)).astype('<u2')
def sprite(n,im,opaque=False):
    a=np.asarray(im.convert('RGBA')); px=put(c565(a[...,:3]).tobytes()); al=0 if opaque else put((a[...,3].astype(int)*33>>8).astype(np.uint8).tobytes())
    out.append(f'inline constexpr Sprite {n}{{{a.shape[1]}, {a.shape[0]}, {px}, {al}}};')
put(b'EZA1')
def svg(w,h,body,defs=''):
    s=f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" viewBox="0 0 {w} {h}"><defs>{defs}</defs>{body}</svg>'
    p=subprocess.run(['rsvg-convert','-w',str(w*4)],input=s.encode(),stdout=subprocess.PIPE,check=True).stdout
    a=np.asarray(Image.open(io.BytesIO(p)).convert('RGBA')).astype(np.float32); al=a[...,3:]/255; pm=a[...,:3]*al
    f=lambda x:x.reshape(h,4,w,4,-1).mean((1,3)); al=f(al); pm=f(pm)/np.maximum(al,1e-4); return Image.fromarray(np.dstack([pm,al*255]).round().clip(0,255).astype(np.uint8))
def grad(i,*st,x2=0,y2=1): return f'<linearGradient id="{i}" x1="0" y1="0" x2="{x2}" y2="{y2}">'+''.join(f'<stop offset="{o}" stop-color="{c}" stop-opacity="{a}"/>' for o,c,a in st)+'</linearGradient>'
# the pages' ground: a plain dark one, and the same with the reader's field for the page that waits for a card
def ground(field):
    d=grad('g',(0,'#081a30',1),(.55,'#050d1a',1),(1,'#03070e',1))+'<radialGradient id="r"><stop offset="0" stop-color="#1c6fb0" stop-opacity=".55"/><stop offset="1" stop-color="#1c6fb0" stop-opacity="0"/></radialGradient>'
    b='<rect width="240" height="320" fill="url(#g)"/>'+''.join(f'<circle cx="{x}" cy="{y}" r=".8" fill="#2a5f8a" fill-opacity=".45"/>' for y in range(44,320,16) for x in range(8,240,16))
    if field: b+='<ellipse cx="120" cy="176" rx="112" ry="70" fill="url(#r)"/><circle cx="120" cy="176" r="24" fill="#07182b" stroke="#35c8ff" stroke-width="2"/>'+''.join(f'<path d="M{114+k*5} {170-k*3}a{8+k*5} {8+k*5} 0 0 1 0 {12+k*6}" fill="none" stroke="#bfeaff" stroke-width="2" stroke-linecap="round"/>' for k in range(3))+'<rect y="248" width="240" height="72" fill="#03070e" fill-opacity=".8"/><rect y="248" width="240" height="1.5" fill="#1c8cc8"/>'
    return svg(240,320,b+'<rect width="240" height="30" fill="#03070e" fill-opacity=".8"/><rect y="0" width="240" height="1.5" fill="#12b4ff"/><rect y="29" width="240" height="1.5" fill="#12b4ff"/>',d)
sprite('IMG_IDLE',ground(True),True); sprite('IMG_MENU',ground(False),True)
sprite('IMG_CARD',svg(120,76,'<rect x="1" y="1" width="118" height="74" rx="8" fill="url(#c)" stroke="#8fdcff" stroke-width="1.5"/><rect x="12" y="26" width="24" height="18" rx="3.5" fill="#f2c14e"/><path d="M12 35h24M20 26v18M28 26v18" stroke="#8a6414" stroke-width="1.2"/>'+''.join(f'<path d="M{44+k*6} {30-k*2}a{9+k*4} {9+k*4} 0 0 1 0 {10+k*4}" fill="none" stroke="#eaf8ff" stroke-width="2" stroke-linecap="round"/>' for k in range(3))+'<rect x="12" y="55" width="58" height="5" rx="2.5" fill="#eaf8ff" fill-opacity=".85"/><rect x="12" y="64" width="34" height="3" rx="1.5" fill="#eaf8ff" fill-opacity=".45"/>',grad('c',(0,'#2f8fe0',1),(1,'#0b2f66',1),x2=1)))
for n,e,f,o in('LAMP','#5dffa8','#5dffa8',.3),('LAMP_OFF','#1d6d9c','#0b2030',.25): sprite('IMG_'+n,svg(14,14,f'<circle cx="7" cy="7" r="6.5" fill="{e}" fill-opacity="{o}"/><circle cx="7" cy="7" r="4" fill="{f}" stroke="{e}"/>'))
for n,e,f in('ON','#35c8ff','#d6f6ff'),('OFF','#24506e','#0b1a28'),('BAD','#ff5a6a','#ffc4ca'): sprite('IMG_PIP_'+n,svg(28,28,f'<circle cx="14" cy="14" r="12" fill="#050d18" stroke="{e}" stroke-width="2"/><circle cx="14" cy="14" r="5.5" fill="{f}"/>'))
for n,w,h,p in('LEFT',16,20,'M14 2V18L2 10z'),('RIGHT',16,20,'M2 2V18L14 10z'),('UP',20,14,'M2 12H18L10 2z'),('DOWN',20,14,'M2 2H18L10 12z'),('POINT',8,10,'M1 1V9L7 5z'):
    sprite('IMG_'+n,svg(w,h,f'<path d="{p}" fill="#ffd21a" stroke="#ffd21a" stroke-width="1" stroke-linejoin="round"/>'))
    if n in('LEFT','RIGHT'): sprite(f'IMG_{n}_OFF',svg(w,h,f'<path d="{p}" fill="#2a3a46" stroke="#2a3a46" stroke-width="1" stroke-linejoin="round"/>'))
KEYS=[('dark',('#13202e','#070d15','#24506e',.10,'#1d6d9c'),('#1c4a6c','#0c2a42','#7fe0ff',.22,'#bff2ff')),('blue',('#1492e0','#07437e','#58d4ff',.30,'#c8f6ff'),('#5fd0ff','#1583cc','#e6fbff',.45,'#ffffff')),('red',('#e8263c','#7c0a1a','#ff7d8a',.30,'#ffc4ca'),('#ff7080','#c01c30','#ffe4e8',.45,'#ffffff'))]
HS=[34,36,40,42,44,48,50,52,54]
def key(h,top,bot,edge,shine,glow):
    w=40; im=svg(w,h,f'<rect x=".75" y=".75" width="{w-1.5}" height="{h-1.5}" rx="5.5" fill="url(#g)" stroke="{edge}" stroke-width="1.5"/><rect x="2.5" y="2.5" width="{w-5}" height="{h*.4}" rx="3.8" fill="url(#s)"/><rect x="6" y="{h-4}" width="{w-12}" height="1.5" fill="{glow}"/>',grad('g',(0,top,1),(1,bot,1))+grad('s',(0,'#fff',shine),(1,'#fff',.02)))
    a=np.asarray(im); return Image.fromarray(np.concatenate([a[:,:8],a[:,20:21],a[:,-8:]],1))
for n,off,on in KEYS:
    for h in HS: sprite(f'KEY_{n}_{h}',key(h,*off)); sprite(f'KEY_{n}_{h}_on',key(h,*on))
out.append('inline constexpr int KEY_HEIGHTS[] = {'+', '.join(map(str,HS))+'};')
for t in('','_on'): out.append(f'inline constexpr const Sprite *KEY_ART{t.upper()}[3][{len(HS)}] = {{'+', '.join('{'+', '.join(f'&KEY_{n}_{h}{t}' for h in HS)+'}' for n,_,_ in KEYS)+'};')
sprite('IMG_CAPSULE',svg(24,22,'<rect x="1" y="1" width="22" height="20" rx="10" fill="#03162a" fill-opacity=".9" stroke="#18a8f0" stroke-width="1.5"/>'))
sprite('IMG_PLATE',svg(224,92,'<rect x="1" y="1" width="222" height="90" rx="7" fill="url(#g)" stroke="#2cc4ff" stroke-width="1.6"/><path d="M10 82H96l12-12" fill="none" stroke="#1c7fd0" stroke-width="1.5"/><path d="M12 11h52l-4 9H8z" fill="#eaf8ff"/><path d="M69 11h18l-4 9H65z" fill="#ff3d4f"/>',grad('g',(0,'#0b2f55',1),(.6,'#061326',1),(1,'#04203a',1),x2=1)))
def font(n,file,size,only=None):
    f=ImageFont.truetype(f'{A}/fonts/{file}',size,layout_engine=ImageFont.Layout.BASIC); big=ImageFont.truetype(f'{A}/fonts/{file}',size*8,layout_engine=ImageFont.Layout.BASIC); asc,desc=f.getmetrics(); g=[]
    for ch in [chr(i) for i in range(32,127)]+['\u2014']:
        
        if only and ch not in only: g.append('{0, 0, 0, 0, 0, 0}'); continue
        x0,y0,x1,y1=big.getbbox(ch,anchor='ls'); x0,y0=int(np.floor(x0/8)),int(np.floor(y0/8)); x1,y1=int(np.ceil(x1/8)),int(np.ceil(y1/8)); w,h=max(0,x1-x0),max(0,y1-y0); o=0
        if w and h:
            im=Image.new('L',(w*8,h*8)); ImageDraw.Draw(im).text((-x0*8,-y0*8),ch,font=big,fill=255,anchor='ls'); a=np.asarray(im).astype(np.float32).reshape(h,8,w,8).mean((1,3)); a=(a/255)**.88*32; o=put(np.round(a).astype(np.uint8).tobytes())
        g.append(f'{{{x0}, {y0}, {w}, {h}, {round(big.getlength(ch)*2)}, {o}}}')
    cx0,cy0,cx1,cy1=big.getbbox('H',anchor='ls')
    out.append(f'inline constexpr Glyph {n}_G[] = {{{", ".join(g)}}};'); out.append(f'inline constexpr Font {n}{{{n}_G, {round(-cy0/8)}, {size}}};')
for s in(16,20,28): font(f'HEAD{s}','ReaderHeading.ttf',s)
for s in(12,14,16): font(f'BODY{s}','ReaderText.ttf',s)
font('NUM52','ReaderHeading.ttf',52,'0123456789')
# the lane covers: the port's own drawings (ez2/lanecover.c, 220x142 at 1.375 pixels to one of the game's)
COVERS=['BLACK','FINAL','FN','TRAVELER','NIGHT','EVOLVE','AZURE','STEEL']
for k in('','_up'):                              # let down, and lifted
    for i in range(len(COVERS)): sprite(f'COVER_{i}{k}',Image.open(f'{A}/cover/{i}{k}.png'),True)
out.append(f'inline constexpr int COVERS = {len(COVERS)};')
out.append('inline constexpr const Sprite *COVER_ART[2][8] = {'+', '.join('{'+', '.join(f'&COVER_{i}{k}' for i in range(len(COVERS)))+'}' for k in('','_up'))+'};')
out.append('inline constexpr const char *COVER_NAMES[] = {'+', '.join(f'"{n}"' for n in COVERS)+'};')
open(M+'assets.bin','wb').write(blob); open(M+'assets.h','w').write('\n'.join(out)+'\n'); print(len(blob),'bytes')

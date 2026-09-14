#!/usr/bin/env python3
"""Trace every text plate in bg/, with the topology check as the GATE.

    tools/vsr/textvec_sweep.py --root "<game root>" [--work build/textvec]

Walks every texture, flags the ones hdpack's own rule reads as text, and
traces those. A trace is ACCEPTED only when the number of counters in the
traced silhouette matches the source's; anything else is reported and would
fall back to the resample. The point of the run is the failure RATE - one
good example proves nothing about a library of 28,000.
"""
import argparse, glob, os, subprocess, sys, time
HERE=os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE)); sys.path.insert(0, HERE)
import hdpack, textvec
from PIL import Image

def main():
    ap=argparse.ArgumentParser()
    ap.add_argument('--root', required=True)
    ap.add_argument('--work', default='build/textvec')
    ap.add_argument('--limit', type=int, default=0)
    a=ap.parse_args()
    a.root=os.path.expanduser(a.root)
    tool=hdpack.find_asset_tool(None)
    os.makedirs(a.work, exist_ok=True)
    tmp=os.path.join(a.work,'_t.png')
    files=sorted(glob.glob(os.path.join(a.root,'bg','*','*.abm')))
    if a.limit: files=files[:a.limit]
    n=flagged=ok=bad=skip=0
    t0=time.time()
    log=open(os.path.join(a.work,'sweep.log'),'w')
    for f in files:
        n+=1
        if n % 2000 == 0:
            print("  %d/%d  flagged %d  traced %d  topology-fail %d  unusable %d  (%.0f min)"
                  % (n,len(files),flagged,ok,bad,skip,(time.time()-t0)/60), flush=True)
        if subprocess.run([tool,'png','--key-black',f,tmp],capture_output=True).returncode: continue
        try: im=Image.open(tmp).convert('RGBA')
        except Exception: continue
        if not hdpack.looks_like_text(im): continue
        flagged+=1
        rel=os.path.relpath(f,os.path.join(a.root,'bg'))
        out=os.path.join(a.work, rel.replace('/','__')[:-4]+'.png')
        try:
            res,note=textvec.trace(tmp,out,scale=2)
        except Exception as e:
            skip+=1; log.write("ERROR %s %r\n"%(rel,e)); continue
        if res is None:
            skip+=1; log.write("SKIP %s %s\n"%(rel,note)); continue
        if 'refused' in note:
            skip+=1; log.write("NOTTYPE %s %s\n"%(rel,note)); continue
        if 'MISMATCH' in note:
            bad+=1; log.write("TOPOLOGY %s %s\n"%(rel,note))
        else:
            ok+=1; log.write("OK %s %s\n"%(rel,note))
    print("\n%d textures, %d read as text" % (n,flagged))
    print("   traced and topology-clean : %d (%.0f%% of flagged)" % (ok,100*ok/max(flagged,1)))
    print("   topology MISMATCH         : %d (%.0f%%)" % (bad,100*bad/max(flagged,1)))
    print("   no clear ink/ground split : %d (%.0f%%)" % (skip,100*skip/max(flagged,1)))
    log.close()

if __name__=='__main__':
    main()

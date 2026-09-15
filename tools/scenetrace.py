#!/usr/bin/env python3
"""scenetrace - the scene tree of a recorded ez2play session, from the code.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    EZ2_TRACE_SCENES=run.jsonl ez2play ...        # record (ez2/scenetrace.h)
    python3 tools/scenetrace.py run.jsonl > SCENES.md
    python3 tools/scenetrace.py run.jsonl --mermaid   # the flow graph only

MODDING.md 2.3: per screen, every clip opened (path, first-draw frame and
offset, layers, length), every sound played, every movie, every input the
screen drained, and the transition it made - and a Mermaid graph of the
screens as the run walked them. It comes from the running code rather than
from a document, so it stays true as the screens change. The channel names
come from platform/platform.h's EZ_IN_ enum, read here so they cannot drift.
"""
import json
import os
import re
import sys
from collections import OrderedDict, defaultdict


def channel_names():
    here = os.path.dirname(os.path.abspath(__file__))
    hdr = os.path.join(here, "..", "platform", "platform.h")
    try:
        text = open(hdr, encoding="utf-8", errors="replace").read()
    except OSError:
        return {}
    m = re.search(r"EZ_IN_KEY1\s*=\s*0(.*?)EZ_IN_COUNT", text, re.S)
    if not m:
        return {}
    body = "EZ_IN_KEY1 " + re.sub(r"/\*.*?\*/", "", m.group(1), flags=re.S)
    names = re.findall(r"\bEZ_IN_[A-Z0-9_]+", body)
    return {i: n[len("EZ_IN_"):].lower() for i, n in enumerate(names)}


def load(path):
    events = []
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            line = line.strip()
            if not line.startswith("{"):
                continue
            try:
                events.append(json.loads(line))
            except ValueError:
                continue
    return events


def visits(events):
    """One entry per screen VISIT, in order: its events and its length."""
    out = []
    cur = None
    for e in events:
        if e.get("ev") == "screen":
            cur = {"name": e.get("name", "?"), "t": e.get("t", 0), "events": [], "frames": 0}
            out.append(cur)
        elif cur is not None:
            cur["events"].append(e)
            cur["frames"] = max(cur["frames"], int(e.get("frame", 0)))
    return out


def mermaid(vs):
    edges = OrderedDict()
    for a, b in zip(vs, vs[1:]):
        key = (a["name"], b["name"])
        edges.setdefault(key, []).append(a["frames"])
    lines = ["```mermaid", "flowchart LR"]
    seen = set()
    for v in vs:
        if v["name"] not in seen:
            seen.add(v["name"])
            lines.append("    %s[%s]" % (v["name"], v["name"]))
    for (a, b), frames in edges.items():
        label = "%d frame%s" % (min(frames), "" if len(frames) == 1 else "s (x%d)" % len(frames))
        lines.append("    %s -->|%s| %s" % (a, label, b))
    lines.append("```")
    return "\n".join(lines)


def report(vs, chan):
    out = [mermaid(vs), ""]
    # merge the visits of one screen: the first visit is the reference, later
    # ones only add what they opened that the first did not
    by_name = OrderedDict()
    for v in vs:
        by_name.setdefault(v["name"], []).append(v)
    for name, vlist in by_name.items():
        out.append("## %s  (%d visit%s, %s frames)" % (
            name, len(vlist), "" if len(vlist) == 1 else "s",
            "/".join(str(v["frames"]) for v in vlist)))
        clips = OrderedDict()
        sounds = OrderedDict()
        videos = OrderedDict()
        inputs = []
        for vi, v in enumerate(vlist):
            for e in v["events"]:
                ev = e.get("ev")
                p = e.get("path", "")
                if ev == "clip_open":
                    c = clips.setdefault(p, {"open": e["frame"], "draw": None, "dx": 0, "dy": 0,
                                             "free": None, "layers": e.get("layers"),
                                             "len": e.get("frames"), "fps": e.get("fps"), "visits": set()})
                    c["visits"].add(vi)
                elif ev == "clip_draw" and p in clips and clips[p]["draw"] is None:
                    clips[p].update(draw=e["frame"], dx=e.get("dx", 0), dy=e.get("dy", 0))
                elif ev == "clip_free" and p in clips and clips[p]["free"] is None:
                    clips[p]["free"] = e["frame"]
                elif ev == "sound_play":
                    s = sounds.setdefault(p, {"frames": [], "loop": e.get("loop", 0)})
                    if vi == 0:
                        s["frames"].append(e["frame"])
                elif ev == "video_open":
                    videos[p] = e.get("seconds")
                elif ev == "input" and vi == 0:
                    inputs.append((e["frame"], chan.get(e.get("channel"), str(e.get("channel"))),
                                   "down" if e.get("down") else "up"))
        if clips:
            out.append("")
            out.append("| clip | opened | first draw | offset | layers | length | freed |")
            out.append("|---|---|---|---|---|---|---|")
            for p, c in clips.items():
                out.append("| `%s` | %s | %s | %s | %s | %s @ %s fps | %s |" % (
                    p, c["open"], "-" if c["draw"] is None else c["draw"],
                    "%g,%g" % (c["dx"], c["dy"]), c["layers"], c["len"], c["fps"],
                    "-" if c["free"] is None else c["free"]))
        if videos:
            out.append("")
            for p, s in videos.items():
                out.append("- movie `%s`%s" % (p, "" if s is None else " (%.1f s)" % s))
        if sounds:
            out.append("")
            out.append("| sound | played at | loop |")
            out.append("|---|---|---|")
            for p, s in sounds.items():
                out.append("| `%s` | %s | %s |" % (
                    p, ", ".join(str(f) for f in s["frames"][:12]) + (" ..." if len(s["frames"]) > 12 else ""),
                    "yes" if s["loop"] else "no"))
        if inputs:
            out.append("")
            out.append("inputs drained on the first visit: " + ", ".join(
                "%s %s @%d" % (c, d, f) for f, c, d in inputs[:40]) + (" ..." if len(inputs) > 40 else ""))
        out.append("")
    return "\n".join(out)


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    events = load(sys.argv[1])
    vs = visits(events)
    if "--mermaid" in sys.argv:
        print(mermaid(vs))
    else:
        print("# Scene trace: %s\n" % os.path.basename(sys.argv[1]))
        print(report(vs, channel_names()))
    return 0


if __name__ == "__main__":
    sys.exit(main())

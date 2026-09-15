#!/usr/bin/env python3
"""census.py - what a theme would have to draw, texture by texture.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../../LICENSE.

The generation pipeline (THEMEGEN.md) never invents a layout: the code and
the clips assume every texture's size, silhouette and cell grid, so a theme
restyles in place. Before any GPU time this script answers the only
question that sizes the job - which of the game's 34,000 system textures a
theme needs at all, and what KIND of picture each one is - and writes the
answer as `census.json`, the work list every later stage reads and marks.

    tools/theme/census.py --root "<game root>" [--out build/theme/census.json]
                          [--asset build/ez2asset] [--screens screens]
                          [--text text] [--csv build/theme/census.csv]

Per texture (a path under the game root, .abm as the tree ships it):
  * the survey `ez2asset stats` makes - size, depth, alpha cover and box
    after the game's black key, distinct colours, luma, saturation;
  * who draws it: the clips (.str) that name it, the skins (.pvi) that
    name it, the screen roles (screens/*.ini) that point at it, and the
    native-text manifests (text/*.ini) that already replace its words;
  * a CLASS and a DECISION, from the rules in `classify` below.

Classes and their first-version decisions:
  per-song      disc, eyecatch, songname, Channel_*: content, never theme  keep
  mask          `_m`/`_mask`/`-m` twins: alpha the game draws at DESTCOLOR  keep
  solid         a fill of one or two colours (0_black, fadeblack)          keep
  tiny          16 px or less on the long side                             keep
  flipbook      a numbered run of eight or more frames (video as textures) keep
  native-text   a plate the text manifests already render from a font     font
  glow          a `_glow` twin of another texture                          derive
  digit-font    a run of ten glyph tiles                                   derive
  play-skin     a mode folder's panel art (the .pvi's textures)            remap
  backdrop      a near-opaque picture 256 px or bigger                     generate
  plate         a sprite with alpha (a frame, a tab, a cursor, a plate)    generate
  icon          a small alpha sprite, 64 px or less                        generate

`dup_of` marks a texture whose bytes equal an earlier one (the mode folders
share most of their art), so the counts of unique work are the honest ones.
NOTHING THIS WRITES MAY BE COMMITTED: it lists the user's own game data.
"""
import argparse, hashlib, json, os, re, subprocess, sys, time
from collections import Counter, defaultdict

PER_SONG = {"disc", "discsmall", "resultdisc", "eyecatch", "songname",
            "channel_disc", "channel_eyecatch", "channel_tag", "channel_info",
            "songrank", "rsname", "internetranking"}
MASK_RE = re.compile(r"(?:_m|_mask|-m|_mask\d*|_m\d+)(?:_tex)?$", re.I)
WORDS_RE = re.compile(r"txt|text|typo|logo|copyright|notice|_tex$|title|name|word|font", re.I)
# D3DBLEND: 1 ZERO 2 ONE 3 SRCCOLOR 4 INVSRCCOLOR 5 SRCALPHA 6 INVSRCALPHA
# 9 DESTCOLOR 10 INVDESTCOLOR. A layer that multiplies the destination is a
# mask; 2/2 is additive, where black is transparent and alpha is ignored.
MASK_BLENDS = {(9, 6), (9, 1), (1, 3), (1, 4), (9, 2)}
ADDITIVE_BLENDS = {(2, 2), (5, 2)}
GLOW_RE = re.compile(r"(?:_glow|_g)$", re.I)
NUM_RE = re.compile(r"^(.*?)(\d{2,5})$")


def norm(rel):
    """The tree's own spelling of a path, lower-cased with forward slashes,
    .bmp taken as .abm - the game asks for .bmp names and the disk holds .abm."""
    r = rel.replace("\\", "/").lower().strip("/")
    if r.endswith(".bmp"):
        r = r[:-4] + ".abm"
    elif r.endswith(".wav"):
        r = r[:-4] + ".ssf"
    return r


def pattern_re(pat):
    """A role's printf pattern (`%s`, `%c`, `%02d`) as a regex over norm() paths."""
    out, i = "", 0
    while i < len(pat):
        m = re.match(r"%[-0]?\d*[lh]?([sducx])", pat[i:])
        if m:
            out += {"s": r"[^/]+", "d": r"\d+", "u": r"\d+", "c": r".", "x": r"[0-9a-f]+"}[m.group(1)]
            i += m.end()
        else:
            out += re.escape(pat[i])
            i += 1
    return re.compile("^" + out + "$")


class Tree:
    """Case-insensitive view of <root>/system, keyed by norm()."""

    def __init__(self, root):
        self.root = root
        self.files = {}          # norm rel -> real rel
        self.by_dir = defaultdict(list)
        for dp, dn, fn in os.walk(os.path.join(root, "system")):
            for f in fn:
                real = os.path.relpath(os.path.join(dp, f), root)
                n = norm(real)
                self.files[n] = real
                self.by_dir[os.path.dirname(n)].append(n)

    def resolve(self, base_dir, ref):
        """A clip's or skin's reference: relative to its own folder, else
        to the game root (skin.c resolve, bga.c's texture lookup)."""
        r = norm(ref)
        for cand in (norm(base_dir + "/" + r) if base_dir else r, r):
            if cand in self.files:
                return cand
        return None

    def series(self, base_dir, prefix):
        """`prefix` + N + .bmp for N = 0.. (skin.c tex_series)."""
        out, n = [], 0
        while True:
            hit = self.resolve(base_dir, "%s%d.bmp" % (prefix, n))
            if not hit:
                break
            out.append(hit)
            n += 1
        return out


def run_stats(asset, root, rels, workdir):
    """ez2asset stats over every path, in one process per 4000 files."""
    rows = {}
    clips = defaultdict(list)     # clip norm rel -> [(layer, texture ref, src, dst)]
    clipinfo = {}
    bad = []
    for i in range(0, len(rels), 4000):
        lst = os.path.join(workdir, "stats-%d.lst" % i)
        with open(lst, "w") as f:
            for r in rels[i:i + 4000]:
                f.write(os.path.join(root, r) + "\n")
        out = subprocess.run([asset, "stats", "@" + lst], capture_output=True, text=True).stdout
        for line in out.splitlines():
            c = line.split("\t")
            rel = norm(os.path.relpath(c[1], root))
            if c[0] == "abm":
                w, h, bpp, alpha, keyed, cover, x0, y0, x1, y1, col, luma, sat, border = map(int, c[2:16])
                rows[rel] = dict(w=w, h=h, bpp=bpp, alpha=alpha, keyed=keyed, cover=cover / 1000.0,
                                 box=[x0, y0, x1, y1], colours=col, luma=luma, sat=sat,
                                 border=border / 1000.0)
            elif c[0] == "str":
                clipinfo[rel] = dict(frames=int(c[2]), fps=int(c[3]))
                if c[5]:
                    clips[rel].append((int(c[4]), c[5], int(c[6]), int(c[7])))
            else:
                bad.append((rel, c[2] if len(c) > 2 else "?"))
    return rows, clips, clipinfo, bad


PVI_TEX_KEYS = re.compile(r"(?:tex|texture|bitmap|font)$", re.I)


def pvi_refs(path):
    """Every texture a .pvi names: (key, value). A value without .bmp is a
    series prefix (NoteAniTexture, Font) - skin.c appends N + .bmp."""
    refs = []
    try:
        text = open(path, "r", encoding="cp949", errors="replace").read()
    except OSError:
        return refs
    for line in text.splitlines():
        line = line.split("'")[0]
        if "=" not in line:
            continue
        k, v = line.split("=", 1)
        k = k.strip().strip("{}").strip()
        v = v.strip().strip('"').strip()
        if not v or not PVI_TEX_KEYS.search(k):
            continue
        refs.append((k, v))
    return refs


LITERAL_RE = re.compile(r'"((?:[^"\\]|\\.)*)"')
ASSET_EXT = (".bmp", ".abm", ".str", ".scr", ".ssf", ".wav", ".spv", ".pvi")


def code_literals(dirs):
    """Every asset path a C source spells out (`SR("system\\...")` or a
    plain literal, printf patterns included): the C screens' own drawers,
    where no role manifest was generated. Returns {pattern: [file]}."""
    found = defaultdict(list)
    for d in dirs:
        if not os.path.isdir(d):
            continue
        for f in sorted(os.listdir(d)):
            if not f.endswith((".c", ".h")):
                continue
            src = open(os.path.join(d, f), encoding="utf-8", errors="replace").read()
            for m in LITERAL_RE.finditer(src):
                lit = m.group(1).replace("\\\\", "\\")
                low = lit.lower()
                if not low.endswith(ASSET_EXT) or "system" not in low:
                    continue
                found[lit].append(os.path.join(d, f))
    return found


def ini_sections(path):
    """[section] -> {key: value}, the port's INI dialect (`;` comments)."""
    secs, cur = {}, None
    try:
        lines = open(path, encoding="utf-8", errors="replace").read().splitlines()
    except OSError:
        return secs
    for line in lines:
        line = line.split(";")[0].strip()
        if not line:
            continue
        if line.startswith("[") and line.endswith("]"):
            cur = line[1:-1].strip()
            secs.setdefault(cur, {})
        elif "=" in line and cur is not None:
            k, v = line.split("=", 1)
            secs[cur].setdefault(k.strip().lower(), v.strip())
    return secs


def classify(rel, st, ctx):
    """(class, decision, why). Order matters: the cheap exclusions first."""
    parts = rel.split("/")
    top = parts[1] if len(parts) > 2 else ""
    stem = os.path.splitext(parts[-1])[0]
    w, h = st["w"], st["h"]
    bl = ctx["blends"].get(rel, set())
    if top in PER_SONG:
        return "per-song", "keep", "song content, not the theme's"
    if MASK_RE.search(stem) or "mask" in parts[-2:-1]:
        return "mask", "keep", "alpha twin, drawn at DESTCOLOR"
    if bl and bl <= MASK_BLENDS:
        return "mask", "keep", "every clip multiplies the destination with it (%s)" % sorted(bl)
    if st["colours"] <= 2 and st["cover"] >= 0.98:
        return "solid", "keep", "a fill of %d colour(s)" % st["colours"]
    if max(w, h) <= 16:
        return "tiny", "keep", "%dx%d" % (w, h)
    if rel in ctx["native"]:
        return "native-text", "font", "text manifest renders its words"
    m = NUM_RE.match(stem)
    if m and ctx["runs"].get((os.path.dirname(rel), m.group(1).lower()), 0) >= 8:
        return "flipbook", "keep", "%d frames of %s" % (ctx["runs"][(os.path.dirname(rel), m.group(1).lower())], m.group(1))
    if GLOW_RE.search(stem) and ctx["exists"](os.path.dirname(rel) + "/" + GLOW_RE.sub("", stem) + ".abm"):
        return "glow", "derive", "twin of " + GLOW_RE.sub("", stem)
    if rel in ctx["fonts"]:
        return "digit-font", "derive", "a glyph run a skin names"
    if m and ctx["runs"].get((os.path.dirname(rel), m.group(1).lower()), 0) >= 10 and max(w, h) <= 64:
        return "digit-font", "derive", "a run of %d glyph tiles" % ctx["runs"][(os.path.dirname(rel), m.group(1).lower())]
    if rel in ctx["skin"] or top in ctx["mode_tops"]:
        return "play-skin", "remap", "panel art of " + top
    if st["cover"] >= 0.9 and max(w, h) >= 256:
        return "backdrop", "generate", "%.0f%% opaque, %dx%d" % (st["cover"] * 100, w, h)
    if max(w, h) <= 64:
        return "icon", "generate", "%dx%d, %.0f%% opaque" % (w, h, st["cover"] * 100)
    return "plate", "generate", "%dx%d, %.0f%% opaque" % (w, h, st["cover"] * 100)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--root", required=True)
    ap.add_argument("--asset", default="build/ez2asset")
    ap.add_argument("--screens", default="screens")
    ap.add_argument("--text", default="text")
    ap.add_argument("--code", nargs="*", default=["tools/ez2play", "scene", "platform/common"],
                    help="C source folders whose asset literals count as drawers")
    ap.add_argument("--out", default="build/theme/census.json")
    ap.add_argument("--csv", default=None)
    a = ap.parse_args()

    t0 = time.time()
    root = os.path.abspath(a.root)
    tree = Tree(root)
    outdir = os.path.dirname(os.path.abspath(a.out))
    os.makedirs(outdir, exist_ok=True)

    abms = sorted(n for n in tree.files if n.endswith(".abm"))
    strs = sorted(n for n in tree.files if n.endswith(".str"))
    pvis = sorted(n for n in tree.files if n.endswith(".pvi"))
    sounds = sorted(n for n in tree.files if n.endswith((".ssf", ".wav")))
    movies = sorted(n for n in tree.files if n.endswith(".spv"))
    print("tree: %d textures, %d clips, %d skins, %d sounds, %d movies" %
          (len(abms), len(strs), len(pvis), len(sounds), len(movies)), file=sys.stderr)

    rows, clip_refs, clipinfo, bad = run_stats(a.asset, root,
                                               [tree.files[n] for n in abms + strs], outdir)
    print("stats: %d textures, %d clips, %d unreadable in %.0fs" %
          (len(rows), len(clipinfo), len(bad), time.time() - t0), file=sys.stderr)

    # who draws what
    drawn_by = defaultdict(lambda: dict(clips=[], skins=[], roles=[], text=[], code=[], twin=[]))
    blends = defaultdict(set)     # texture -> {(src, dst)} across the clips drawing it
    for clip, refs in clip_refs.items():
        base = os.path.dirname(clip)
        for layer, ref, sb, db in refs:
            hit = tree.resolve(base, ref)
            if hit:
                drawn_by[hit]["clips"].append(clip)
                blends[hit].add((sb, db))
    skin_tex, fonts = set(), set()
    for pvi in pvis:
        base = os.path.dirname(pvi)
        for k, v in pvi_refs(os.path.join(root, tree.files[pvi])):
            if v.lower().endswith(".bmp"):
                hits = [tree.resolve(base, v)]
            else:
                hits = tree.series(base, v)
                if k.lower() in ("font", "fonttexture"):
                    fonts.update(h for h in hits if h)
            for hit in hits:
                if hit:
                    drawn_by[hit]["skins"].append(pvi)
                    skin_tex.add(hit)
    mode_tops = {p.split("/")[1] for p in pvis if p.count("/") >= 2}

    roles = {}
    if os.path.isdir(a.screens):
        for f in sorted(os.listdir(a.screens)):
            if not f.endswith(".ini"):
                continue
            screen = f[:-4]
            secs = ini_sections(os.path.join(a.screens, f))
            for sec, kv in secs.items():
                kind, _, name = sec.partition(".")
                if kind not in ("clip", "texture", "sound", "movie"):
                    continue
                path = kv.get("path")
                if not path and "." in name:
                    parent, _, leaf = name.rpartition(".")
                    ppath = secs.get(kind + "." + parent, {}).get("path", "")
                    if "%s" in ppath:
                        path = ppath.replace("%s", leaf)   # [texture.plate.stco_7k] under [texture.plate]
                if not path and ("/" in name or "\\" in name or "." in name):
                    path = name          # the generated manifests key roles by path
                if not path:
                    continue
                pat = norm(path)
                if "%" in pat:
                    rx = pattern_re(pat)
                    hits = [n for n in tree.files if rx.match(n)]
                else:
                    hits = [pat] if pat in tree.files else []
                roles.setdefault(screen, []).append(dict(role=sec, path=path, hits=len(hits)))
                for hit in hits:
                    drawn_by[hit]["roles"].append(screen + ":" + sec)

    code_hits = 0
    for lit, files in code_literals(a.code).items():
        pat = norm(lit)
        if "%" in pat:
            rx = pattern_re(pat)
            hits = [n for n in tree.files if rx.match(n)]
        else:
            hits = [pat] if pat in tree.files else []
        code_hits += bool(hits)
        for hit in hits:
            for f in sorted(set(files)):
                drawn_by[hit]["code"].append(os.path.basename(f))
    print("code: %d literal paths match files in the tree" % code_hits, file=sys.stderr)

    native = set()
    if os.path.isdir(a.text):
        for f in sorted(os.listdir(a.text)):
            if f.startswith("manifest") and f.endswith(".ini"):
                for sec, kv in ini_sections(os.path.join(a.text, f)).items():
                    if sec.lower().startswith("system"):
                        n = norm(sec)
                        native.add(n)
                        drawn_by[n]["text"].append(f)
                        if kv.get("mask"):
                            drawn_by[norm(kv["mask"])]["text"].append(f)

    # numbered runs per folder, and byte-identical twins
    runs = Counter()
    for n in abms:
        m = NUM_RE.match(os.path.splitext(os.path.basename(n))[0])
        if m:
            runs[(os.path.dirname(n), m.group(1).lower())] += 1
    seen_hash, dup_of = {}, {}
    for n in abms:
        hsh = hashlib.md5(open(os.path.join(root, tree.files[n]), "rb").read()).hexdigest()
        if hsh in seen_hash:
            dup_of[n] = seen_hash[hsh]
        else:
            seen_hash[hsh] = n

    # a state twin (_black, _on, _off, _cur, _over, _sel) of a drawn texture is
    # drawn by the same code through a suffix the pattern scan cannot see
    STATE_RE = re.compile(r"_(black|on|off|cur|over|sel|selected|down|up|dark|light)$", re.I)
    for n in abms:
        if n in drawn_by:
            continue
        stem, ext = os.path.splitext(n)
        m = STATE_RE.search(stem)
        if m:
            sib = stem[:m.start()] + ext
            if sib in drawn_by:
                drawn_by[n]["twin"].append(sib)

    ctx = dict(native=native, runs=runs, exists=lambda p: p in tree.files,
               fonts=fonts, skin=skin_tex, mode_tops=mode_tops, blends=blends)
    textures = {}
    for n in abms:
        st = rows.get(n)
        if not st:
            continue
        cls, dec, why = classify(n, st, ctx)
        d = dict(st)
        d.update({"class": cls, "decision": dec, "why": why, "file": tree.files[n]})
        db = drawn_by.get(n)
        if db:
            d["drawn_by"] = {k: sorted(set(v)) for k, v in db.items() if v}
        elif dec != "keep":
            d["orphan"] = True      # no clip, skin, role or text names it: work it last
        if n in blends:
            d["blends"] = sorted(blends[n])
            if blends[n] <= ADDITIVE_BLENDS:
                d["additive"] = True   # black is transparent; alpha is ignored
        if WORDS_RE.search(os.path.splitext(os.path.basename(n))[0]) or n in native:
            d["words"] = True          # probably lettering: never restyle the words away
        if n in dup_of:
            d["dup_of"] = dup_of[n]
        textures[n] = d

    # the report
    by_class, by_class_u, by_top = Counter(), Counter(), defaultdict(Counter)
    for n, d in textures.items():
        by_class[d["class"]] += 1
        if "dup_of" not in d:
            by_class_u[d["class"]] += 1
            by_top[n.split("/")[1] if n.count("/") > 1 else "(root)"][d["decision"]] += 1
    print("\n%-12s %-9s %7s %7s" % ("class", "decision", "all", "unique"))
    for cls, cnt in by_class.most_common():
        dec = next(d["decision"] for d in textures.values() if d["class"] == cls)
        print("%-12s %-9s %7d %7d" % (cls, dec, cnt, by_class_u[cls]))
    def count(dec, orphan):
        return sum(1 for d in textures.values()
                   if d["decision"] in dec and "dup_of" not in d and bool(d.get("orphan")) == orphan)
    print("\nDIFF BUDGET: %d unique textures to generate (+%d nobody is known to draw), "
          "%d to derive/remap/refont (+%d), of %d (%d unique)" %
          (count(("generate",), False), count(("generate",), True),
           count(("derive", "remap", "font"), False), count(("derive", "remap", "font"), True),
           len(textures), len(textures) - len(dup_of)))
    print("additive (black = transparent): %d; lettering by name: %d" %
          (sum(1 for d in textures.values() if d.get("additive")), sum(1 for d in textures.values() if d.get("words"))))
    print("\n%-18s %8s %8s %8s %8s %8s" % ("folder (unique)", "generate", "derive", "remap", "font", "keep"))
    for top, c in sorted(by_top.items(), key=lambda kv: -(kv[1]["generate"] + kv[1]["derive"] + kv[1]["remap"] + kv[1]["font"]))[:30]:
        print("%-18s %8d %8d %8d %8d %8d" % (top, c["generate"], c["derive"], c["remap"], c["font"], c["keep"]))
    unmatched = [(s, r["path"]) for s, rs in roles.items() for r in rs if r["hits"] == 0]
    if unmatched:
        print("\n%d roles match no file in the tree:" % len(unmatched))
        for s, p in unmatched[:20]:
            print("  %-12s %s" % (s, p))

    out = dict(root=root, written=time.strftime("%Y-%m-%d %H:%M"),
               counts=dict(textures=len(textures), unique=len(textures) - len(dup_of),
                           by_class=dict(by_class), by_class_unique=dict(by_class_u)),
               textures=textures,
               clips={c: dict(clipinfo[c], textures=sorted({tree.resolve(os.path.dirname(c), r[1]) or r[1] for r in refs}))
                      for c, refs in clip_refs.items()},
               skins=pvis, sounds=sounds, movies=movies, roles=roles, unreadable=bad)
    with open(a.out, "w") as f:
        json.dump(out, f, indent=1, sort_keys=True)
    print("\nwrote %s (%.0fs)" % (a.out, time.time() - t0), file=sys.stderr)
    if a.csv:
        with open(a.csv, "w") as f:
            f.write("path\tclass\tdecision\tw\th\tcover\tcolours\tluma\tsat\tflags\tdup_of\tdrawn_by\twhy\n")
            for n, d in sorted(textures.items()):
                flags = ",".join(k for k in ("orphan", "additive", "words") if d.get(k))
                f.write("\t".join(str(x) for x in (n, d["class"], d["decision"], d["w"], d["h"], d["cover"], d["colours"],
                                                   d["luma"], d["sat"], flags, d.get("dup_of", ""),
                                                   ";".join(sorted(sum(d.get("drawn_by", {}).values(), []))), d["why"])) + "\n")


if __name__ == "__main__":
    main()

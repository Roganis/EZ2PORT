#!/usr/bin/env python3
"""cjkfont.py NotoSansCJK-Bold.ttc OUT.ttc: the font the port ships for Japanese, Korean
and Chinese, cut from Noto Sans CJK (needs fonttools).

Kept: the first four faces (Japanese, Korean, Simplified and Traditional Chinese, which the
languages pick by number), with every character but the rare ideographs no old character
set of the four has, and the kerning. Gone: the vertical forms, the layout features and
the hints, which stb_truetype does not read. Outlines and measures are the font's own."""
import sys
from fontTools.subset import Options, Subsetter
from fontTools.ttLib import TTCollection

FACES = 4


def known(c, codecs=("euc_jis_2004", "cp949", "gbk", "big5")):
    for k in codecs:
        try:
            chr(c).encode(k)
            return True
        except UnicodeEncodeError:
            pass
    return False


def main(src, out):
    c = TTCollection(src)
    c.fonts = c.fonts[:FACES]
    maps = [f.getBestCmap() for f in c.fonts]
    chars = [u for u in maps[0] if not (0x3400 <= u < 0x4dc0 or u >= 0x20000) or known(u)]
    glyphs = {m[u] for m in maps for u in chars if u in m}
    o = Options()
    o.hinting = False
    o.layout_features = ["kern"]
    o.drop_tables += ["vhea", "vmtx", "VORG", "BASE", "DSIG", "GDEF"]
    o.name_IDs = ["*"]
    o.name_languages = [0x409]
    o.notdef_outline = True
    o.glyph_names = False
    o.desubroutinize = False
    for f in c.fonts:
        s = Subsetter(o)
        s.populate(unicodes=chars, glyphs=glyphs)
        s.subset(f)
        f.recalcTimestamp = False
    assert len({f["maxp"].numGlyphs for f in c.fonts}) == 1
    c.save(out, shareTables=True)
    print(out, len(chars), "characters", c.fonts[0]["maxp"].numGlyphs, "glyphs")


if __name__ == "__main__":
    main(*sys.argv[1:3])

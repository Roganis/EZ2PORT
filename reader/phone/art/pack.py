"""pack.py IN OUT: build.py's pictures as the app has them (WebP), the lights given their glow.

SPDX-License-Identifier: GPL-3.0-or-later. Part of EZ2PORT. See ../../../LICENSE."""
import os, sys
from PIL import Image, ImageChops, ImageFilter

src, out = sys.argv[1:3]
at = lambda n: Image.open(os.path.join(src, n))
save = lambda im, n, q: im.save(os.path.join(out, n), "WEBP", quality=q, method=6)

c = at("city.png").convert("RGB")
glow = c.point(lambda v: max(0, v - 60))
for r, k in ((4, .55), (14, .5), (46, .6)):
    c = ImageChops.screen(c, glow.filter(ImageFilter.GaussianBlur(r)).point(lambda v: int(v * k)))
save(c, "city.webp", 72)
for n in ("deck", "arm"):
    im = at(n + ".png")
    b = im.filter(ImageFilter.GaussianBlur(7))
    under = Image.merge("RGBA", (*b.split()[:3], b.split()[3].point(lambda v: int(v * .55))))
    save(Image.alpha_composite(under, im), n + ".webp", 84)
t = 0
while os.path.exists(os.path.join(src, "gem%02d_00.png" % t)):
    f = [at("gem%02d_%02d.png" % (t, i)) for i in range(20)]
    sheet = Image.new("RGBA", (160 * len(f), 160))
    for i, im in enumerate(f):
        sheet.paste(im, (160 * i, 0))
    save(sheet, "gem%d.webp" % t, 80)
    t += 1

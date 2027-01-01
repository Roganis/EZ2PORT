/* TrueType text - see ttf.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "ttf.h"
#include "file.h"
#include "thread.h"

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include <stb_truetype.h>   /* third_party/, a SYSTEM include in CMakeLists.txt */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char g_dir[1024];

void ez2_ttf_set_dir(const char *dir)
{
    if (dir && dir[0])
        snprintf(g_dir, sizeof g_dir, "%s", dir);
    else
        g_dir[0] = 0;
}

int ez2_ttf_find(char *out, size_t n)
{
    static const char *const own[] = {
        "%s/fonts/Roboto-Bold.ttf",
        "%s/../third_party/fonts/Roboto-Bold.ttf",
        "%s/third_party/fonts/Roboto-Bold.ttf",
    };
    static const char *const cands[] = {
        "/usr/share/fonts/TTF/Roboto-Bold.ttf",
        "/usr/share/fonts/roboto/Roboto-Bold.ttf",
        "/usr/share/fonts/truetype/roboto/unhinted/Roboto-Bold.ttf",
        "/usr/share/fonts/truetype/roboto/hinted/Roboto-Bold.ttf",
        "/usr/share/fonts/TTF/OpenSans-Bold.ttf",
        "/usr/share/fonts/truetype/open-sans/OpenSans-Bold.ttf",
        "/usr/share/fonts/liberation/LiberationSans-Bold.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
        "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/dejavu/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
        "C:\\Windows\\Fonts\\arialbd.ttf",
        "C:\\Windows\\Fonts\\segoeuib.ttf",
    };
    const char *env = getenv("EZ2_TITLE_FONT");
    size_t i;
    FILE *f;

    if (env && env[0] && (f = fopen(env, "rb")) != 0) {
        fclose(f);
        snprintf(out, n, "%s", env);
        return 1;
    }
    if (g_dir[0])
        for (i = 0; i < sizeof own / sizeof own[0]; i++) {
            char p[2048];
            snprintf(p, sizeof p, own[i], g_dir);
            f = fopen(p, "rb");
            if (f) {
                fclose(f);
                snprintf(out, n, "%s", p);
                return 1;
            }
        }
    for (i = 0; i < sizeof cands / sizeof cands[0]; i++) {
        f = fopen(cands[i], "rb");
        if (f) {
            fclose(f);
            snprintf(out, n, "%s", cands[i]);
            return 1;
        }
    }
    return 0;
}

int ez2_ttf_find_light(char *out, size_t n)
{
    static const char *const own[] = {
        "%s/fonts/FiraSans-Light.ttf",
        "%s/../third_party/fonts/FiraSans-Light.ttf",
        "%s/third_party/fonts/FiraSans-Light.ttf",
    };
    static const char *const cands[] = {
        "/usr/share/fonts/TTF/FiraSans-Light.ttf",
        "/usr/share/fonts/truetype/fira/FiraSans-Light.ttf",
        "/usr/share/fonts/TTF/OpenSans-Light.ttf",
        "/usr/share/fonts/truetype/open-sans/OpenSans-Light.ttf",
        "/usr/share/fonts/TTF/DejaVuSans-ExtraLight.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-ExtraLight.ttf",
        "C:\\Windows\\Fonts\\segoeuil.ttf",
    };
    const char *env = getenv("EZ2_LABEL_FONT");
    size_t i;
    FILE *f;

    if (env && env[0] && (f = fopen(env, "rb")) != 0) {
        fclose(f);
        snprintf(out, n, "%s", env);
        return 1;
    }
    if (g_dir[0])
        for (i = 0; i < sizeof own / sizeof own[0]; i++) {
            char p[2048];
            snprintf(p, sizeof p, own[i], g_dir);
            f = fopen(p, "rb");
            if (f) { fclose(f); snprintf(out, n, "%s", p); return 1; }
        }
    for (i = 0; i < sizeof cands / sizeof cands[0]; i++) {
        f = fopen(cands[i], "rb");
        if (f) { fclose(f); snprintf(out, n, "%s", cands[i]); return 1; }
    }
    return ez2_ttf_find(out, n);
}

/* One of the port's fonts: beside the program, or in the source tree. */
static int own_font(const char *name, char *out, size_t n)
{
    static const char *const at[] = { "%s/fonts/%s", "%s/../third_party/fonts/%s", "%s/third_party/fonts/%s" };
    size_t i;

    for (i = 0; g_dir[0] && i < sizeof at / sizeof at[0]; i++) {
        FILE *f;

        snprintf(out, n, at[i], g_dir, name);
        if ((f = fopen(out, "rb")) != 0) {
            fclose(f);
            return 1;
        }
    }
    return 0;
}

int ez2_ttf_find_cjk(char *out, size_t n, int bold)
{
    static const char *const regular[] = {
        "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/noto-cjk/NotoSansCJK-Medium.ttc",
        "/usr/share/fonts/OTF/NotoSansKR-Regular.otf",
        "/usr/share/fonts/TTF/NotoSansKR-Regular.ttf",
        "/usr/share/fonts/truetype/nanum/NanumGothic.ttf",
        "/usr/share/fonts/TTF/NanumGothic.ttf",
        "/usr/share/fonts/nanum/NanumGothic.ttf",
        "C:\\Windows\\Fonts\\malgun.ttf",
        "/System/Library/Fonts/AppleSDGothicNeo.ttc",
    };
    static const char *const bolds[] = {
        "/usr/share/fonts/noto-cjk/NotoSansCJK-Bold.ttc",
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc",
        "/usr/share/fonts/OTF/NotoSansKR-Bold.otf",
        "/usr/share/fonts/TTF/NotoSansKR-Bold.ttf",
        "/usr/share/fonts/truetype/nanum/NanumGothicBold.ttf",
        "/usr/share/fonts/TTF/NanumGothicBold.ttf",
        "/usr/share/fonts/nanum/NanumGothicBold.ttf",
        "C:\\Windows\\Fonts\\malgunbd.ttf",
    };
    const char *env = getenv(bold ? "EZ2_CJK_FONT_BOLD" : "EZ2_CJK_FONT");
    size_t i;
    FILE *f;

    if (env && env[0] && (f = fopen(env, "rb")) != 0) {
        fclose(f);
        snprintf(out, n, "%s", env);
        return 1;
    }
    if (g_dir[0]) {
        char p[2048];

        snprintf(p, sizeof p, bold ? "%s/fonts/cjk-bold.ttf" : "%s/fonts/cjk.ttf", g_dir);   /* somebody's own choice */
        f = fopen(p, "rb");
        if (f) { fclose(f); snprintf(out, n, "%s", p); return 1; }
        if (own_font(bold ? "NotoSansCJK-Bold.ttc" : "NotoSansCJK-Regular.ttc", p, sizeof p)) {
            snprintf(out, n, "%s", p);
            return 1;
        }
    }
    if (bold)
        for (i = 0; i < sizeof bolds / sizeof bolds[0]; i++) {
            f = fopen(bolds[i], "rb");
            if (f) { fclose(f); snprintf(out, n, "%s", bolds[i]); return 1; }
        }
    for (i = 0; i < sizeof regular / sizeof regular[0]; i++) {
        f = fopen(regular[i], "rb");
        if (f) { fclose(f); snprintf(out, n, "%s", regular[i]); return 1; }
    }
    return bold ? ez2_ttf_find(out, n) : ez2_ttf_find_light(out, n);
}

static int utf8_next(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    int cp, extra;

    if (*p == 0)
        return 0;
    if (*p < 0x80) { cp = *p; extra = 0; }
    else if ((*p & 0xe0) == 0xc0) { cp = *p & 0x1f; extra = 1; }
    else if ((*p & 0xf0) == 0xe0) { cp = *p & 0x0f; extra = 2; }
    else if ((*p & 0xf8) == 0xf0) { cp = *p & 0x07; extra = 3; }
    else { *s = (const char *)p + 1; return '?'; }
    p++;
    while (extra-- > 0) {
        if ((*p & 0xc0) != 0x80) { *s = (const char *)p; return '?'; }
        cp = (cp << 6) | (*p & 0x3f);
        p++;
    }
    *s = (const char *)p;
    return cp;
}

int ez2_ttf_render(const char *font_path, const char *text,
                   unsigned char *rgb, int w, int h,
                   int right_x, int baseline_y, float cap_px)
{
    return ez2_ttf_render_at(font_path, text, rgb, w, h, right_x, baseline_y, cap_px, 0);
}

int ez2_ttf_render_at(const char *font_path, const char *text,
                      unsigned char *rgb, int w, int h,
                      int right_x, int baseline_y, float cap_px, int align)
{
    return ez2_ttf_render_box(font_path, text, rgb, w, h, right_x, baseline_y, cap_px, align, 0);
}

/* THE FONT'S BYTES, KEPT. Every render read its face from disk - and the
 * CJK face is a 20 MB collection, so a Korean song title cost 16 ms where
 * a Latin one cost 2, and a select page with a few of them hitched on
 * every category switch (the owner, 2026-09-05). A handful of faces stay
 * resident once read; the port renders from at most four. */
#define EZ2_TTF_CACHE 12     /* two of them and a few of the fallbacks', for the threads that draw */
static struct {
    char           path[1024];
    unsigned char *data;
    size_t         n;
    int            busy;                /* renders reading it now: not to go */
    unsigned       used;
} g_fonts[EZ2_TTF_CACHE];
static unsigned  g_font_clock;
/* The slots are shared with the texture prefetch's thread. The lock covers
 * the look-up and the read of a new face, never a render: a face's bytes do
 * not change, and `busy` keeps them from being freed under one. */
static ez2_mutex g_font_lock;

void ez2_ttf_threads(void)
{
    if (!g_font_lock.h)
        ez2_mutex_init(&g_font_lock);
}

static void fonts_lock(int on)
{
    if (!g_font_lock.h)
        return;
    if (on) ez2_mutex_lock(&g_font_lock);
    else    ez2_mutex_unlock(&g_font_lock);
}

/* The slot holding `path`'s bytes, marked busy until font_done; -1. */
static int font_take(const char *path)
{
    int i, slot = -1;

    fonts_lock(1);
    for (i = 0; i < EZ2_TTF_CACHE; i++)
        if (g_fonts[i].data && strcmp(g_fonts[i].path, path) == 0) {
            slot = i;
            break;
        }
    if (slot < 0) {
        size_t n = 0;
        unsigned char *d = ez2_file_read(path, &n);

        for (i = 0; d && i < EZ2_TTF_CACHE; i++) {
            if (!g_fonts[i].data) { slot = i; break; }
            if (!g_fonts[i].busy &&
                (slot < 0 || g_fonts[i].used < g_fonts[slot].used))
                slot = i;
        }
        if (slot >= 0) {
            free(g_fonts[slot].data);
            snprintf(g_fonts[slot].path, sizeof g_fonts[slot].path, "%s", path);
            g_fonts[slot].data = d;
            g_fonts[slot].n = n;
        } else {
            free(d);
        }
    }
    if (slot >= 0) {
        g_fonts[slot].busy++;
        g_fonts[slot].used = ++g_font_clock;
    }
    fonts_lock(0);
    return slot;
}

static void font_done(int slot)
{
    fonts_lock(1);
    g_fonts[slot].busy--;
    fonts_lock(0);
}

void ez2_ttf_warm(const char *font_path)
{
    char buf[1024];
    const char *hash;
    int slot;

    if (!font_path || !font_path[0])
        return;
    hash = strrchr(font_path, '#');
    if (hash && hash[1] >= '0' && hash[1] <= '9' && (size_t)(hash - font_path) < sizeof buf) {
        memcpy(buf, font_path, (size_t)(hash - font_path));
        buf[hash - font_path] = 0;
        font_path = buf;
    }
    if ((slot = font_take(font_path)) >= 0)
        font_done(slot);
}

/* The scale that makes a capital `cap_px` tall. */
static float cap_scale(const stbtt_fontinfo *font, float cap_px)
{
    int x0, y0, x1, y1;

    if (!stbtt_GetCodepointBox(font, 'H', &x0, &y0, &x1, &y1) || y1 <= y0) {
        int asc, desc, gap;
        stbtt_GetFontVMetrics(font, &asc, &desc, &gap);
        y0 = 0; y1 = (int)(asc * 0.72f);
    }
    return cap_px / (float)(y1 - y0);
}

/* The slot of a face, as font_take; `file.ttc#2` is the third face of a
 * collection - Noto Sans CJK keeps its Japanese, Korean, Simplified and
 * Traditional forms as faces 0..4. */
static int face_take(const char *font_path, int *index)
{
    char path[1024];
    const char *hash = strrchr(font_path, '#');

    *index = 0;
    if (hash && hash[1] >= '0' && hash[1] <= '9' && (size_t)(hash - font_path) < sizeof path) {
        memcpy(path, font_path, (size_t)(hash - font_path));
        path[hash - font_path] = 0;
        *index = atoi(hash + 1);
        font_path = path;
    }
    return font_take(font_path);
}

static int face_open(stbtt_fontinfo *font, const unsigned char *data, int index)
{
    if (index < 0 || index >= stbtt_GetNumberOfFonts(data))
        index = 0;
    return stbtt_InitFont(font, data, stbtt_GetFontOffsetForIndex(data, index));
}

/* WHAT A FONT LACKS, FROM ANOTHER, where it would draw a box. The port's own are asked first,
 * so that a name looks the same on every system (the owner, 2027-01-01), then those a system
 * comes with. A name in Chinese, Japanese or Korean is set whole in the first that has all of
 * it, so that its characters match; else each comes from the first that has it. */
static const char *const kOther[] = {
    "NotoSansCJK-Bold.ttc",                   /* the port's: no folder */
    "DejaVuSans-Bold.ttf",
    "C:\\Windows\\Fonts\\YuGothB.ttc",        /* Japanese */
    "C:\\Windows\\Fonts\\YuGothR.ttc",
    "C:\\Windows\\Fonts\\meiryob.ttc",
    "C:\\Windows\\Fonts\\msgothic.ttc",
    "C:\\Windows\\Fonts\\msyhbd.ttc",         /* Chinese */
    "C:\\Windows\\Fonts\\msyh.ttc",
    "C:\\Windows\\Fonts\\simsun.ttc",
    "C:\\Windows\\Fonts\\malgunbd.ttf",       /* Korean */
    "C:\\Windows\\Fonts\\gulim.ttc",
    "C:\\Windows\\Fonts\\seguisym.ttf",       /* signs */
    "C:\\Windows\\Fonts\\segoeuib.ttf",
    "C:\\Windows\\Fonts\\arialuni.ttf",
    "/usr/share/fonts/noto-cjk/NotoSansCJK-Bold.ttc",
    "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc",
    "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
    "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
    "/usr/share/fonts/OTF/ipaexg.ttf",
    "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
    "/usr/share/fonts/dejavu/DejaVuSans-Bold.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
    "/usr/share/fonts/noto/NotoSansSymbols2-Regular.ttf",
    "/usr/share/fonts/noto/NotoSansMath-Regular.ttf",
};
#define OTHERS ((int)(sizeof kOther / sizeof kOther[0]))
#define ALTS   4
#define NOBODY 64
static char g_other_gone[OTHERS];       /* not on this machine */
static int  g_nobody[NOBODY], g_nobodies;       /* characters no font here has */

typedef struct { stbtt_fontinfo f; int slot; float scale; } Face;
typedef struct { Face face[1 + ALTS]; int n; } Faces;   /* the first is the text's own */

/* Seen by nobody, whatever a font says: joiners, marks of direction, variation selectors. */
static int unseen(int cp)
{
    return (cp >= 0x200b && cp <= 0x200f) || (cp >= 0x202a && cp <= 0x202e) || cp == 0x2060 ||
           (cp >= 0xfe00 && cp <= 0xfe0f) || cp == 0xfeff;
}

static Face *face_of(Faces *fs, int cp)
{
    int i;

    for (i = 0; i < fs->n; i++)
        if (stbtt_FindGlyphIndex(&fs->face[i].f, cp))
            return &fs->face[i];
    return 0;
}

static int nobody_has(int cp, int say)
{
    int i, is = 0;

    fonts_lock(1);
    for (i = 0; i < g_nobodies && !is; i++)
        is = g_nobody[i] == cp;
    if (say && !is && g_nobodies < NOBODY)
        g_nobody[g_nobodies++] = cp;
    fonts_lock(0);
    return is;
}

/* How many of `text` no face of `fs` has; `cjk`: of Chinese, Japanese or Korean among them. */
static int lacks(Faces *fs, const char *text, int *cjk)
{
    int n = 0, cp;

    while ((cp = utf8_next(&text)) != 0)
        if (cp >= 0x80 && !unseen(cp) && !face_of(fs, cp) && !nobody_has(cp, 0)) {
            n++;
            if (cjk && cp >= 0x2e80 && cp < 0x30000)
                *cjk = 1;
        }
    return n;
}

static int other_open(int i, Face *f)
{
    char own[2048];
    const char *path = kOther[i];

    if (g_other_gone[i])
        return 0;
    if (!strchr(path, '/') && !strchr(path, '\\')) {
        if (!own_font(path, own, sizeof own))
            return 0;
        path = own;
    }
    if ((f->slot = font_take(path)) < 0) {
        FILE *there = fopen(path, "rb");

        if (there) fclose(there);       /* every slot is in use just now */
        else       g_other_gone[i] = 1;
        return 0;
    }
    if (face_open(&f->f, g_fonts[f->slot].data, 0))
        return 1;
    font_done(f->slot);
    g_other_gone[i] = 1;
    return 0;
}

static void faces_close(Faces *fs)
{
    while (fs->n > 0)
        font_done(fs->face[--fs->n].slot);
}

static int faces_open(Faces *fs, const char *font_path, const char *text, float cap_px)
{
    int index, i, left, cjk = 0, full = 0;

    fs->n = 0;
    if ((fs->face[0].slot = face_take(font_path, &index)) < 0)
        return 0;
    if (!face_open(&fs->face[0].f, g_fonts[fs->face[0].slot].data, index)) {
        font_done(fs->face[0].slot);
        return 0;
    }
    fs->n = 1;
    left = lacks(fs, text, &cjk);
    for (i = 0; left && cjk && i < OTHERS; i++) {
        Faces one;

        if (!other_open(i, &one.face[0]))
            continue;
        one.n = 1;
        if (!lacks(&one, text, 0)) {
            faces_close(fs);
            *fs = one;
            left = 0;
        } else {
            faces_close(&one);
        }
    }
    for (i = 0; left && i < OTHERS; i++) {
        int now;

        if (fs->n == 1 + ALTS) {
            full = 1;
            break;
        }
        if (!other_open(i, &fs->face[fs->n]))
            continue;
        fs->n++;
        now = lacks(fs, text, 0);
        if (now == left)
            font_done(fs->face[--fs->n].slot);
        left = now;
    }
    if (left && !full) {                /* asked once, not for every picture of the name */
        int cp;
        const char *s = text;

        while ((cp = utf8_next(&s)) != 0)
            if (cp >= 0x80 && !unseen(cp) && !face_of(fs, cp))
                nobody_has(cp, 1);
    }
    for (i = 0; i < fs->n; i++)
        fs->face[i].scale = cap_scale(&fs->face[i].f, cap_px);
    return 1;
}

/* The next character to draw and its face, 0 at the end: a question mark for what no
 * font has, which says more than a box. */
static int glyph_next(Faces *fs, const char **s, Face **f)
{
    int cp;

    do
        cp = utf8_next(s);
    while (cp && unseen(cp));
    *f = cp ? face_of(fs, cp) : 0;
    if (cp && !*f) {
        *f = &fs->face[0];
        if (cp >= 0x80)
            cp = '?';
    }
    return cp;
}

static float text_width(Faces *fs, const char *text)
{
    float width = 0.0f;
    Face *f, *last = 0;
    int cp, prev = 0;

    while ((cp = glyph_next(fs, &text, &f)) != 0) {
        int adv, lsb;

        stbtt_GetCodepointHMetrics(&f->f, cp, &adv, &lsb);
        if (prev && f == last)
            width += stbtt_GetCodepointKernAdvance(&f->f, prev, cp) * f->scale;
        width += adv * f->scale;
        prev = cp;
        last = f;
    }
    return width;
}

int ez2_ttf_missing(const char *font_path, const char *text)
{
    Faces fs;
    int n = 0, cp;

    if (!font_path || !text || !faces_open(&fs, font_path, text, 16.0f))
        return -1;
    while ((cp = utf8_next(&text)) != 0)
        n += !unseen(cp) && !face_of(&fs, cp);
    faces_close(&fs);
    return n;
}

float ez2_ttf_width(const char *font_path, const char *text, float cap_px)
{
    Faces fs;
    float w;

    if (!font_path || !text || !faces_open(&fs, font_path, text, cap_px))
        return 0.0f;
    w = text_width(&fs, text);
    faces_close(&fs);
    return w;
}

int ez2_ttf_render_box(const char *font_path, const char *text,
                       unsigned char *rgb, int w, int h,
                       int right_x, int baseline_y, float cap_px, int align,
                       int max_width)
{
    Faces fs;
    Face *f, *last = 0;
    float squeeze = 1.0f, squeeze_x, width, pen;
    int prev = 0, cp;
    const char *s;

    if (!font_path || !text || !rgb || w <= 0 || h <= 0)
        return 0;
    if (!faces_open(&fs, font_path, text, cap_px))
        return 0;

    /* measure, and squeeze a long title into the plate */
    width = text_width(&fs, text);
    squeeze_x = 1.0f;
    if (max_width > 0) {
        /* condense: the x scale alone shrinks, the capitals stay cap_px */
        if (width > max_width && width > 0)
            squeeze_x = max_width / width, width = (float)max_width;
    } else {
        float room = align == 0 ? right_x - 6 : align == 1 ? (float)w - 6 : (float)(w - right_x - 6);
        if (width > room && width > 0)
            squeeze = room / width, width = room;
        squeeze_x = squeeze;
    }
    pen = align == 0 ? right_x - width : align == 1 ? right_x - width / 2 : (float)right_x;
    for (s = text; (cp = glyph_next(&fs, &s, &f)) != 0; ) {
        const float scale = f->scale * squeeze, scale_x = f->scale * squeeze_x;
        int adv, lsb, gx0, gy0, gx1, gy1, gw, gh, gx, gy;
        unsigned char *bmp;
        float xshift;

        if (prev && f == last)
            pen += stbtt_GetCodepointKernAdvance(&f->f, prev, cp) * scale_x;
        stbtt_GetCodepointHMetrics(&f->f, cp, &adv, &lsb);
        xshift = pen - (float)(int)pen;
        stbtt_GetCodepointBitmapBoxSubpixel(&f->f, cp, scale_x, scale, xshift, 0, &gx0, &gy0, &gx1, &gy1);
        gw = gx1 - gx0; gh = gy1 - gy0;
        if (gw > 0 && gh > 0) {
            bmp = (unsigned char *)calloc((size_t)gw * gh, 1);
            if (bmp) {
                stbtt_MakeCodepointBitmapSubpixel(&f->f, bmp, gw, gh, gw, scale_x, scale, xshift, 0, cp);
                for (gy = 0; gy < gh; gy++)
                    for (gx = 0; gx < gw; gx++) {
                        int px = (int)pen + gx0 + gx, py = baseline_y + gy0 + gy;
                        unsigned char v = bmp[gy * gw + gx];
                        unsigned char *p;
                        if (px < 0 || px >= w || py < 0 || py >= h || v == 0)
                            continue;
                        p = rgb + ((size_t)py * w + px) * 3;
                        if (v > p[0]) p[0] = p[1] = p[2] = v;
                    }
                free(bmp);
            }
        }
        pen += adv * scale_x;
        prev = cp;
        last = f;
    }
    faces_close(&fs);
    return 1;
}

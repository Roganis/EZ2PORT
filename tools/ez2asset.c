/* ez2asset - inspect and convert EZ2AC assets.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 *   ez2asset info  FILE...            one line per file: kind, size, version
 *   ez2asset png   FILE OUT.png       decode a texture to PNG
 *   ez2asset sweep DIR                decode everything under DIR, report
 *   ez2asset to-json   FILE.str|.scr [OUT.json]   a clip or scene as text
 *   ez2asset from-json FILE.json OUT.str|.scr     and back (MODDING.md 2.1)
 *   ez2asset from-wav IN.wav OUT.ssf / to-wav IN.ssf OUT.wav   a theme's sounds
 *   ez2asset gameversion ROOT --exe EXE the data's GameVersion (a theme card's gate)
 *   ez2asset stats FILE... | @LIST     one TSV line per texture / clip texture,
 *                                      for tools/theme/census.py
 *
 * `sweep` is the bulk correctness test. The game ships 283 background folders,
 * 58 system trees and 487 sound folders; every asset in them is a test case
 * that costs nothing to run. A decoder that handles one file proves little,
 * one that handles two thousand proves the format.
 *
 * NOTHING THIS TOOL READS OR WRITES MAY BE COMMITTED. It operates on the
 * user's own game data; the outputs are that data in another wrapper.
 */
#include "../ez2/abm.h"
#include "../ez2/dds.h"
#include "../ez2/crypt.h"
#include "../ez2/keytable.h"
#include "../ez2/chart.h"
#include "../ez2/ezi.h"
#include "../ez2/ssf.h"
#include "../ez2/scr.h"
#include "../ez2/str.h"
#include "../ez2/clipjson.h"
#include "../ez2/file.h"
#include "../ez2/opini.h"
#include "../ez2/vfs.h"
#include "../ez2/textspec.h"
#include "../ez2/ttf.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>

static int opt_key = 1;     /* apply the border colour key when writing PNGs */
static int opt_key_white = 1; /* ...on white borders too (the inspection view);
                               * --key-black keys exactly as the game does */
static const char *g_exe;   /* --exe, for the formats that need decrypting */


static const char *ext_of(const char *path)
{
    const char *dot = 0, *p;
    for (p = path; *p; p++) {
        if (*p == '.') dot = p;
        else if (*p == '/' || *p == '\\') dot = 0;
    }
    return dot ? dot + 1 : "";
}

static int ext_is(const char *path, const char *want)
{
    const char *e = ext_of(path);
    size_t i;
    for (i = 0; e[i] && want[i]; i++) {
        int a = e[i], b = want[i];
        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (a != b) return 0;
    }
    return e[i] == 0 && want[i] == 0;
}

/* ---- info --------------------------------------------------------------- */

static int cmd_info(const char *path)
{
    size_t n = 0;
    unsigned char *d = ez2_file_read(path, &n);
    int w, h, bpp, ver, rc;

    if (!d) {
        printf("%-60s  cannot read\n", path);
        return 1;
    }

    if (ext_is(path, "str")) {
        ez2_str s;
        rc = ez2_str_parse(d, n, &s);
        if (rc == EZ2_STR_OK) {
            int i, keys = 0, texs = 0;
            for (i = 0; i < s.layer_count; i++) {
                keys += s.layers[i].key_count;
                texs += s.layers[i].texture_count;
            }
            printf("%-60s  str %-6s %d layers, %d textures, %d keys, "
                   "%d frames @%dfps\n", path, ez2_str_variant_name(s.variant),
                   s.layer_count, texs, keys, s.frame_count, s.fps);
            for (i = 0; i < s.layer_count && i < 4; i++)
                if (s.layers[i].texture_count)
                    printf("      layer %d: %s%s\n", i, s.layers[i].textures[0],
                           s.layers[i].texture_count > 1 ? " ..." : "");
            ez2_str_free(&s);
        } else {
            printf("%-60s  bad .str: %s\n", path, ez2_str_strerror(rc));
        }
        free(d);
        return rc == EZ2_STR_OK ? 0 : 1;
    }

    if (ext_is(path, "scr")) {
        ez2_scr s;
        rc = ez2_scr_parse(d, n, &s);
        if (rc == EZ2_SCR_OK) {
            int i, str = 0, bmp = 0, ctl = 0, secs = 0;
            unsigned last = 0;

            for (i = 0; i < s.count; i++) {
                str += EZ2_SCR_IS_STR(s.events[i].type);
                bmp += EZ2_SCR_IS_BMP(s.events[i].type);
                ctl += s.events[i].type == EZ2_SCR_CONTROL;
                if (s.events[i].tick > last)
                    last = s.events[i].tick;
            }
            for (i = 0; i < EZ2_SCR_SECTIONS; i++)
                secs += s.section_count[i] != 0;
            printf("%-60s  scr %s %d events (%d str, %d bmp, %d ctl) in %d "
                   "sections, last tick %u = %.1fs\n",
                   path, s.has_magic ? "SCR0  " : "legacy", s.count,
                   str, bmp, ctl, secs, last, last / 60.0);
            for (i = 0; i < s.count && i < 4; i++)
                printf("      sec %d  %8u  type %u  %s\n", s.events[i].section,
                       s.events[i].tick, s.events[i].type, s.events[i].name);
            ez2_scr_free(&s);
        } else {
            printf("%-60s  bad .scr: %s\n", path, ez2_scr_strerror(rc));
        }
        free(d);
        return rc == EZ2_SCR_OK ? 0 : 1;
    }

    if (ext_is(path, "ssf") || ext_is(path, "ezw")) {
        ez2_ssf s;
        rc = ez2_ssf_parse(d, n, &s);
        if (rc == EZ2_SSF_OK)
            printf("%-60s  ssf %d ch %d Hz %d-bit, %zu frames = %.3fs\n",
                   path, s.channels, s.sample_rate, s.bits,
                   ez2_ssf_frames(&s), ez2_ssf_seconds(&s));
        else
            printf("%-60s  bad .ssf: %s\n", path, ez2_ssf_strerror(rc));
        free(d);
        return rc == EZ2_SSF_OK ? 0 : 1;
    }

    if (ext_is(path, "ezi") && g_exe) {
        ez2_keytable k;
        char *plain = (char *)malloc(n + 1);
        ez2_ezi e;
        if (plain && ez2_keytable_from_exe(g_exe, EZ2_KEY_EZI, &k) == EZ2_KT_OK) {
            ez2_decrypt(d, n, (unsigned char *)plain, &k);
            plain[n] = 0;
            rc = ez2_ezi_parse(plain, n, &e);
            if (rc == EZ2_EZI_OK) {
                int i, two = 0, lo = 0x7fff, hi = -1;
                for (i = 0; i < e.count; i++) {
                    two += e.entries[i].has_name2;
                    if (e.entries[i].note < lo) lo = e.entries[i].note;
                    if (e.entries[i].note > hi) hi = e.entries[i].note;
                }
                printf("%-60s  ezi %d samples, notes %d..%d, %d two-name\n",
                       path, e.count, lo, hi, two);
                for (i = 0; i < e.count && i < 3; i++)
                    printf("      note %-4d mode %d  %s\n", e.entries[i].note,
                           e.entries[i].mode, e.entries[i].name);
                ez2_ezi_free(&e);
            } else {
                printf("%-60s  bad .ezi: %s\n", path, ez2_ezi_strerror(rc));
            }
        } else {
            rc = -1;
            printf("%-60s  cannot get the .ezi key table\n", path);
        }
        free(plain);
        free(d);
        return rc == EZ2_EZI_OK ? 0 : 1;
    }

    if (ext_is(path, "ez") && g_exe) {
        ez2_keytable k;
        unsigned char *plain = (unsigned char *)malloc(n ? n : 1);
        ez2_chart c;
        if (plain && ez2_keytable_from_exe(g_exe, EZ2_KEY_EZ, &k) == EZ2_KT_OK) {
            ez2_decrypt(d, n, plain, &k);
            rc = ez2_chart_parse(plain, n, &c);
            if (rc == EZ2_CHART_OK) {
                int t, notes = 0, used = 0;
                for (t = 0; t < c.track_count; t++) {
                    notes += c.tracks[t].note_count;
                    used  += c.tracks[t].note_count > 0;
                }
                printf("%-60s  ez v%d \"%s\" %.2f bpm, %u ticks/measure, "
                       "%d tracks (%d used), %d events\n", path, c.version,
                       c.name, c.bpm, c.ticks_per_measure, c.track_count,
                       used, notes);
                ez2_chart_free(&c);
            } else {
                printf("%-60s  bad chart: %s\n", path, ez2_chart_strerror(rc));
            }
        } else {
            rc = -1;
            printf("%-60s  cannot get the .ez key table\n", path);
        }
        free(plain);
        free(d);
        return rc == EZ2_CHART_OK ? 0 : 1;
    }

    rc = ez2_abm_probe(d, n, &w, &h, &bpp, &ver);
    if (rc == EZ2_ABM_OK)
        printf("%-60s  abm %4dx%-4d %2dbpp  %s\n", path, w, h, bpp,
               ez2_abm_version_name(ver));
    else
        printf("%-60s  %zu bytes, not an .abm (%s)\n", path, n,
               ez2_abm_strerror(rc));
    free(d);
    return rc == EZ2_ABM_OK ? 0 : 1;
}

static int usage(void);

/* ---- plate --------------------------------------------------------------- */

/* ez2asset plate TEXTDIR REL OUT.png [--lang L] [--scale N] [--theme-text FILE]...
 * [--base FILE]: a native-text plate rendered the way the loader renders it -
 * the manifests in TEXTDIR, then each theme's text/manifest.ini over them
 * (ez2_textspec_overlay) - for the theme editor's plate panel. A `base =`
 * plate is drawn over --base (the game's texture, cleaned first). */
static int cmd_plate(int argc, char **argv)
{
    const char *dir, *rel, *out, *lang = 0, *base = 0;
    int scale = 1, i, w = 0, h = 0, lw = 0, lh = 0, n;
    unsigned char *px = 0;
    ez2_image img;

    if (argc < 5)
        return usage();
    dir = argv[2]; rel = argv[3]; out = argv[4];
    for (i = 5; i < argc; i++) {
        if (strcmp(argv[i], "--lang") == 0 && i + 1 < argc) lang = argv[++i];
        else if (strcmp(argv[i], "--scale") == 0 && i + 1 < argc) scale = atoi(argv[++i]);
        else if (strcmp(argv[i], "--base") == 0 && i + 1 < argc) base = argv[++i];
        else if (strcmp(argv[i], "--theme-text") == 0 && i + 1 < argc) i++;
        else return usage();
    }
    if (scale < 1 || scale > 8)
        scale = 1;
    n = ez2_textspec_load(dir, lang);
    if (!n) {
        fprintf(stderr, "ez2asset: no manifest in %s\n", dir);
        return 1;
    }
    for (i = 5; i < argc; i++)
        if (strcmp(argv[i], "--theme-text") == 0 && i + 1 < argc) {
            int refused = 0, applied = ez2_textspec_overlay(argv[++i], &refused);
            printf("theme text: %s - %d applied, %d refused\n", argv[i], applied, refused);
        } else if (strcmp(argv[i], "--lang") == 0 || strcmp(argv[i], "--scale") == 0 ||
                   strcmp(argv[i], "--base") == 0) {
            i++;
        }
    if (!ez2_textspec_has(rel)) {
        fprintf(stderr, "ez2asset: %s has no plate\n", rel);
        return 1;
    }
    if (ez2_textspec_over_base(rel) && base) {
        size_t bn = 0;
        unsigned char *d = ez2_file_read(base, &bn);
        ez2_image b;

        if (!d || ez2_abm_decode(d, bn, &b) != EZ2_ABM_OK) {
            free(d);
            fprintf(stderr, "ez2asset: cannot read the base %s\n", base);
            return 1;
        }
        free(d);
        lw = b.width; lh = b.height;
        ez2_textspec_clean(rel, b.rgba, b.width, b.height, lw, lh);
        {
            unsigned char *up = scale > 1 ? ez2_textspec_upscale(b.rgba, b.width, b.height, scale) : 0;
            w = lw * scale; h = lh * scale;
            px = ez2_textspec_render_over(rel, up ? up : b.rgba, w, h, lw, lh);
            free(up);
        }
        ez2_image_free(&b);
    } else {
        px = ez2_textspec_render(rel, scale, &w, &h, &lw, &lh);
    }
    if (!px) {
        fprintf(stderr, "ez2asset: %s did not render (no face?)\n", rel);
        return 1;
    }
    memset(&img, 0, sizeof img);
    img.width = w; img.height = h; img.rgba = px; img.bpp = 32; img.has_alpha = 1;
    if (!ez2_image_write_png(&img, out)) {
        free(px);
        fprintf(stderr, "ez2asset: cannot write %s\n", out);
        return 1;
    }
    free(px);
    printf("plate %s %dx%d (tile %dx%d)%s\n", rel, w, h, lw, lh,
           ez2_textspec_over_base(rel) ? " over its art" : "");
    return 0;
}

/* ---- png ---------------------------------------------------------------- */

static int cmd_png(const char *in, const char *out)
{
    size_t n = 0;
    unsigned char *d = ez2_file_read(in, &n);
    ez2_image img;
    int rc, keyed;

    if (!d) { fprintf(stderr, "ez2asset: cannot read %s\n", in); return 1; }

    rc = ez2_abm_decode(d, n, &img);
    free(d);
    if (rc != EZ2_ABM_OK) {
        fprintf(stderr, "ez2asset: %s: %s\n", in, ez2_abm_strerror(rc));
        return 1;
    }

    keyed = opt_key ? ez2_image_punch_key(&img, opt_key_white) : 0;
    if (!ez2_image_write_png(&img, out)) {
        fprintf(stderr, "ez2asset: cannot write %s\n", out);
        ez2_image_free(&img);
        return 1;
    }
    printf("%s -> %s (%dx%d, %d-bit %s%s)\n", in, out, img.width, img.height,
           img.bpp, ez2_abm_version_name(img.version),
           keyed ? ", colour-keyed" : (img.has_alpha ? ", alpha" : ""));
    ez2_image_free(&img);
    return 0;
}

/* ---- stats -------------------------------------------------------------- */

/* One tab-separated line per .abm, after the GAME's colour key (black only,
 * ez2_image_punch_key(.., 0)) so the alpha figures are what the renderer
 * draws, and one line per texture a .str names. This is the bulk survey
 * behind tools/theme/census.py: 34,000 textures in one process rather than
 * 34,000 `png` runs. `@LIST` reads paths from a file, one per line.
 *
 *   abm  PATH  W  H  BPP  ALPHA  KEYED  COVER  X0 Y0 X1 Y1  COLOURS  LUMA  SAT  BORDER
 *   str  PATH  FRAMES  FPS  LAYER  TEXTURE  SRCBLEND  DSTBLEND
 *
 * The blends are the layer's first drawn key's (D3DBLEND numbers: 2/2 is
 * additive, 9/6 multiplies the destination - a mask), which is what tells
 * a mask or an additive plate from a sprite when the name does not.
 *
 * COVER is opaque texels (alpha >= 128) per mille; the box is theirs;
 * COLOURS counts distinct RGB555 values among them (a 32 K-bin histogram,
 * so a photograph saturates it); LUMA and SAT are their mean luma and
 * HSV saturation, 0..255; BORDER is the share per mille of edge texels
 * that are opaque, which tells a sprite from a fill. */
static int stats_abm(const char *path)
{
    size_t n = 0;
    unsigned char *d = ez2_file_read(path, &n);
    ez2_image img;
    int rc, keyed, x, y, src_alpha;
    long cover = 0, border = 0, border_n = 0, luma = 0, sat = 0;
    int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;
    static unsigned char seen[32768 / 8];
    int colours = 0, i;

    if (!d) { printf("bad\t%s\tcannot read\n", path); return 1; }
    rc = ez2_abm_decode(d, n, &img);
    free(d);
    if (rc != EZ2_ABM_OK) { printf("bad\t%s\t%s\n", path, ez2_abm_strerror(rc)); return 1; }

    src_alpha = img.has_alpha;
    keyed = src_alpha ? 0 : ez2_image_punch_key(&img, 0);
    memset(seen, 0, sizeof seen);
    for (y = 0; y < img.height; y++) {
        for (x = 0; x < img.width; x++) {
            const unsigned char *p = img.rgba + 4 * ((size_t)y * img.width + x);
            int edge = x == 0 || y == 0 || x == img.width - 1 || y == img.height - 1;
            int opaque = p[3] >= 128;
            int r = p[0], g = p[1], b = p[2], mx, mn, bin;
            if (edge) { border_n++; border += opaque; }
            if (!opaque)
                continue;
            cover++;
            if (x < x0) x0 = x;
            if (y < y0) y0 = y;
            if (x > x1) x1 = x;
            if (y > y1) y1 = y;
            mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
            mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
            luma += (r * 299 + g * 587 + b * 114) / 1000;
            sat += mx ? (mx - mn) * 255 / mx : 0;
            bin = ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3);
            seen[bin >> 3] |= (unsigned char)(1 << (bin & 7));
        }
    }
    for (i = 0; i < (int)sizeof seen; i++) {
        unsigned char v = seen[i];
        while (v) { colours += v & 1; v >>= 1; }
    }
    if (cover == 0) { x0 = y0 = 0; x1 = y1 = -1; }
    printf("abm\t%s\t%d\t%d\t%d\t%d\t%d\t%ld\t%d\t%d\t%d\t%d\t%d\t%ld\t%ld\t%ld\n",
           path, img.width, img.height, img.bpp, src_alpha, keyed,
           cover * 1000 / ((long)img.width * img.height), x0, y0, x1, y1, colours,
           cover ? luma / cover : 0, cover ? sat / cover : 0,
           border_n ? border * 1000 / border_n : 0);
    ez2_image_free(&img);
    return 0;
}

static int stats_str(const char *path)
{
    size_t n = 0;
    unsigned char *d = ez2_file_read(path, &n);
    ez2_str s;
    int rc, i, t;

    if (!d) { printf("bad\t%s\tcannot read\n", path); return 1; }
    rc = ez2_str_parse(d, n, &s);
    free(d);
    if (rc != EZ2_STR_OK) { printf("bad\t%s\t%s\n", path, ez2_str_strerror(rc)); return 1; }
    if (s.layer_count == 0)
        printf("str\t%s\t%d\t%d\t-1\t\t0\t0\n", path, s.frame_count, s.fps);
    for (i = 0; i < s.layer_count; i++) {
        int k, sb = 0, db = 0;
        for (k = 0; k < s.layers[i].key_count; k++)
            if (s.layers[i].keys[k].frametype == 0) {
                sb = s.layers[i].keys[k].src_blend;
                db = s.layers[i].keys[k].dst_blend;
                break;
            }
        for (t = 0; t < s.layers[i].texture_count; t++)
            printf("str\t%s\t%d\t%d\t%d\t%s\t%d\t%d\n", path, s.frame_count, s.fps, i,
                   s.layers[i].textures[t], sb, db);
    }
    ez2_str_free(&s);
    return 0;
}

static int stats_one(const char *path)
{
    if (ext_is(path, "str"))
        return stats_str(path);
    return stats_abm(path);
}

static int cmd_stats(int argc, char **argv)
{
    int i, rc = 0;
    for (i = 0; i < argc; i++) {
        if (argv[i][0] == '@') {
            char line[4096];
            FILE *f = fopen(argv[i] + 1, "r");
            if (!f) { fprintf(stderr, "ez2asset: cannot read %s\n", argv[i] + 1); return 1; }
            while (fgets(line, sizeof line, f)) {
                size_t len = strlen(line);
                while (len && (line[len - 1] == '\n' || line[len - 1] == '\r'))
                    line[--len] = 0;
                if (len)
                    rc |= stats_one(line);
            }
            fclose(f);
        } else {
            rc |= stats_one(argv[i]);
        }
    }
    return rc;
}

/* ---- sweep -------------------------------------------------------------- */

/* Does `name` exist in `dir`, ignoring case and the .bmp/.abm swap?
 *
 * The swap is not a convenience: KGraphics::loadTexture @0x408d00 redirects a
 * requested ".bmp" to the ".abm" of the same name, and .str files name their
 * textures ".bmp" throughout while the disk holds only ".abm". A checker that
 * did not follow the redirect would report every texture reference missing.
 *
 * One directory's listing is cached, which is enough: the sweep walks depth
 * first, and a .str's textures live beside it. */
static char  g_cache_dir[2048];
static char  *g_cache_names;      /* NUL-separated, double-NUL terminated */
static size_t g_cache_len;

static void cache_dir(const char *dir)
{
    DIR *d;
    struct dirent *e;
    size_t cap = 4096;

    if (strcmp(dir, g_cache_dir) == 0)
        return;
    free(g_cache_names);
    g_cache_names = (char *)malloc(cap);
    g_cache_len = 0;
    snprintf(g_cache_dir, sizeof g_cache_dir, "%s", dir);
    if (g_cache_names == 0)
        return;

    d = opendir(dir);
    if (d) {
        while ((e = readdir(d)) != 0) {
            size_t l = strlen(e->d_name) + 1;
            if (g_cache_len + l + 1 > cap) {
                char *bigger = (char *)realloc(g_cache_names, cap * 2 + l);
                if (!bigger) break;
                g_cache_names = bigger;
                cap = cap * 2 + l;
            }
            memcpy(g_cache_names + g_cache_len, e->d_name, l);
            g_cache_len += l;
        }
        closedir(d);
    }
    g_cache_names[g_cache_len] = 0;
}

static int names_equal_ci(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        int x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return 0;
    }
    return *a == *b;
}

static int exists_in(const char *dir, const char *name)
{
    char alt[512];
    const char *p;
    size_t off;

    if (name[0] == 0)
        return 0;
    cache_dir(dir);

    for (off = 0; off < g_cache_len; off += strlen(g_cache_names + off) + 1)
        if (names_equal_ci(g_cache_names + off, name))
            return 1;

    /* .bmp -> .abm, the engine's own redirect. */
    if (ext_is(name, "bmp")) {
        snprintf(alt, sizeof alt, "%s", name);
        p = ext_of(alt);
        if (p) {
            alt[p - alt] = 'a'; alt[p - alt + 1] = 'b'; alt[p - alt + 2] = 'm';
            for (off = 0; off < g_cache_len; off += strlen(g_cache_names + off) + 1)
                if (names_equal_ci(g_cache_names + off, alt))
                    return 1;
        }
    }

    /* The 12 legacy .scr name a clip by its bare stem ("BLACKBG"), so the
     * extension has to be supplied here. */
    if (ext_of(name)[0] == 0) {
        snprintf(alt, sizeof alt, "%s.str", name);
        for (off = 0; off < g_cache_len; off += strlen(g_cache_names + off) + 1)
            if (names_equal_ci(g_cache_names + off, alt))
                return 1;
    }
    return 0;
}

/* Does a possibly-RELATIVE reference resolve?
 *
 * A .ezi may name a sample in another song's folder with a Windows relative
 * path - "..\..\sound\stay\p_MR.wav" - and 4,703 references in the game do.
 * Splitting on both separators and honouring ".." is therefore mandatory, not
 * a nicety: without it those all read as missing. */
static int exists_rel(const char *dir, const char *ref)
{
    char base[2048];
    char comp[512];
    const char *p = ref;
    size_t len;

    snprintf(base, sizeof base, "%s", dir);

    for (;;) {
        const char *sep = p;
        while (*sep && *sep != '/' && *sep != '\\')
            sep++;
        if (*sep == 0)
            break;                          /* what remains is the filename */

        len = (size_t)(sep - p);
        if (len >= sizeof comp)
            return 0;
        memcpy(comp, p, len);
        comp[len] = 0;

        if (strcmp(comp, "..") == 0) {
            char *slash = strrchr(base, '/');
            if (slash == 0)
                return 0;
            *slash = 0;
        } else if (comp[0] && strcmp(comp, ".") != 0) {
            size_t bl = strlen(base);
            if (bl + 1 + len + 1 > sizeof base)
                return 0;
            base[bl] = '/';
            memcpy(base + bl + 1, comp, len + 1);
        }
        p = sep + 1;
    }
    return exists_in(base, p);
}

typedef struct {
    long files, abm_ok, abm_fail, encrypted_ok, encrypted_fail, other;
    long str_ok, str_fail, scr_ok, scr_fail;
    long chart_ok, chart_fail, chart_notes, chart_holds;
    long note_subtype_nonzero;
    long ssf_ok, ssf_fail; double ssf_seconds;
    long ssf_rate_44k, ssf_stereo, ssf_16bit;
    long ezi_ok, ezi_fail, ezi_samples, ezi_missing;
    long key_refs, key_unmapped;
    long chart_version[16];
    long max_tracks_used, max_notes;
    long tex_refs, tex_missing, clip_refs, clip_missing;
    long by_bpp[33];
    long by_version[8];
    long widest, tallest, biggest_bytes;
    long keyed;
    char worst[2600];   /* a path (2048) plus the longest message, with slack */
    int  worst_err;
} Sweep;

static void sweep_file(const char *path, Sweep *s, const ez2_keytable *ini_key,
                       const ez2_keytable *ez_key, const ez2_keytable *ezi_key)
{
    size_t n = 0;
    unsigned char *d;

    s->files++;
    d = ez2_file_read(path, &n);
    if (!d)
        return;

    if (ext_is(path, "abm")) {
        ez2_image img;
        int rc = ez2_abm_decode(d, n, &img);
        if (rc == EZ2_ABM_OK) {
            s->abm_ok++;
            if (img.bpp >= 0 && img.bpp <= 32) s->by_bpp[img.bpp]++;
            if (img.version >= 1 && img.version <= 7) s->by_version[img.version]++;
            if (img.width  > s->widest)  s->widest  = img.width;
            if (img.height > s->tallest) s->tallest = img.height;
            if ((long)n > s->biggest_bytes) s->biggest_bytes = (long)n;
            if (ez2_image_punch_key(&img, 1)) s->keyed++;
            ez2_image_free(&img);
        } else {
            s->abm_fail++;
            if (rc < s->worst_err || s->worst[0] == 0) {
                s->worst_err = rc;
                snprintf(s->worst, sizeof s->worst, "%s: %s", path,
                         ez2_abm_strerror(rc));
            }
        }
    } else if (ext_is(path, "ssf") || ext_is(path, "ezw")) {
        ez2_ssf sf;
        if (ez2_ssf_parse(d, n, &sf) == EZ2_SSF_OK) {
            s->ssf_ok++;
            s->ssf_seconds += ez2_ssf_seconds(&sf);
            s->ssf_rate_44k += (sf.sample_rate == 44100);
            s->ssf_stereo   += (sf.channels == 2);
            s->ssf_16bit    += (sf.bits == 16);
        } else {
            s->ssf_fail++;
            if (s->worst[0] == 0)
                snprintf(s->worst, sizeof s->worst, "%s: bad .ssf", path);
        }
    } else if (ext_is(path, "str")) {
        ez2_str st;
        if (ez2_str_parse(d, n, &st) == EZ2_STR_OK) {
            char dir[2048];
            const char *slash = strrchr(path, '/');
            int i, j;
            s->str_ok++;
            snprintf(dir, sizeof dir, "%.*s",
                     slash ? (int)(slash - path) : 1, slash ? path : ".");
            for (i = 0; i < st.layer_count; i++)
                for (j = 0; j < st.layers[i].texture_count; j++) {
                    if (st.layers[i].textures[j][0] == 0)
                        continue;
                    s->tex_refs++;
                    if (!exists_in(dir, st.layers[i].textures[j])) {
                        s->tex_missing++;
                        if (s->worst[0] == 0)
                            snprintf(s->worst, sizeof s->worst,
                                     "%s references missing texture '%s'",
                                     path, st.layers[i].textures[j]);
                    }
                }
            ez2_str_free(&st);
        } else {
            s->str_fail++;
            if (s->worst[0] == 0)
                snprintf(s->worst, sizeof s->worst, "%s: bad .str", path);
        }
    } else if (ext_is(path, "scr")) {
        ez2_scr sc;
        if (ez2_scr_parse(d, n, &sc) == EZ2_SCR_OK) {
            char dir[2048];
            const char *slash = strrchr(path, '/');
            int i;
            s->scr_ok++;
            snprintf(dir, sizeof dir, "%.*s",
                     slash ? (int)(slash - path) : 1, slash ? path : ".");
            for (i = 0; i < sc.count; i++) {
                s->clip_refs++;
                if (!exists_in(dir, sc.events[i].name)) {
                    s->clip_missing++;
                    if (s->worst[0] == 0)
                        snprintf(s->worst, sizeof s->worst,
                                 "%s references missing clip '%s'",
                                 path, sc.events[i].name);
                }
            }
            ez2_scr_free(&sc);
        } else {
            s->scr_fail++;
            if (s->worst[0] == 0)
                snprintf(s->worst, sizeof s->worst, "%s: bad .scr", path);
        }
    } else if (ext_is(path, "ez") || ext_is(path, "ezi") || ext_is(path, "ini")) {
        /* Decrypt and sanity-check: .ez must start with the EZFF magic, the
         * text kinds must come out printable. This is the cipher's bulk test,
         * riding along for free on the same directory walk. */
        const ez2_keytable *k = ext_is(path, "ez")  ? ez_key
                              : ext_is(path, "ezi") ? ezi_key : ini_key;
        unsigned char *out = (unsigned char *)malloc(n ? n : 1);
        int good = 0;

        if (out && k) {
            ez2_decrypt(d, n, out, k);
            /* Accept either shape regardless of the extension. The mapping of
             * extension to key table is NOT the mapping of extension to
             * content: sound/10harpe/5radiomix1p-10harpe-rd3.ezi is encrypted
             * with the .ezi table but holds an EZFF v7 chart. The engine picks
             * the table by CALL SITE (DecryptFile @0x410a40 vs DecryptFile2
             * @0x410c90 vs the profile slurps), not by looking at the name. */
            if (n >= 4 && memcmp(out, "EZFF", 4) == 0) {
                good = 1;
            } else if (!ext_is(path, "ez")) {
                size_t i;
                good = 1;
                for (i = 0; i < n && good; i++)
                    if (!((out[i] >= 0x20 && out[i] < 0x7f) || out[i] == '\r' ||
                          out[i] == '\n' || out[i] == '\t' || out[i] == 0))
                        good = 0;
            }
        }

        /* Anything that decrypted to EZFF is a chart, whatever it is named -
         * parse it. This is the "must be exact" format and 12,360 ship. */
        if (good && n >= 4 && memcmp(out, "EZFF", 4) == 0) {
            ez2_chart c;
            if (ez2_chart_parse(out, n, &c) == EZ2_CHART_OK) {
                int t, used = 0, notes = 0;
                s->chart_ok++;
                if (c.version >= 0 && c.version < 16)
                    s->chart_version[c.version]++;
                for (t = 0; t < c.track_count; t++) {
                    int j;
                    used  += c.tracks[t].note_count > 0;
                    notes += c.tracks[t].note_count;
                    for (j = 0; j < c.tracks[t].note_count; j++) {
                        if (ez2_note_hold_ticks(&c.tracks[t].notes[j]))
                            s->chart_holds++;
                        if (c.tracks[t].notes[j].type == EZ2_NOTE_NOTE &&
                            c.tracks[t].notes[j].unknown != 0)
                            s->note_subtype_nonzero++;
                    }
                }
                s->chart_notes += notes;
                if (used  > s->max_tracks_used) s->max_tracks_used = used;
                if (notes > s->max_notes)       s->max_notes = notes;
                ez2_chart_free(&c);
            } else {
                s->chart_fail++;
                if (s->worst[0] == 0)
                    snprintf(s->worst, sizeof s->worst, "%s: bad chart", path);
            }
        }

        /* A decrypted .ezi is the keysound index. Parse it, and check every
         * sample it names is actually on disk after the .wav -> .ssf swap.
         * This is the link between a chart's key indices and real audio, so
         * it is the one cross-check that decides whether a song can play. */
        if (good && ext_is(path, "ezi")) {
            ez2_ezi e;
            char *text = (char *)malloc(n + 1);
            if (text) {
                memcpy(text, out, n);
                text[n] = 0;
                if (ez2_ezi_parse(text, n, &e) == EZ2_EZI_OK) {
                    char dir[2048], resolved[EZ2_EZI_NAME];
                    const char *slash = strrchr(path, '/');
                    int i;
                    s->ezi_ok++;
                    s->ezi_samples += e.count;
                    snprintf(dir, sizeof dir, "%.*s",
                             slash ? (int)(slash - path) : 1, slash ? path : ".");
                    for (i = 0; i < e.count; i++) {
                        if (!ez2_ezi_resolve(e.entries[i].name, resolved,
                                             sizeof resolved))
                            continue;
                        if (!exists_rel(dir, resolved)) {
                            s->ezi_missing++;
                            if (s->worst[0] == 0)
                                snprintf(s->worst, sizeof s->worst,
                                         "%s names missing sample '%s'",
                                         path, e.entries[i].name);
                        }
                    }
                    ez2_ezi_free(&e);
                } else {
                    s->ezi_fail++;
                }
            }
            free(text);
        }

        if (good) s->encrypted_ok++;
        else {
            s->encrypted_fail++;
            if (s->worst[0] == 0)
                snprintf(s->worst, sizeof s->worst, "%s: decrypt looks wrong", path);
        }
        free(out);
    } else {
        s->other++;
    }
    free(d);
}

static void sweep_dir(const char *dir, Sweep *s, const ez2_keytable *ini_key,
                      const ez2_keytable *ez_key, const ez2_keytable *ezi_key)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    char path[2048];

    if (!d)
        return;
    while ((e = readdir(d)) != 0) {
        struct stat st;
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
            continue;
        if ((size_t)snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >= sizeof path)
            continue;
        if (stat(path, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode))
            sweep_dir(path, s, ini_key, ez_key, ezi_key);
        else if (S_ISREG(st.st_mode))
            sweep_file(path, s, ini_key, ez_key, ezi_key);
    }
    closedir(d);
}

static int cmd_sweep(const char *dir, const char *exe)
{
    Sweep s;
    ez2_keytable kini, kez, kezi;
    int have_keys = 0;
    int i;

    memset(&s, 0, sizeof s);
    s.worst_err = 0;

    if (exe) {
        have_keys = ez2_keytable_from_exe(exe, EZ2_KEY_INI, &kini) == EZ2_KT_OK &&
                    ez2_keytable_from_exe(exe, EZ2_KEY_EZ,  &kez)  == EZ2_KT_OK &&
                    ez2_keytable_from_exe(exe, EZ2_KEY_EZI, &kezi) == EZ2_KT_OK;
        if (!have_keys)
            fprintf(stderr, "ez2asset: no key tables from %s - skipping"
                            " encrypted files\n", exe);
    }

    sweep_dir(dir, &s, have_keys ? &kini : 0, have_keys ? &kez : 0,
              have_keys ? &kezi : 0);

    printf("swept %ld files under %s\n", s.files, dir);
    printf("  .abm decoded      %ld\n", s.abm_ok);
    printf("  .abm failed       %ld\n", s.abm_fail);
    printf("  colour-keyed      %ld  (of the decoded ones)\n", s.keyed);
    printf("  .str parsed       %ld  (%ld failed)\n", s.str_ok, s.str_fail);
    printf("  .scr parsed       %ld  (%ld failed)\n", s.scr_ok, s.scr_fail);
    /* Dangling references are the GAME's defect, not the decoder's: 457 unique
     * texture names in bg/ exist nowhere on disk. Reported, but they do not
     * fail the sweep - and the port's loader has to tolerate them, because the
     * original evidently did. */
    printf("  texture refs      %ld resolved, %ld dangling (in the game's data)\n",
           s.tex_refs - s.tex_missing, s.tex_missing);
    printf("  clip refs         %ld resolved, %ld dangling\n",
           s.clip_refs - s.clip_missing, s.clip_missing);
    if (have_keys) {
        printf("  .ez/.ezi/.ini ok  %ld\n", s.encrypted_ok);
        printf("  .. failed         %ld\n", s.encrypted_fail);
    }
    printf("  charts parsed     %ld  (%ld failed)\n", s.chart_ok, s.chart_fail);
    if (s.chart_ok) {
        int v;
        printf("  chart versions:  ");
        for (v = 0; v < 16; v++) if (s.chart_version[v]) printf(" v%d=%ld", v, s.chart_version[v]);
        printf("\n  notes            %ld total, %ld holds; busiest chart %ld notes,"
               " most tracks used %ld\n", s.chart_notes, s.chart_holds,
               s.max_notes, s.max_tracks_used);
        printf("  notes with a non-zero sub-type (the long-note tick divisor):"
               " %ld\n", s.note_subtype_nonzero);
    }
    printf("  .ssf samples      %ld  (%ld failed), %.1f hours of audio\n",
           s.ssf_ok, s.ssf_fail, s.ssf_seconds / 3600.0);
    if (s.ssf_ok)
        printf("  .. of which       %ld at 44.1kHz, %ld stereo, %ld 16-bit\n",
               s.ssf_rate_44k, s.ssf_stereo, s.ssf_16bit);
    printf("  .ezi indexes      %ld  (%ld failed), %ld samples named,"
           " %ld MISSING on disk\n", s.ezi_ok, s.ezi_fail, s.ezi_samples,
           s.ezi_missing);
    printf("  other files       %ld\n", s.other);

    printf("  bpp:");
    for (i = 0; i <= 32; i++)
        if (s.by_bpp[i]) printf(" %d-bit=%ld", i, s.by_bpp[i]);
    printf("\n  version:");
    for (i = 1; i <= 7; i++)
        if (s.by_version[i])
            printf(" %s=%ld", ez2_abm_version_name(i), s.by_version[i]);
    printf("\n  largest: %ldx%ld, biggest file %ld bytes\n",
           s.widest, s.tallest, s.biggest_bytes);
    if (s.worst[0])
        printf("  first failure: %s\n", s.worst);

    return (s.abm_fail || s.encrypted_fail || s.str_fail || s.scr_fail || s.chart_fail ||
            s.ssf_fail || s.ezi_fail) ? 1 : 0;
}

/* ---- to-json / from-json ------------------------------------------------ */

/* Write `n` bytes to `path`, or to stdout for a null path. */
static int write_out(const char *path, const void *d, size_t n)
{
    FILE *f = path ? fopen(path, "wb") : stdout;
    size_t put;

    if (!f) { fprintf(stderr, "ez2asset: cannot write %s\n", path); return 0; }
    put = fwrite(d, 1, n, f);
    if (path ? fclose(f) != 0 : fflush(f) != 0)
        put = 0;
    if (put != n) {
        fprintf(stderr, "ez2asset: cannot write %s\n", path ? path : "stdout");
        return 0;
    }
    return 1;
}

/* A clip or a scene as its JSON edit form (ez2/clipjson.h). The kind is the
 * input's extension - the two binary formats are told apart by their magic
 * anyway, but a `.scr` that does not parse as one should say so rather than
 * be tried as a clip. */
static int cmd_to_json(const char *in, const char *out)
{
    size_t n = 0, tn = 0;
    unsigned char *d = ez2_file_read(in, &n);
    char *text = 0;
    int rc;

    if (!d) { fprintf(stderr, "ez2asset: cannot read %s\n", in); return 1; }
    if (ext_is(in, "str")) {
        ez2_str s;
        rc = ez2_str_parse(d, n, &s);
        if (rc != EZ2_STR_OK) {
            fprintf(stderr, "ez2asset: %s: %s\n", in, ez2_str_strerror(rc));
            free(d);
            return 1;
        }
        rc = ez2_str_to_json(&s, &text, &tn);
        ez2_str_free(&s);
    } else if (ext_is(in, "scr")) {
        ez2_scr s;
        rc = ez2_scr_parse(d, n, &s);
        if (rc != EZ2_SCR_OK) {
            fprintf(stderr, "ez2asset: %s: %s\n", in, ez2_scr_strerror(rc));
            free(d);
            return 1;
        }
        rc = ez2_scr_to_json(&s, &text, &tn);
        ez2_scr_free(&s);
    } else {
        fprintf(stderr, "ez2asset: %s: to-json takes a .str or a .scr\n", in);
        free(d);
        return 1;
    }
    free(d);
    if (rc != 0) {
        fprintf(stderr, "ez2asset: %s: %s\n", in, ez2_clipjson_strerror(rc));
        return 1;
    }
    rc = write_out(out, text, tn) ? 0 : 1;
    free(text);
    if (rc == 0 && out)
        printf("%s -> %s (%zu bytes of JSON)\n", in, out, tn);
    return rc;
}

/* The inverse. THE OUTPUT KIND COMES FROM THE JSON'S OWN "format" FIELD,
 * not from the output name; the name is only checked against it, because
 * a scene written to `x.str` is a file the engine will try to read as a
 * clip, and that is the mistake worth catching here. */
static int cmd_from_json(const char *in, const char *out)
{
    size_t n = 0;
    unsigned char *d = ez2_file_read(in, &n);
    const char *text = (const char *)d;
    ez2_clipjson_kind kind;
    int rc;

    if (!d) { fprintf(stderr, "ez2asset: cannot read %s\n", in); return 1; }
    kind = ez2_clipjson_probe(text, n);
    if (kind == EZ2_CLIPJSON_NONE) {
        fprintf(stderr, "ez2asset: %s: not a clip or scene document (no "
                "\"format\": \"str\" or \"scr\")\n", in);
        free(d);
        return 1;
    }
    if ((kind == EZ2_CLIPJSON_STR && ext_is(out, "scr")) ||
        (kind == EZ2_CLIPJSON_SCR && ext_is(out, "str"))) {
        fprintf(stderr, "ez2asset: %s says \"format\": \"%s\" but %s is named as "
                "the other kind\n", in, kind == EZ2_CLIPJSON_STR ? "str" : "scr", out);
        free(d);
        return 1;
    }
    if (kind == EZ2_CLIPJSON_STR) {
        ez2_str s;
        rc = ez2_str_from_json(text, n, &s);
        if (rc != 0) {
            fprintf(stderr, "ez2asset: %s: %s: %s\n", in, ez2_clipjson_strerror(rc),
                    ez2_clipjson_detail());
            free(d);
            return 1;
        }
        rc = ez2_str_write(out, &s);
        ez2_str_free(&s);
        if (rc != EZ2_STR_OK)
            fprintf(stderr, "ez2asset: %s: %s\n", out, ez2_str_strerror(rc));
    } else {
        ez2_scr s;
        rc = ez2_scr_from_json(text, n, &s);
        if (rc != 0) {
            fprintf(stderr, "ez2asset: %s: %s: %s\n", in, ez2_clipjson_strerror(rc),
                    ez2_clipjson_detail());
            free(d);
            return 1;
        }
        rc = ez2_scr_write(out, &s);
        ez2_scr_free(&s);
        if (rc != EZ2_SCR_OK)
            fprintf(stderr, "ez2asset: %s: %s\n", out, ez2_scr_strerror(rc));
    }
    free(d);
    if (rc == 0)
        printf("%s -> %s (%s)\n", in, out, kind == EZ2_CLIPJSON_STR ? "v148 .str" : ".scr");
    return rc == 0 ? 0 : 1;
}

/* ---- main --------------------------------------------------------------- */

static int usage(void)
{
    fputs(
"usage: ez2asset info  FILE...\n"
"       ez2asset dds   IN.abm OUT.dds [--halve]   a pack texture as BC3 + mips\n"
"       ez2asset png   [--no-key | --key-black] FILE OUT.png\n"
"       ez2asset sweep DIR [--exe UNPACKED_EXE]\n"
"       ez2asset to-json   FILE.str|.scr [OUT.json]   (stdout when no OUT)\n"
"       ez2asset from-json FILE.json OUT.str|.scr\n"
"       ez2asset gameversion ROOT --exe UNPACKED_EXE   the data's GameVersion\n"
"       ez2asset from-wav IN.wav OUT.ssf   a WAV (PCM or float) as the game's 16-bit sound\n"
"       ez2asset to-wav   IN.ssf OUT.wav   and back\n"
"       ez2asset plate TEXTDIR REL OUT.png [--lang L] [--scale N] [--base FILE]\n"
"                      [--theme-text FILE]...   a native-text plate, as the loader draws it\n"
"\n"
"  info   one line per file: dimensions, depth, which game version's cipher\n"
"  png    decode a texture to RGBA PNG (border colour key applied by default)\n"
"  sweep  decode every asset under DIR and report - the bulk correctness test\n"
"  stats  a TSV line per texture (size, depth, alpha cover and box after the\n"
"         game's black key, colours, luma, saturation) or per clip texture;\n"
"         @LIST reads the paths from a file - tools/theme/census.py's survey\n"
"         --exe additionally decrypts every .ez/.ezi/.ini it finds\n"
"  to-json    a clip or scene as the JSON edit form (ez2/clipjson.h)\n"
"  from-json  the edit form back to the binary; the kind is the JSON's own\n"
"             \"format\" field, and a .str is always written as v148\n",
        stderr);
    return 2;
}

int main(int argc, char **argv)
{
    const char *exe = 0;
    int i, rc = 0;

    if (argc < 2)
        return usage();
    {   /* the port's fonts/ beside the executable (plate) */
        char d[1024];
        char *slash;
        snprintf(d, sizeof d, "%s", argv[0]);
        slash = strrchr(d, '/');
#ifdef _WIN32
        { char *bs = strrchr(d, '\\'); if (bs && (!slash || bs > slash)) slash = bs; }
#endif
        if (slash) { *slash = 0; ez2_ttf_set_dir(d); }
        else ez2_ttf_set_dir(".");
    }

    for (i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--no-key") == 0 || strcmp(argv[i], "--key-black") == 0) {
            if (strcmp(argv[i], "--no-key") == 0)
                opt_key = 0;
            else
                opt_key_white = 0;      /* the game's own rule: black only */
            memmove(&argv[i], &argv[i + 1], (size_t)(argc - i - 1) * sizeof *argv);
            argc--; i--;
        } else if (strcmp(argv[i], "--exe") == 0 && i + 1 < argc) {
            exe = argv[i + 1];
            g_exe = exe;
            memmove(&argv[i], &argv[i + 2], (size_t)(argc - i - 2) * sizeof *argv);
            argc -= 2; i--;
        }
    }

    if (strcmp(argv[1], "plate") == 0)
        return cmd_plate(argc, argv);
    if (strcmp(argv[1], "from-wav") == 0 || strcmp(argv[1], "to-wav") == 0) {
        size_t n = 0, out_n = 0;
        unsigned char *d, *img = 0;
        char why[160];
        ez2_ssf ssf;
        int rc2;

        if (argc < 4) return usage();
        d = ez2_file_read(argv[2], &n);
        if (!d) { fprintf(stderr, "ez2asset: cannot read %s\n", argv[2]); return 1; }
        if (strcmp(argv[1], "to-wav") == 0) {
            /* a game sound as a WAV anyone can play (the editor's download) */
            rc2 = ez2_ssf_parse(d, n, &ssf);
            if (rc2 != EZ2_SSF_OK || !ez2_ssf_write_wav(&ssf, argv[3])) {
                fprintf(stderr, "ez2asset: %s: %s\n", argv[2],
                        rc2 != EZ2_SSF_OK ? ez2_ssf_strerror(rc2) : "cannot write");
                free(d);
                return 1;
            }
            printf("%s -> %s (%d ch, %d Hz, %d-bit)\n", argv[2], argv[3], ssf.channels,
                   ssf.sample_rate, ssf.bits);
            free(d);
            return 0;
        }
        rc2 = ez2_ssf_from_wav(d, n, &img, &out_n, why, sizeof why);
        free(d);
        if (rc2 != EZ2_SSF_OK) {
            fprintf(stderr, "ez2asset: %s: %s\n", argv[2], why);
            return 1;
        }
        ez2_ssf_parse(img, out_n, &ssf);
        if (!ez2_ssf_write(argv[3], ssf.channels, ssf.sample_rate, 16, ssf.data, ssf.data_bytes)) {
            fprintf(stderr, "ez2asset: cannot write %s\n", argv[3]);
            free(img);
            return 1;
        }
        printf("%s -> %s (%d ch, %d Hz, 16-bit, %.2f s)\n", argv[2], argv[3], ssf.channels,
               ssf.sample_rate, ez2_ssf_seconds(&ssf));
        free(img);
        return 0;
    }
    if (strcmp(argv[1], "gameversion") == 0) {
        /* what ez2play reads for a theme card's GameVersion gate:
         * system\title\common\version.ini through the game's profile loader */
        char vpath[2048];
        if (argc < 3 || !exe) return usage();
        if (!ez2_vfs_resolve(argv[2], "system\\title\\common\\version.ini", vpath, sizeof vpath)) {
            fprintf(stderr, "ez2asset: no version.ini under %s\n", argv[2]);
            return 1;
        }
        printf("%d\n", ez2_ini_int_at(vpath, exe, "GameVersion", 0));
        return 0;
    }
    if (strcmp(argv[1], "info") == 0) {
        if (argc < 3) return usage();
        for (i = 2; i < argc; i++)
            rc |= cmd_info(argv[i]);
        return rc;
    }
    if (strcmp(argv[1], "png") == 0) {
        if (argc != 4) return usage();
        return cmd_png(argv[2], argv[3]);
    }
    if (strcmp(argv[1], "dds") == 0) {
        /* ez2asset dds IN.abm OUT.dds [--halve]: a pack texture (32-bit
         * .abm, real alpha) as BC3 with a mip chain, halved first when
         * asked - the pack's 4x copies stored at 2x (UPSCALING.md 11). */
        int halve = argc == 5 && strcmp(argv[4], "--halve") == 0;
        FILE *f;
        unsigned char *bytes, *src;
        long sz;
        size_t n;
        ez2_image img;
        int w, h, ok;
        if (argc != 4 && !halve) return usage();
        f = fopen(argv[2], "rb");
        if (!f) { fprintf(stderr, "ez2asset: cannot read %s\n", argv[2]); return 1; }
        fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
        bytes = (unsigned char *)malloc(sz > 0 ? (size_t)sz : 1);
        n = bytes && sz > 0 ? fread(bytes, 1, (size_t)sz, f) : 0;
        fclose(f);
        if (!bytes || ez2_abm_decode(bytes, n, &img) != EZ2_ABM_OK) { fprintf(stderr, "ez2asset: %s is not an .abm\n", argv[2]); free(bytes); return 1; }
        free(bytes);
        src = img.rgba; w = img.width; h = img.height;
        if (halve) {
            src = ez2_rgba_halve(img.rgba, img.width, img.height, &w, &h);
            if (!src) { ez2_image_free(&img); return 1; }
        }
        ok = ez2_dds_write(argv[3], src, w, h);
        if (halve) free(src);
        ez2_image_free(&img);
        if (!ok) { fprintf(stderr, "ez2asset: cannot write %s\n", argv[3]); return 1; }
        return 0;
    }
    if (strcmp(argv[1], "stats") == 0) {
        if (argc < 3) return usage();
        return cmd_stats(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "sweep") == 0) {
        if (argc != 3) return usage();
        return cmd_sweep(argv[2], exe);
    }
    if (strcmp(argv[1], "to-json") == 0) {
        if (argc != 3 && argc != 4) return usage();
        return cmd_to_json(argv[2], argc == 4 ? argv[3] : 0);
    }
    if (strcmp(argv[1], "from-json") == 0) {
        if (argc != 4) return usage();
        return cmd_from_json(argv[2], argv[3]);
    }
    return usage();
}

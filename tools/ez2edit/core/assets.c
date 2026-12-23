/* A theme's replacements for the game's files. See assets.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE. */
#include "assets.h"

#include "doc_clip.h"
#include "io.h"
#include "tree.h"
#include "../../../ez2/zip.h"
#include "../../../ez2/cfgdir.h"
#include "../../../ez2/dds.h"
#include "../../../ez2/file.h"
#include "../../../ez2/ssf.h"
#include "../../../ez2/str.h"
#include "../../../ez2/vfs.h"
#ifdef EZ2_HAVE_VIDEO
#include "../../../media/audio.h"
#include "../../../media/video.h"
#endif

#include <SDL3/SDL.h>

#include <ctype.h>
#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

/* ---- small things ---------------------------------------------------------- */

static int ends_ci(const char *s, const char *t)
{
    size_t a = strlen(s), b = strlen(t);
    return a >= b && !strcasecmp(s + a - b, t);
}

static const char *leaf(const char *p)
{
    const char *a = strrchr(p, '/'), *b = strrchr(p, '\\');
    if (b > a) a = b;
    return a ? a + 1 : p;
}

static void strip_ext(const char *p, char *out, size_t n)
{
    const char *dot = strrchr(p, '.');
    if (dot && dot > leaf(p))
        snprintf(out, n, "%.*s", (int)(dot - p), p);
    else
        snprintf(out, n, "%s", p);
}

static void dir_of(const char *p, char *out, size_t n)
{
    const char *l = leaf(p);
    if (l > p)
        snprintf(out, n, "%.*s", (int)(l - p - 1), p);
    else
        snprintf(out, n, ".");
}

static int is_dir(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static int is_file(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && !S_ISDIR(st.st_mode);
}

static void say(char *msg, size_t n, const char *fmt, ...)
{
    va_list ap;
    if (!msg || !n)
        return;
    va_start(ap, fmt);
    vsnprintf(msg, n, fmt, ap);
    va_end(ap);
}

static int copy_file(const char *from, const char *to)
{
    size_t n = 0;
    unsigned char *b = ez2_file_read(from, &n);
    FILE *f;
    int ok;
    if (!b)
        return 0;
    ez2_vfs_makedirs(to);
    f = fopen(to, "wb");
    ok = f && fwrite(b, 1, n, f) == n;
    if (f)
        ok = fclose(f) == 0 && ok;
    free(b);
    return ok;
}

/* a theme file and its backups: "the theme no longer carries this" */
static int remove_with_backups(const char *f, int *gone)
{
    int b, k = 0;
    for (b = 0; b < 4; b++) {
        char p[1100];
        if (b)
            snprintf(p, sizeof p, "%s.bak%d", f, b);
        else
            snprintf(p, sizeof p, "%s", f);
        if (remove(p) == 0)
            k++;
    }
    if (gone)
        *gone += k;
    return k;
}

/* the scratch folder: <config>/ez2edit/tmp */
static int scratch(const char *name, char *out, size_t n)
{
    const char *cfg = ez2_cfgdir();
    if (!cfg)
        return 0;
    snprintf(out, n, "%s/ez2edit/tmp/%s", cfg, name);
    ez2_vfs_makedirs(out);
    return 1;
}

static int save_png(const ez2_image *img, const char *path)
{
    SDL_Surface *s = SDL_CreateSurfaceFrom(img->width, img->height, SDL_PIXELFORMAT_ABGR8888,
                                           img->rgba, img->width * 4);
    int ok;
    if (!s)
        return 0;
    ez2_vfs_makedirs(path);
    ok = SDL_SavePNG(s, path);
    SDL_DestroySurface(s);
    return ok;
}

/* ffmpeg on the PATH, its output (stdout and stderr) kept for the message */
static int run_ffmpeg(const char *const *args, char *out, size_t n)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_Process *p;
    void *text;
    size_t len = 0;
    int code = -1;
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
    p = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    if (!p) {
        say(out, n, "ffmpeg cannot be run (%s) - is it on the PATH?", SDL_GetError());
        return -1;
    }
    text = SDL_ReadProcess(p, &len, &code);
    if (out && n) {
        const char *t = text ? (const char *)text : "";
        size_t l = len > 300 ? len - 300 : 0;
        snprintf(out, n, "%.*s", (int)(len - l), t + l);
    }
    SDL_free(text);
    SDL_DestroyProcess(p);
    return code;
}

/* ---- the files behind a game path ------------------------------------------ */

int ez2_asset_resolve(const char *dir, const char *ref, char *out, size_t n);
#define ci_resolve ez2_asset_resolve

/* `dir/ref` one component at a time, ignoring case - and ONLY in `dir`:
 * ez2_vfs_resolve asks the themes first, which is right for the game and
 * wrong here, where the game's file and the theme's are two different
 * questions */
int ez2_asset_resolve(const char *dir, const char *ref, char *out, size_t n)
{
    char cur[2048];
    const char *p = ref;
    snprintf(cur, sizeof cur, "%s", dir);
    while (*p) {
        char comp[256], next[2048];
        size_t k = 0;
        while (*p == '/' || *p == '\\')
            p++;
        while (*p && *p != '/' && *p != '\\' && k + 1 < sizeof comp)
            comp[k++] = *p++;
        comp[k] = 0;
        if (!k || !strcmp(comp, "."))
            continue;
        if (!ez2_vfs_child(cur, comp, next, sizeof next))
            return 0;
        memcpy(cur, next, sizeof cur);
    }
    return (size_t)snprintf(out, n, "%s", cur) < n;
}

int ez2_asset_texture_file(const char *root, const char *rel, char *out, size_t n)
{
    char base[1024], alt[1100];
    if (ci_resolve(root, rel, out, n) && is_file(out))
        return 1;
    strip_ext(rel, base, sizeof base);
    if (ends_ci(rel, ".bmp"))
        snprintf(alt, sizeof alt, "%s.abm", base);
    else if (ends_ci(rel, ".abm"))
        snprintf(alt, sizeof alt, "%s.bmp", base);
    else
        return 0;
    return ci_resolve(root, alt, out, n) && is_file(out);
}

int ez2_asset_theme_textures(const char *theme, const char *rel, char (*out)[1024], int max)
{
    static const char *const ext[] = { ".abm", ".bmp", ".dds" };
    char base[1024], p[1100];
    int i, m = 0;
    if (!theme || !theme[0])
        return 0;
    strip_ext(rel, base, sizeof base);
    for (i = 0; i < 3 && m < max; i++) {
        snprintf(p, sizeof p, "%s%s", base, ext[i]);
        if (ci_resolve(theme, p, out[m], sizeof *out) && is_file(out[m]))
            m++;
    }
    return m;
}

int ez2_asset_game_rel(const char *root, const char *file, char *out, size_t n)
{
    size_t rl = strlen(root);
    while (rl && (root[rl - 1] == '/' || root[rl - 1] == '\\'))
        rl--;
    if (strncmp(file, root, rl) || (file[rl] != '/' && file[rl] != '\\'))
        return 0;
    snprintf(out, n, "%s", file + rl + 1);
    return 1;
}

static int texture_header(const char *file, int *w, int *h, int *bpp)
{
    size_t n = 0;
    unsigned char *b = ez2_file_read(file, &n);
    int ver, ok = b && ez2_abm_probe(b, n, w, h, bpp, &ver) == EZ2_ABM_OK;
    free(b);
    return ok;
}

/* ---- textures ---------------------------------------------------------------- */

static int is_mask_name(const char *rel)
{
    char b[512], *p;
    strip_ext(leaf(rel), b, sizeof b);
    for (p = b; *p; p++) *p = (char)tolower((unsigned char)*p);
    return ends_ci(b, "_m") || ends_ci(b, "_mask") || ends_ci(b, "_m_tex") || strstr(b, "_mask") != 0;
}

int ez2_asset_texture_kind(const char *root, const char *clip, const char *rel)
{
    char file[1100], dir[1100], want[1100], nw[1100];
    size_t n = 0;
    unsigned char *b;
    ez2_str s;
    int L, t, k, add = 0, mask = 0, other = 0;

    if (clip && clip[0] && ci_resolve(root, clip, file, sizeof file) && ends_ci(file, ".str") &&
        (b = ez2_file_read(file, &n)) != 0) {
        if (ez2_str_parse(b, n, &s) == EZ2_STR_OK) {
            ez2_asset_texture_file(root, rel, want, sizeof want);
            ez2_tree_norm(want, nw, sizeof nw);
            dir_of(file, dir, sizeof dir);
            for (L = 0; L < s.layer_count; L++) {
                int sb = 0, db = 0;
                for (k = 0; k < s.layers[L].key_count; k++)
                    if (s.layers[L].keys[k].frametype == 0) {
                        sb = s.layers[L].keys[k].src_blend;
                        db = s.layers[L].keys[k].dst_blend;
                        break;
                    }
                for (t = 0; t < s.layers[L].texture_count; t++) {
                    char tf[1100], nt[1100];
                    if (!ez2_asset_texture_file(dir, s.layers[L].textures[t], tf, sizeof tf))
                        continue;
                    ez2_tree_norm(tf, nt, sizeof nt);
                    if (strcmp(nt, nw))
                        continue;
                    if ((sb == 2 && db == 2) || (sb == 5 && db == 2)) add++;
                    else if (sb == 9 && db == 6) mask++;
                    else other++;
                }
            }
            ez2_str_free(&s);
        }
        free(b);
    }
    if (add && !mask && !other)
        return 1;
    if ((mask && !add && !other) || is_mask_name(rel))
        return 2;
    return 0;
}

/* the theme's copy (not the .dds when there is another), else the game's */
static int texture_source(const char *root, const char *theme, const char *rel, char *out, size_t n)
{
    char mine[4][1024];
    int m = ez2_asset_theme_textures(theme, rel, mine, 4), i;
    for (i = 0; i < m; i++)
        if (!ends_ci(mine[i], ".dds")) {
            snprintf(out, n, "%s", mine[i]);
            return 1;
        }
    if (m) {
        snprintf(out, n, "%s", mine[0]);
        return 1;
    }
    return ez2_asset_texture_file(root, rel, out, n);
}

int ez2_asset_export_png(const char *root, const char *theme, const char *rel, const char *clip,
                         int keyed, const char *png, char *msg, size_t n)
{
    char src[1100];
    ez2_image img;
    int ok;

    memset(&img, 0, sizeof img);
    if (!texture_source(root, theme, rel, src, sizeof src)) {
        say(msg, n, "%s is in neither the theme nor the game", rel);
        return 0;
    }
    if (keyed < 0)
        keyed = ez2_asset_texture_kind(root, clip, rel) == 0;
    if (ends_ci(src, ".dds")) {
        if (!ez2_dds_read_rgba(src, &img.rgba, &img.width, &img.height)) {
            say(msg, n, "cannot decode %s", src);
            return 0;
        }
    } else {
        size_t bn = 0;
        unsigned char *b = ez2_file_read(src, &bn);
        int rc = b ? ez2_abm_decode(b, bn, &img) : -1;
        free(b);
        if (rc != EZ2_ABM_OK) {
            say(msg, n, "cannot decode %s", src);
            return 0;
        }
        if (!img.has_alpha) {
            size_t i, px = (size_t)img.width * img.height;
            for (i = 0; i < px; i++)
                img.rgba[i * 4 + 3] = 255;
            if (keyed && img.bpp != 32)
                ez2_image_punch_key(&img, 0);
        }
    }
    ok = save_png(&img, png);
    ez2_image_free(&img);
    if (!ok)
        say(msg, n, "cannot write %s", png);
    else
        say(msg, n, "%s -> %s", rel, png);
    return ok;
}

int ez2_asset_import_image(const char *root, const char *theme, const char *rel,
                           const ez2_image *img, int fit, char *msg, size_t n)
{
    char g[1100], drel[1100], base[1100], dst[2300], old[4][1024];
    int gw, gh, bpp, w = img->width, h = img->height, nold, i, ok;
    ez2_image fitted;
    const ez2_image *in = img;
    const char *how = "";

    memset(&fitted, 0, sizeof fitted);
    if (!theme || !theme[0]) {
        say(msg, n, "no theme to write into");
        return 0;
    }
    if (!ez2_asset_texture_file(root, rel, g, sizeof g) || !ez2_asset_game_rel(root, g, drel, sizeof drel)) {
        say(msg, n, "%s is not a texture of the game - a theme replaces files, it does not add them", rel);
        return 0;
    }
    if (!texture_header(g, &gw, &gh, &bpp)) {
        say(msg, n, "cannot read the game's %s", g);
        return 0;
    }
    if (!((w == gw && h == gh) || (w == gw * 2 && h == gh * 2))) {
        if (fit < 0) {
            say(msg, n, "the picture is %dx%d; the game's %s is %dx%d (or %dx%d for a 2x pack copy) - "
                "pick a fit (contain, cover, stretch) to scale it", w, h, leaf(rel), gw, gh, gw * 2, gh * 2);
            return 0;
        }
        if (!ez2_picture_fit(img, gw, gh, (ez2_fit)fit, &fitted)) {
            say(msg, n, "cannot fit the picture to %dx%d", gw, gh);
            return 0;
        }
        in = &fitted;
        w = gw;
        h = gh;
        how = fit == EZ2_FIT_CONTAIN ? ", contained" : fit == EZ2_FIT_COVER ? ", covered" : ", stretched";
    }
    strip_ext(drel, base, sizeof base);
    nold = ez2_asset_theme_textures(theme, rel, old, 4);
    if (w == gw) {
        snprintf(dst, sizeof dst, "%s/%s", theme, drel);
        ez2_vfs_makedirs(dst);
        ez2_io_rotate_backups(dst);
        if (bpp == 32) {
            ok = ez2_abm_write32(dst, in->rgba, w, h);
        } else {
            /* flattened on black: what a keyed 24-bit texture is */
            size_t px = (size_t)w * h, k;
            unsigned char *rgb = (unsigned char *)malloc(px * 3);
            ok = rgb != 0;
            for (k = 0; ok && k < px; k++) {
                unsigned a = in->rgba[k * 4 + 3];
                rgb[k * 3 + 0] = (unsigned char)(in->rgba[k * 4 + 0] * a / 255);
                rgb[k * 3 + 1] = (unsigned char)(in->rgba[k * 4 + 1] * a / 255);
                rgb[k * 3 + 2] = (unsigned char)(in->rgba[k * 4 + 2] * a / 255);
            }
            ok = ok && ez2_abm_write(dst, rgb, w, h);
            free(rgb);
        }
    } else {
        snprintf(dst, sizeof dst, "%s/%s.dds", theme, base);
        ez2_vfs_makedirs(dst);
        ez2_io_rotate_backups(dst);
        ok = ez2_dds_write(dst, in->rgba, w, h);
    }
    if (fitted.rgba)
        ez2_image_free(&fitted);
    if (!ok) {
        say(msg, n, "cannot write %s", dst);
        return 0;
    }
    /* one spelling per texture: a .dds would win over a new .abm */
    for (i = 0; i < nold; i++)
        if (strcmp(old[i], dst) && strcasecmp(old[i], dst))
            remove(old[i]);
    say(msg, n, "%s -> %s (%s%s)", rel, dst + strlen(theme) + 1,
        w != gw ? "BC3 .dds at 2x, the pack's form" : bpp == 32 ? "32-bit with its alpha" : "24-bit on black",
        how);
    return 1;
}

int ez2_asset_import_texture(const char *root, const char *theme, const char *rel,
                             const char *picture, int fit, char *msg, size_t n)
{
    ez2_image img;
    char err[600];
    int ok;
    if (!ez2_picture_load(picture, &img, err, sizeof err)) {
        say(msg, n, "%s", err);
        return 0;
    }
    ok = ez2_asset_import_image(root, theme, rel, &img, fit, msg, n);
    ez2_image_free(&img);
    return ok;
}

int ez2_asset_reset_texture(const char *theme, const char *rel, char *msg, size_t n)
{
    char mine[4][1024];
    int m = ez2_asset_theme_textures(theme, rel, mine, 4), i, gone = 0;
    for (i = 0; i < m; i++)
        remove_with_backups(mine[i], &gone);
    say(msg, n, "%s: %d theme files removed", rel, gone);
    return 1;
}

/* ---- a set of textures, in a zip or a folder ------------------------------------ */

static const char README[] =
    "Textures exported by the EZ2 theme editor.\n\n"
    "Each file is <game path>.png. Paint it at the SAME size (or exactly twice\n"
    "it, for a sharp HD copy) and import the whole zip (or folder) back in the\n"
    "editor: every file goes into your theme at its game path, in the game\n"
    "file's format.\n\n"
    "  24-bit textures come out with black keyed to transparent, the way the game\n"
    "  draws them; they are written back flattened on black.\n"
    "  32-bit textures keep their own alpha.\n"
    "  ADDITIVE textures are exported as they are: black is the transparency,\n"
    "  alpha is ignored - paint on black.\n"
    "  MASKS decide where the plate beside them shows: keep them black and white.\n\n";

typedef struct { char rel[1024]; char clip[1024]; } want_t;

static void want_add(want_t **w, int *n, const char *rel, const char *clip)
{
    int i;
    for (i = 0; i < *n; i++)
        if (!strcasecmp((*w)[i].rel, rel))
            return;
    *w = (want_t *)realloc(*w, (size_t)(*n + 1) * sizeof **w);
    snprintf((*w)[*n].rel, sizeof (*w)[*n].rel, "%s", rel);
    snprintf((*w)[*n].clip, sizeof (*w)[*n].clip, "%s", clip ? clip : "");
    (*n)++;
}

int ez2_asset_export_set(const char *root, const char *theme, const char *const *paths, int npaths,
                         const char *const *clips, int nclips, const char *dest, int folder,
                         char *msg, size_t n)
{
    want_t *want = 0;
    int nw = 0, i, done = 0, bad = 0;
    ez2_zip_w *z = 0;
    char tmp[1100], *notes = 0;
    size_t notes_n = 0;

    for (i = 0; i < npaths; i++) {
        char g[1100], drel[1100];
        if (ez2_asset_texture_file(root, paths[i], g, sizeof g) && ez2_asset_game_rel(root, g, drel, sizeof drel))
            want_add(&want, &nw, drel, 0);
    }
    for (i = 0; i < nclips; i++) {
        char file[1100], dir[1100];
        size_t bn = 0;
        unsigned char *b;
        ez2_str s;
        int L, t;
        if (!ci_resolve(root, clips[i], file, sizeof file) || !(b = ez2_file_read(file, &bn)))
            continue;
        dir_of(file, dir, sizeof dir);
        if (ez2_str_parse(b, bn, &s) == EZ2_STR_OK) {
            for (L = 0; L < s.layer_count; L++)
                for (t = 0; t < s.layers[L].texture_count; t++) {
                    char tf[1100], drel[1100];
                    if (ez2_asset_texture_file(dir, s.layers[L].textures[t], tf, sizeof tf) &&
                        ez2_asset_game_rel(root, tf, drel, sizeof drel))
                        want_add(&want, &nw, drel, clips[i]);
                }
            ez2_str_free(&s);
        }
        free(b);
    }
    if (!folder && !(z = ez2_zip_create(dest))) {
        say(msg, n, "cannot write %s", dest);
        free(want);
        return 0;
    }
    if (!scratch("export.png", tmp, sizeof tmp)) {
        say(msg, n, "no settings folder for scratch files");
        if (z) ez2_zip_close(z);
        free(want);
        return 0;
    }
    for (i = 0; i < nw; i++) {
        char out[2300], why[1200], note[1600], name[1100], g[1100];
        int gw = 0, gh = 0, bpp = 0, kind;
        size_t k;
        snprintf(name, sizeof name, "%s.png", want[i].rel);
        for (k = 0; name[k]; k++)
            if (name[k] == '\\') name[k] = '/';
        if (folder)
            snprintf(out, sizeof out, "%s/%s", dest, name);
        else
            snprintf(out, sizeof out, "%s", tmp);
        kind = ez2_asset_texture_kind(root, want[i].clip, want[i].rel);
        if (!ez2_asset_export_png(root, theme, want[i].rel, want[i].clip, kind == 0 ? -1 : 0, out, why, sizeof why)) {
            snprintf(note, sizeof note, "%s: %s\n", name, why);
            bad++;
        } else {
            if (z && !ez2_zip_add_file(z, name, out))
                bad++;
            else
                done++;
            if (ez2_asset_texture_file(root, want[i].rel, g, sizeof g))
                texture_header(g, &gw, &gh, &bpp);
            snprintf(note, sizeof note, "%s  %dx%d %d-bit%s\n", want[i].rel, gw, gh, bpp,
                     kind == 1 ? "  additive (black is transparent, no alpha)"
                     : kind == 2 ? "  mask (keep it black and white)" : "");
        }
        notes = (char *)realloc(notes, notes_n + strlen(note) + 1);
        memcpy(notes + notes_n, note, strlen(note) + 1);
        notes_n += strlen(note);
    }
    remove(tmp);
    {
        size_t rl = strlen(README);
        char *text = (char *)malloc(rl + notes_n + 1);
        memcpy(text, README, rl);
        if (notes_n)
            memcpy(text + rl, notes, notes_n);
        text[rl + notes_n] = 0;
        if (z) {
            ez2_zip_add(z, "README.txt", text, rl + notes_n);
            if (!ez2_zip_close(z)) {
                bad++;
                done = 0;
            }
        } else {
            char rp[1100];
            FILE *f;
            snprintf(rp, sizeof rp, "%s/README.txt", dest);
            ez2_vfs_makedirs(rp);
            if ((f = fopen(rp, "wb")) != 0) {
                fwrite(text, 1, rl + notes_n, f);
                fclose(f);
            }
        }
        free(text);
    }
    free(notes);
    free(want);
    say(msg, n, "%d textures exported to %s%s", done, dest, bad ? " (some could not be)" : "");
    return done;
}

typedef struct {
    const char *root, *theme;
    int fit, done, bad;
    char first_err[600];
} import_ctx;

/* the game path a file's name spells: <game path>.png, or the game path */
static int name_to_rel(const char *root, const char *name, char *rel, size_t n)
{
    char g[1100], stem[1100];
    if (ends_ci(name, ".png")) {
        snprintf(rel, n, "%.*s", (int)(strlen(name) - 4), name);
        if (ez2_asset_texture_file(root, rel, g, sizeof g))
            return 1;
    }
    strip_ext(name, stem, sizeof stem);
    snprintf(rel, n, "%s", name);
    if (ez2_asset_texture_file(root, rel, g, sizeof g))
        return 1;
    snprintf(rel, n, "%s.abm", stem);
    return ez2_asset_texture_file(root, rel, g, sizeof g);
}

static void import_one(import_ctx *c, const char *name, const char *file)
{
    char rel[1100], why[1200];
    if (!strcasecmp(leaf(name), "README.txt") || !strncmp(name, "__MACOSX", 8))
        return;
    if (!name_to_rel(c->root, name, rel, sizeof rel)) {
        if (!c->bad++)
            snprintf(c->first_err, sizeof c->first_err, "%s names no texture of the game", name);
        return;
    }
    if (ez2_asset_import_texture(c->root, c->theme, rel, file, c->fit, why, sizeof why))
        c->done++;
    else if (!c->bad++)
        snprintf(c->first_err, sizeof c->first_err, "%s", why);
}

static int zip_entry(const char *name, const unsigned char *data, size_t n, void *ctx)
{
    import_ctx *c = (import_ctx *)ctx;
    char tmp[1100], ext[16] = "";
    const char *dot = strrchr(leaf(name), '.');
    FILE *f;
    if (dot && strlen(dot) < sizeof ext)
        snprintf(ext, sizeof ext, "%s", dot);
    {
        char nm[64];
        snprintf(nm, sizeof nm, "import%s", ext);
        if (!scratch(nm, tmp, sizeof tmp))
            return 0;
    }
    if (!(f = fopen(tmp, "wb")))
        return 0;
    fwrite(data, 1, n, f);
    fclose(f);
    import_one(c, name, tmp);
    remove(tmp);
    return 1;
}

static void walk_import(import_ctx *c, const char *top, const char *rel)
{
    char full[2200];
    DIR *d;
    struct dirent *e;
    char **names = 0;
    int nn = 0, i;
    snprintf(full, sizeof full, "%s%s%s", top, rel[0] ? "/" : "", rel);
    if (!(d = opendir(full)))
        return;
    while ((e = readdir(d)) != 0) {
        if (e->d_name[0] == '.')
            continue;
        names = (char **)realloc(names, (size_t)(nn + 1) * sizeof *names);
        names[nn] = (char *)malloc(strlen(e->d_name) + 1);
        strcpy(names[nn++], e->d_name);
    }
    closedir(d);
    for (i = 0; i < nn; i++) {
        char r[2200], f[2400];
        snprintf(r, sizeof r, "%s%s%s", rel, rel[0] ? "/" : "", names[i]);
        snprintf(f, sizeof f, "%s/%s", top, r);
        if (is_dir(f))
            walk_import(c, top, r);
        else
            import_one(c, r, f);
        free(names[i]);
    }
    free(names);
}

int ez2_asset_import_set(const char *root, const char *theme, const char *src, int fit,
                         char *msg, size_t n)
{
    import_ctx c;
    memset(&c, 0, sizeof c);
    c.root = root;
    c.theme = theme;
    c.fit = fit;
    if (is_dir(src)) {
        walk_import(&c, src, "");
    } else {
        char err[600];
        if (ez2_zip_each(src, zip_entry, &c, err, sizeof err) < 0) {
            say(msg, n, "%s", err);
            return 0;
        }
    }
    if (!c.done && !c.bad)
        say(msg, n, "%s holds no <game path>.png", src);
    else
        say(msg, n, "%d textures imported%s%s%s", c.done, c.bad ? "; NOT imported: " : "",
            c.bad ? c.first_err : "", c.bad > 1 ? " (and more)" : "");
    return c.done;
}

/* ---- the frames a set of files makes --------------------------------------------- */

static int is_picture(const char *p)
{
    static const char *const ext[] = { ".png", ".jpg", ".jpeg", ".bmp", ".tga", ".tif", ".tiff",
                                       ".abm", ".dds", ".webp" };
    size_t i;
    for (i = 0; i < sizeof ext / sizeof *ext; i++)
        if (ends_ci(p, ext[i]))
            return 1;
    return 0;
}

typedef struct { char **files; int n; } flist;

static void flist_add(flist *l, const char *f)
{
    l->files = (char **)realloc(l->files, (size_t)(l->n + 1) * sizeof *l->files);
    l->files[l->n] = (char *)malloc(strlen(f) + 1);
    strcpy(l->files[l->n++], f);
}

static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static void flist_dir(flist *l, const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    flist here;
    int i;
    memset(&here, 0, sizeof here);
    while (d && (e = readdir(d)) != 0) {
        char p[2200];
        if (e->d_name[0] == '.')
            continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        if (is_file(p))
            flist_add(&here, p);
    }
    if (d)
        closedir(d);
    qsort(here.files, (size_t)here.n, sizeof *here.files, cmp_str);
    for (i = 0; i < here.n; i++) {
        if (!strcasecmp(leaf(here.files[i]), "README.txt"))
            continue;
        flist_add(l, here.files[i]);
        free(here.files[i]);
    }
    free(here.files);
}

static int zip_to_scratch(const char *name, const unsigned char *data, size_t n, void *ctx)
{
    flist *l = (flist *)ctx;
    char tmp[1100], nm[160], ext[16] = "";
    const char *dot = strrchr(leaf(name), '.');
    FILE *f;
    if (!strcasecmp(leaf(name), "README.txt") || !strncmp(name, "__MACOSX", 8))
        return 1;
    if (dot && strlen(dot) < sizeof ext)
        snprintf(ext, sizeof ext, "%s", dot);
    snprintf(nm, sizeof nm, "frames/%06d%s", l->n, ext);
    if (!scratch(nm, tmp, sizeof tmp) || !(f = fopen(tmp, "wb")))
        return 0;
    fwrite(data, 1, n, f);
    fclose(f);
    flist_add(l, tmp);
    return 1;
}

static int cmp_name(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

#ifdef EZ2_HAVE_VIDEO
static int video_frames(const char *path, int keep_from, int *want_src, int nwant, ez2_image *out,
                        int *count)
{
    ez2_video *v = 0;
    double t = 0;
    int k = 0, j;
    if (ez2_video_open(path, &v) != 0)
        return -1;
    while (ez2_video_advance(v, t) == 1) {
        int gi = keep_from + k;
        for (j = 0; out && j < nwant; j++)
            if (want_src[j] == gi) {
                int w = ez2_video_width(v), h = ez2_video_height(v);
                out[j].width = w;
                out[j].height = h;
                out[j].bpp = 32;
                out[j].rgba = (unsigned char *)malloc((size_t)w * h * 4);
                memcpy(out[j].rgba, ez2_video_pixels(v), (size_t)w * h * 4);
            }
        k++;
        t = ez2_video_time(v) + 1e-4;
    }
    ez2_video_close(v);
    *count = k;
    return 0;
}
#endif

ez2_image *ez2_asset_frames(const char *const *files, int nfiles, int want, int *count,
                            char *msg, size_t n)
{
    flist l;
    int *per = 0, total = 0, i, j, *src = 0, at;
    ez2_image *out = 0;
    char err[600];

    memset(&l, 0, sizeof l);
    *count = 0;
    /* folders and zips opened out; pictures in name order */
    {
        flist loose;
        memset(&loose, 0, sizeof loose);
        for (i = 0; i < nfiles; i++) {
            if (is_dir(files[i]))
                flist_dir(&l, files[i]);
            else if (ends_ci(files[i], ".zip")) {
                flist z;
                memset(&z, 0, sizeof z);
                if (ez2_zip_each(files[i], zip_to_scratch, &z, err, sizeof err) < 0) {
                    say(msg, n, "%s", err);
                    return 0;
                }
                for (j = 0; j < z.n; j++) { flist_add(&l, z.files[j]); free(z.files[j]); }
                free(z.files);
            } else {
                flist_add(&loose, files[i]);
            }
        }
        qsort(loose.files, (size_t)loose.n, sizeof *loose.files, cmp_name);
        for (i = 0; i < loose.n; i++) { flist_add(&l, loose.files[i]); free(loose.files[i]); }
        free(loose.files);
    }
    if (!l.n) {
        say(msg, n, "no pictures or video in what was given");
        return 0;
    }
    /* how many frames each makes */
    per = (int *)calloc((size_t)l.n, sizeof *per);
    for (i = 0; i < l.n; i++) {
        if (is_picture(l.files[i])) {
            per[i] = 1;
        } else {
#ifdef EZ2_HAVE_VIDEO
            if (video_frames(l.files[i], 0, 0, 0, 0, &per[i]) < 0 || per[i] == 0) {
                say(msg, n, "%s is neither a picture nor a video ffmpeg reads", l.files[i]);
                goto fail;
            }
#else
            say(msg, n, "%s: this build has no ffmpeg to read video with", l.files[i]);
            goto fail;
#endif
        }
        total += per[i];
    }
    if (want <= 0)
        want = total;
    /* resampled: output j shows source frame round(j * (total-1) / (want-1)) */
    src = (int *)malloc((size_t)want * sizeof *src);
    for (j = 0; j < want; j++)
        src[j] = want == total ? j : want == 1 ? 0 : (int)((double)j * (total - 1) / (want - 1) + 0.5);
    out = (ez2_image *)calloc((size_t)want, sizeof *out);
    for (i = 0, at = 0; i < l.n; at += per[i], i++) {
        if (is_picture(l.files[i])) {
            int first = -1;
            for (j = 0; j < want; j++)
                if (src[j] == at) {
                    if (first < 0) {
                        if (!ez2_picture_load(l.files[i], &out[j], err, sizeof err)) {
                            say(msg, n, "%s", err);
                            goto fail;
                        }
                        first = j;
                    } else {
                        size_t b = (size_t)out[first].width * out[first].height * 4;
                        out[j] = out[first];
                        out[j].rgba = (unsigned char *)malloc(b);
                        memcpy(out[j].rgba, out[first].rgba, b);
                    }
                }
        } else {
#ifdef EZ2_HAVE_VIDEO
            int k;
            video_frames(l.files[i], at, src, want, out, &k);
#endif
        }
    }
    for (j = 0; j < want; j++)
        if (!out[j].rgba) {
            say(msg, n, "frame %d could not be read", j + 1);
            goto fail;
        }
    say(msg, n, "%d frames from %d file%s%s", want, l.n, l.n == 1 ? "" : "s",
        want == total ? "" : " (resampled)");
    *count = want;
    free(per);
    free(src);
    for (i = 0; i < l.n; i++) free(l.files[i]);
    free(l.files);
    return out;
fail:
    if (out)
        ez2_asset_frames_free(out, want);
    free(per);
    free(src);
    for (i = 0; i < l.n; i++) free(l.files[i]);
    free(l.files);
    return 0;
}

void ez2_asset_frames_free(ez2_image *f, int count)
{
    int i;
    for (i = 0; f && i < count; i++)
        free(f[i].rgba);
    free(f);
}

/* ---- flipbooks ---------------------------------------------------------------------- */

typedef struct { int num; char rel[512]; } frame_t;

static int cmp_frame(const void *a, const void *b)
{
    return ((const frame_t *)a)->num - ((const frame_t *)b)->num;
}

int ez2_asset_run(const char *root, const char *first, char (*out)[512], int max)
{
    char g[1100], dir[1100], pre[512], dig[16], ext[64];
    DIR *d;
    struct dirent *e;
    frame_t *fr = 0;
    int nf = 0, i;

    if (!ez2_asset_texture_file(root, first, g, sizeof g) ||
        !ez2_tree_run_match(leaf(g), pre, sizeof pre, dig, sizeof dig, ext, sizeof ext))
        return 0;
    dir_of(g, dir, sizeof dir);
    if (!(d = opendir(dir)))
        return 0;
    while ((e = readdir(d)) != 0) {
        char p2[512], d2[16], e2[64], full[2200];
        if (!ez2_tree_run_match(e->d_name, p2, sizeof p2, d2, sizeof d2, e2, sizeof e2) ||
            strcasecmp(p2, pre) || strcasecmp(e2, ext))
            continue;
        snprintf(full, sizeof full, "%s/%s", dir, e->d_name);
        fr = (frame_t *)realloc(fr, (size_t)(nf + 1) * sizeof *fr);
        fr[nf].num = atoi(d2);
        if (!ez2_asset_game_rel(root, full, fr[nf].rel, sizeof fr[nf].rel))
            continue;
        nf++;
    }
    closedir(d);
    qsort(fr, (size_t)nf, sizeof *fr, cmp_frame);
    for (i = 0; i < nf && i < max; i++)
        snprintf(out[i], sizeof *out, "%s", fr[i].rel);
    free(fr);
    return nf < max ? nf : max;
}

int ez2_asset_import_run(const char *root, const char *theme, const char *first,
                         const char *const *files, int nfiles, int fit, char *msg, size_t n)
{
    static char run[4096][512];
    char g[1100], how[600];
    int nr = ez2_asset_run(root, first, run, 4096), gw, gh, bpp, count = 0, i;
    ez2_image *fr;

    if (!nr) {
        say(msg, n, "%s is not a numbered run of the game", first);
        return 0;
    }
    if (!ez2_asset_texture_file(root, run[0], g, sizeof g) || !texture_header(g, &gw, &gh, &bpp)) {
        say(msg, n, "cannot read %s", run[0]);
        return 0;
    }
    if (!(fr = ez2_asset_frames(files, nfiles, nr, &count, how, sizeof how))) {
        say(msg, n, "%s", how);
        return 0;
    }
    /* nothing is written until every frame fits */
    for (i = 0; i < count; i++) {
        int w = fr[i].width, h = fr[i].height;
        if ((w == gw && h == gh) || (w == gw * 2 && h == gh * 2))
            continue;
        if (fit < 0) {
            say(msg, n, "frame %d is %dx%d; the run's frames are %dx%d - nothing written. "
                "Pick a fit (contain, cover, stretch) to scale them.", i + 1, w, h, gw, gh);
            ez2_asset_frames_free(fr, count);
            return 0;
        }
        {
            ez2_image f;
            if (!ez2_picture_fit(&fr[i], gw, gh, (ez2_fit)fit, &f)) {
                say(msg, n, "cannot fit frame %d", i + 1);
                ez2_asset_frames_free(fr, count);
                return 0;
            }
            free(fr[i].rgba);
            fr[i] = f;
        }
    }
    for (i = 0; i < count; i++) {
        char why[1200];
        if (!ez2_asset_import_image(root, theme, run[i], &fr[i], fit, why, sizeof why)) {
            say(msg, n, "stopped at frame %d: %s", i + 1, why);
            ez2_asset_frames_free(fr, count);
            return 0;
        }
    }
    ez2_asset_frames_free(fr, count);
    say(msg, n, "%s -> %d frames of %s", how, nr, leaf(run[0]));
    return 1;
}

/* the leaf of a texture name without its extension, lower case */
static void stem_lower(const char *p, char *out, size_t n)
{
    size_t i;
    strip_ext(leaf(p), out, n);
    for (i = 0; out[i]; i++)
        out[i] = (char)tolower((unsigned char)out[i]);
}

int ez2_asset_still(const char *root, const char *theme, const char *first, const char *clip,
                    const char *picture, int fit, char *msg, size_t n)
{
    static char run[4096][512];
    int nr = ez2_asset_run(root, first, run, 4096), L, t, k, nlayers = 0, i;
    ez2_doc_clip d;
    char err[600], why[1200], stem[512], layers[128] = "";

    if (!nr) {
        say(msg, n, "%s is not a numbered run of the game", first);
        return 0;
    }
    if (!clip || !clip[0]) {
        say(msg, n, "which clip flips through this run?");
        return 0;
    }
    if (!ez2_doc_clip_open(&d, root, clip, err, sizeof err)) {
        say(msg, n, "cannot read the clip %s: %s", clip, err);
        return 0;
    }
    for (L = 0; L < d.str.layer_count; L++) {
        ez2_str_layer *la = &d.str.layers[L];
        int hits = 0;
        for (t = 0; t < la->texture_count; t++) {
            char s[512];
            stem_lower(la->textures[t], s, sizeof s);
            for (i = 0; i < nr; i++) {
                char r[512];
                stem_lower(run[i], r, sizeof r);
                if (!strcmp(r, s)) { hits++; break; }
            }
        }
        if (!la->texture_count || hits <= la->texture_count / 2)
            continue;
        nlayers++;
        snprintf(layers + strlen(layers), sizeof layers - strlen(layers), "%s%d", nlayers > 1 ? " " : "", L);
    }
    if (!nlayers) {
        say(msg, n, "no layer of %s flips through %s", clip, leaf(run[0]));
        ez2_doc_clip_close(&d);
        return 0;
    }
    if (!ez2_asset_import_texture(root, theme, run[0], picture, fit, why, sizeof why)) {
        say(msg, n, "%s", why);
        ez2_doc_clip_close(&d);
        return 0;
    }
    strip_ext(leaf(run[0]), stem, sizeof stem);
    for (L = 0; L < d.str.layer_count; L++) {
        ez2_str_layer *la = &d.str.layers[L];
        int hits = 0;
        for (t = 0; t < la->texture_count; t++) {
            char s[512];
            stem_lower(la->textures[t], s, sizeof s);
            for (i = 0; i < nr; i++) {
                char r[512];
                stem_lower(run[i], r, sizeof r);
                if (!strcmp(r, s)) { hits++; break; }
            }
        }
        if (!la->texture_count || hits <= la->texture_count / 2)
            continue;
        la->texture_count = 1;
        snprintf(la->textures[0], sizeof la->textures[0], "%s.bmp", stem);
        for (k = 0; k < la->key_count; k++) {
            la->keys[k].texture_id = 0;
            la->keys[k].anim_type = 0;          /* a still: no cell cycling */
        }
    }
    ez2_doc_clip_changed(&d);
    if (!ez2_io_save(&d, theme, err, sizeof err)) {
        say(msg, n, "%s; the clip could not be saved: %s", why, err);
        ez2_doc_clip_close(&d);
        return 0;
    }
    ez2_doc_clip_close(&d);
    say(msg, n, "%s; %s layers %s now show that one picture", why, leaf(clip), layers);
    return 1;
}

int ez2_asset_reset_run(const char *root, const char *theme, const char *first, const char *clip,
                        char *msg, size_t n)
{
    static char run[4096][512];
    int nr = ez2_asset_run(root, first, run, 4096), i, gone = 0;
    for (i = 0; i < nr; i++) {
        char mine[4][1024];
        int m = ez2_asset_theme_textures(theme, run[i], mine, 4), k;
        for (k = 0; k < m; k++)
            remove_with_backups(mine[k], &gone);
    }
    /* the clip a still rewrote goes too: one texture, the run's first */
    if (clip && clip[0] && nr) {
        ez2_doc_clip d;
        char err[600], json[2300], bin[2300], s0[512];
        if (ez2_doc_clip_open(&d, root, clip, err, sizeof err)) {
            int L, still = 0;
            stem_lower(run[0], s0, sizeof s0);
            for (L = 0; L < d.str.layer_count; L++) {
                char s[512];
                if (d.str.layers[L].texture_count != 1)
                    continue;
                stem_lower(d.str.layers[L].textures[0], s, sizeof s);
                still |= !strcmp(s, s0);
            }
            ez2_io_targets(&d, theme, json, sizeof json, bin, sizeof bin);
            if (still && d.from_theme && is_file(json))
                remove_with_backups(json, &gone);
            ez2_doc_clip_close(&d);
        }
    }
    say(msg, n, "%s: %d theme files removed", leaf(first), gone);
    return 1;
}

/* ---- movies ------------------------------------------------------------------------ */

static int movie_dest(const char *root, const char *theme, const char *rel, char *out, size_t n)
{
    char g[1100], drel[1100], base[1100];
    if (!ends_ci(rel, ".spv") || !ci_resolve(root, rel, g, sizeof g) || !is_file(g) ||
        !ez2_asset_game_rel(root, g, drel, sizeof drel))
        return 0;
    strip_ext(drel, base, sizeof base);
    snprintf(out, n, "%s/%s.mp4", theme, base);
    return 1;
}

int ez2_asset_movie_file(const char *root, const char *theme, const char *rel, char *out, size_t n)
{
    char base[1100], mp4[1100];
    strip_ext(rel, base, sizeof base);
    snprintf(mp4, sizeof mp4, "%s.mp4", base);
    if (theme && theme[0] && ci_resolve(theme, mp4, out, n) && is_file(out))
        return 1;
    return ci_resolve(root, rel, out, n) && is_file(out);
}

int ez2_asset_import_movie(const char *root, const char *theme, const char *rel,
                           const char *const *files, int nfiles, int fps, char *msg, size_t n)
{
    char dst[2300], out[400];
    if (!theme || !theme[0]) {
        say(msg, n, "no theme to write into");
        return 0;
    }
    if (!movie_dest(root, theme, rel, dst, sizeof dst)) {
        say(msg, n, "%s is not a movie of the game (a .spv)", rel);
        return 0;
    }
    ez2_vfs_makedirs(dst);
    if (fps <= 0)
        fps = 60;
#ifdef EZ2_HAVE_VIDEO
    if (nfiles == 1 && !is_picture(files[0]) && !ends_ci(files[0], ".zip") && !is_dir(files[0])) {
        ez2_video *v = 0;
        if (ez2_video_open(files[0], &v) == 0) {
            char codec[64], pix[64];
            int playable;
            snprintf(codec, sizeof codec, "%s", ez2_video_codec(v));
            snprintf(pix, sizeof pix, "%s", ez2_video_pixfmt(v));
            ez2_video_close(v);
            playable = (!strcmp(codec, "h264") || !strcmp(codec, "mpeg4") || !strcmp(codec, "vp8") ||
                        !strcmp(codec, "vp9")) &&
                       (!strcmp(pix, "yuv420p") || !strcmp(pix, "yuvj420p")) &&
                       (ends_ci(files[0], ".mp4") || ends_ci(files[0], ".m4v") || ends_ci(files[0], ".mov"));
            if (playable) {
                if (!copy_file(files[0], dst)) {
                    say(msg, n, "cannot write %s", dst);
                    return 0;
                }
                say(msg, n, "%s -> %s (copied, %s %s)", rel, dst + strlen(theme) + 1, codec, pix);
                return 1;
            }
            {
                const char *args[] = { "ffmpeg", "-v", "error", "-y", "-i", files[0], "-c:v", "libx264",
                                       "-preset", "medium", "-crf", "18", "-pix_fmt", "yuv420p", "-an",
                                       dst, 0 };
                if (run_ffmpeg(args, out, sizeof out) != 0) {
                    say(msg, n, "ffmpeg could not re-encode it: %s", out);
                    return 0;
                }
            }
            say(msg, n, "%s -> %s (re-encoded from %s/%s to h264 yuv420p)", rel, dst + strlen(theme) + 1,
                codec, pix);
            return 1;
        }
    }
#endif
    {
        /* pictures: encoded at `fps`, even dimensions (h264 wants them) */
        int count = 0, i, w, h;
        char how[600], seq[1100], pat[1200], fr[32];
        ez2_image *pics = ez2_asset_frames(files, nfiles, 0, &count, how, sizeof how);
        if (!pics) {
            say(msg, n, "%s", how);
            return 0;
        }
        w = pics[0].width & ~1;
        h = pics[0].height & ~1;
        if (!scratch("movie/f000000.png", seq, sizeof seq)) {
            ez2_asset_frames_free(pics, count);
            return 0;
        }
        dir_of(seq, pat, sizeof pat);
        for (i = 0; i < count; i++) {
            char f[1300];
            ez2_image e;
            snprintf(f, sizeof f, "%s/f%06d.png", pat, i);
            if (ez2_picture_fit(&pics[i], w, h, EZ2_FIT_STRETCH, &e)) {
                save_png(&e, f);
                ez2_image_free(&e);
            }
        }
        ez2_asset_frames_free(pics, count);
        snprintf(seq, sizeof seq, "%s/f%%06d.png", pat);
        snprintf(fr, sizeof fr, "%d", fps);
        {
            const char *args[] = { "ffmpeg", "-v", "error", "-y", "-framerate", fr, "-i", seq, "-c:v",
                                   "libx264", "-preset", "medium", "-crf", "18", "-pix_fmt", "yuv420p",
                                   dst, 0 };
            int rc = run_ffmpeg(args, out, sizeof out);
            for (i = 0; i < count; i++) {
                char f[1300];
                snprintf(f, sizeof f, "%s/f%06d.png", pat, i);
                remove(f);
            }
            if (rc != 0) {
                say(msg, n, "ffmpeg could not encode the pictures: %s", out);
                return 0;
            }
        }
        say(msg, n, "%s -> %s (%s, encoded at %d fps, %dx%d)", rel, dst + strlen(theme) + 1, how, fps, w, h);
        return 1;
    }
}

int ez2_asset_have_ffmpeg(void)
{
    static int have = -1;
    if (have < 0) {
        const char *args[] = { "ffmpeg", "-v", "error", "-version", 0 };
        char out[64];
        have = run_ffmpeg(args, out, sizeof out) == 0;
    }
    return have;
}

int ez2_asset_reset_movie(const char *root, const char *theme, const char *rel, char *msg, size_t n)
{
    char base[1100], mp4[1100], f[1100];
    int gone = 0;
    (void)root;
    strip_ext(rel, base, sizeof base);
    snprintf(mp4, sizeof mp4, "%s.mp4", base);
    if (theme && theme[0] && ci_resolve(theme, mp4, f, sizeof f) && is_file(f))
        remove_with_backups(f, &gone);
    say(msg, n, "%s: %d theme files removed", leaf(rel), gone);
    return 1;
}

/* ---- sounds ------------------------------------------------------------------------ */

static int sound_in(const char *root, const char *rel, char *out, size_t n)
{
    char base[1100], alt[1100];
    if (ci_resolve(root, rel, out, n) && is_file(out))
        return 1;
    strip_ext(rel, base, sizeof base);
    if (ends_ci(rel, ".wav"))
        snprintf(alt, sizeof alt, "%s.ssf", base);
    else if (ends_ci(rel, ".ssf"))
        snprintf(alt, sizeof alt, "%s.wav", base);
    else
        return 0;
    return ci_resolve(root, alt, out, n) && is_file(out);
}

int ez2_asset_sound_file(const char *root, const char *theme, const char *rel, char *out, size_t n)
{
    if (theme && theme[0] && sound_in(theme, rel, out, n))
        return 1;
    return sound_in(root, rel, out, n);
}

int ez2_asset_export_wav(const char *root, const char *theme, const char *rel, const char *wav,
                         char *msg, size_t n)
{
    char f[1100];
    size_t bn = 0;
    unsigned char *b;
    ez2_ssf s;
    int ok;
    if (!ez2_asset_sound_file(root, theme, rel, f, sizeof f)) {
        say(msg, n, "no sound %s", rel);
        return 0;
    }
    if (ends_ci(f, ".wav")) {
        ok = copy_file(f, wav);
    } else {
        b = ez2_file_read(f, &bn);
        ok = b && ez2_ssf_parse(b, bn, &s) == EZ2_SSF_OK && ez2_ssf_write_wav(&s, wav);
        free(b);
    }
    say(msg, n, ok ? "%s -> %s" : "cannot export %s to %s", rel, wav);
    return ok;
}

int ez2_asset_import_sound(const char *root, const char *theme, const char *rel, const char *file,
                           char *msg, size_t n)
{
    char g[1100], drel[1100], base[1100], dst[2300], alt[2300], why[300] = "";
    size_t bn = 0, on = 0;
    unsigned char *b, *out = 0;
    const char *how = "";
    ez2_ssf s;

    if (!theme || !theme[0]) {
        say(msg, n, "no theme to write into");
        return 0;
    }
    if (!sound_in(root, rel, g, sizeof g) || (!ends_ci(g, ".ssf") && !ends_ci(g, ".wav")) ||
        !ez2_asset_game_rel(root, g, drel, sizeof drel)) {
        say(msg, n, "%s is not a sound of the game - a theme replaces files, it does not add them", rel);
        return 0;
    }
    strip_ext(drel, base, sizeof base);
    snprintf(dst, sizeof dst, "%s/%s.ssf", theme, base);
    if (!(b = ez2_file_read(file, &bn))) {
        say(msg, n, "cannot read %s", file);
        return 0;
    }
    if (ez2_ssf_from_wav(b, bn, &out, &on, why, sizeof why) != EZ2_SSF_OK) {
#ifdef EZ2_HAVE_VIDEO
        short *pcm = 0;
        size_t frames = 0;
        if (!ez2_audio_decode(file, &pcm, &frames)) {
            say(msg, n, "%s: %s, and ffmpeg cannot read it either", file, why);
            free(b);
            return 0;
        }
        ez2_vfs_makedirs(dst);
        ez2_io_rotate_backups(dst);
        if (!ez2_ssf_write(dst, 2, 44100, 16, (const unsigned char *)pcm, frames * 4)) {
            say(msg, n, "cannot write %s", dst);
            free(pcm);
            free(b);
            return 0;
        }
        free(pcm);
        how = " (decoded by ffmpeg)";
#else
        say(msg, n, "%s: %s (this build has no ffmpeg for other formats)", file, why);
        free(b);
        return 0;
#endif
    } else {
        FILE *f;
        ez2_vfs_makedirs(dst);
        ez2_io_rotate_backups(dst);
        f = fopen(dst, "wb");
        if (!f || fwrite(out, 1, on, f) != on) {
            if (f) fclose(f);
            say(msg, n, "cannot write %s", dst);
            free(out);
            free(b);
            return 0;
        }
        fclose(f);
        free(out);
    }
    free(b);
    /* the port resolves the .ssf; a stray .wav in the theme would confuse the diff */
    snprintf(alt, sizeof alt, "%s/%s.wav", theme, base);
    remove(alt);
    {
        size_t dn = 0;
        unsigned char *d = ez2_file_read(dst, &dn);
        if (d && ez2_ssf_parse(d, dn, &s) == EZ2_SSF_OK)
            say(msg, n, "%s -> %s (%d ch, %d Hz, %.1f s)%s", rel, dst + strlen(theme) + 1, s.channels,
                s.sample_rate, ez2_ssf_seconds(&s), how);
        else
            say(msg, n, "%s -> %s%s", rel, dst + strlen(theme) + 1, how);
        free(d);
    }
    return 1;
}

int ez2_asset_reset_sound(const char *theme, const char *rel, char *msg, size_t n)
{
    static const char *const ext[] = { ".ssf", ".wav" };
    char base[1100], p[1100], f[1100];
    int i, gone = 0;
    strip_ext(rel, base, sizeof base);
    for (i = 0; i < 2 && theme && theme[0]; i++) {
        snprintf(p, sizeof p, "%s%s", base, ext[i]);
        if (ci_resolve(theme, p, f, sizeof f) && is_file(f))
            remove_with_backups(f, &gone);
    }
    say(msg, n, "%s: %d theme files removed", leaf(rel), gone);
    return 1;
}

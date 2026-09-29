/* A clip and a scene from memory (EZ2EDIT-ROADMAP.md P3), and a real clip
 * through the offscreen canvas (P2).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * THE EDITOR NEVER WRITES A SCRATCH FILE, so what it draws from its own
 * copy of a clip must be what the game draws from the file. For the clip in
 * EZ2_STR, at three frames, into offscreen targets:
 *
 *   - opened from its file and from its parsed struct: identical;
 *   - the struct's frame in the window and in a target: identical (P2's
 *     promise, on the game's own art and combiners this time);
 *   - one layer moved 40 px and swapped in by reload_str, against the same
 *     edited struct opened fresh: identical, and different from before -
 *     the reload adopted the old textures and still drew the edit.
 *
 * And the scene in EZ2_SCR from its file and from its struct at three
 * times: identical.
 *
 * And the draw list in memory (P6): a pass's quads read back with
 * ezDrawListGet, the same whether the pass went to the window or to a
 * target (the corners are canvas pixels, never the flipped target's), the
 * same as ezDrawListWrite's file, and tagged with the clip - or, in a
 * scene, with the record (`scr:SECTION:RECORD:NAME`) - that drew them.
 *
 * Needs the game (EZ2_ROOT, EZ2_STR, EZ2_SCR); skips (77) without it under
 * EZ2_SKIP_IF_ABSENT, as the other bga tests do.
 */
#include "../platform/platform.h"
#include "../scene/bga.h"
#include "../ez2/str.h"
#include "../ez2/scr.h"
#include "../ez2/file.h"

#include <SDL3/SDL.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
static char g_dir[1024];
static int g_shots;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

static SDL_Surface *shoot(void)
{
    char path[1100];
    SDL_Surface *s, *c;

    snprintf(path, sizeof path, "%s/shot%03d.bmp", g_dir, g_shots++);
    if (!ezScreenShot(path))
        return 0;
    s = SDL_LoadBMP(path);
    SDL_RemovePath(path);
    if (!s)
        return 0;
    c = SDL_ConvertSurface(s, SDL_PIXELFORMAT_ABGR8888);
    SDL_DestroySurface(s);
    return c;
}

/* the number of pixels that differ, or -1 when a shot is missing or the
 * sizes disagree */
static long diff(SDL_Surface *a, SDL_Surface *b)
{
    long n = 0;
    int y;

    if (!a || !b || a->w != b->w || a->h != b->h)
        return -1;
    for (y = 0; y < a->h; y++) {
        const Uint32 *pa = (const Uint32 *)((const Uint8 *)a->pixels + (size_t)y * a->pitch);
        const Uint32 *pb = (const Uint32 *)((const Uint8 *)b->pixels + (size_t)y * b->pitch);
        int x;
        for (x = 0; x < a->w; x++)
            n += pa[x] != pb[x];
    }
    return n;
}

static long lit(SDL_Surface *s)
{
    long n = 0;
    int y;

    if (!s)
        return 0;
    for (y = 0; y < s->h; y++) {
        const Uint32 *p = (const Uint32 *)((const Uint8 *)s->pixels + (size_t)y * s->pitch);
        int x;
        for (x = 0; x < s->w; x++)
            n += (p[x] & 0x00ffffffu) != 0;
    }
    return n;
}

static void same(SDL_Surface *a, SDL_Surface *b, const char *what)
{
    long d = diff(a, b);

    if (d > 0) {
        int y, shown = 0;
        printf("      %s: %ld pixels differ\n", what, d);
        for (y = 0; y < a->h && shown < 6; y++) {
            const Uint8 *pa = (const Uint8 *)a->pixels + (size_t)y * a->pitch;
            const Uint8 *pb = (const Uint8 *)b->pixels + (size_t)y * b->pitch;
            int x;
            for (x = 0; x < a->w && shown < 6; x++)
                if (memcmp(pa + x * 4, pb + x * 4, 4)) {
                    printf("        (%d,%d) %d,%d,%d vs %d,%d,%d\n", x, y,
                           pa[x*4], pa[x*4+1], pa[x*4+2], pb[x*4], pb[x*4+1], pb[x*4+2]);
                    shown++;
                }
        }
    }
    check(d == 0, what);
}

/* one clip frame into the target, or the window when t is 0 */
static SDL_Surface *clip_shot(EzCanvasTarget *t, ez2_bga_clip *c, int frame)
{
    SDL_Surface *s;

    if (t) {
        if (!ezCanvasTargetBegin(t, 640, 480))
            return 0;
    } else {
        ezSetOutputRect(0);
        ezFillRect(0, 0, 0, 0, 0xff000000);
    }
    ez2_bga_clip_draw(c, frame);
    s = shoot();
    if (t)
        ezCanvasTargetEnd();
    return s;
}

static SDL_Surface *scene_shot(EzCanvasTarget *t, ez2_bga *b, double seconds)
{
    SDL_Surface *s;

    if (!ezCanvasTargetBegin(t, 640, 480))
        return 0;
    ez2_bga_draw(b, seconds);
    s = shoot();
    ezCanvasTargetEnd();
    return s;
}

static int load_str(const char *path, ez2_str *out)
{
    size_t n = 0;
    unsigned char *bytes = ez2_file_read(path, &n);
    int ok;

    if (!bytes)
        return 0;
    ok = ez2_str_parse(bytes, n, out) == EZ2_STR_OK;
    free(bytes);
    return ok;
}

static int load_scr(const char *path, ez2_scr *out)
{
    size_t n = 0;
    unsigned char *bytes = ez2_file_read(path, &n);
    int ok;

    if (!bytes)
        return 0;
    ok = ez2_scr_parse(bytes, n, out) == EZ2_SCR_OK;
    free(bytes);
    return ok;
}

static void test_clip(const char *path, EzCanvasTarget *t)
{
    ez2_str s, s2;
    ez2_bga_clip *cf, *cm, *ce;
    int frames, f[3], i, L, moved = -1;
    SDL_Surface *a, *b, *w, *c, *d;
    char what[160];

    if (!load_str(path, &s)) {
        check(0, "the clip parses");
        return;
    }
    cf = ez2_bga_clip_open(path);
    cm = ez2_bga_clip_open_str(&s, path);
    check(cf && cm, "the clip opens from its file and from its struct");
    if (!cf || !cm)
        return;
    frames = ez2_bga_clip_frames(cf);
    check(frames == ez2_bga_clip_frames(cm), "both say the same length");
    f[0] = 0; f[1] = frames / 3; f[2] = frames * 2 / 3;

    for (i = 0; i < 3; i++) {
        a = clip_shot(t, cf, f[i]);
        b = clip_shot(t, cm, f[i]);
        w = clip_shot(0, cm, f[i]);
        if (i == 1)
            printf("      frame %d: %ld lit pixels\n", f[i], lit(a));
        snprintf(what, sizeof what, "frame %d: from memory = from the file", f[i]);
        same(a, b, what);
        snprintf(what, sizeof what, "frame %d: the target = the window", f[i]);
        same(b, w, what);
        SDL_DestroySurface(a); SDL_DestroySurface(b); SDL_DestroySurface(w);
    }
    check(ez2_bga_clip_frames(cm) > 0, "the clip has frames");

    /* the edit: a layer that draws at the middle frame, moved 40 px right
     * at every key (row 0 is the clear colour, as ez2bga's boxes say) */
    for (L = 1; L < s.layer_count && moved < 0; L++) {
        ez2_str_key k;
        int tw = 0, th = 0;
        if (ez2_bga_clip_row(cm, f[1], L, &k, &tw, &th))
            moved = L;
    }
    check(moved > 0, "a layer draws at the middle frame");
    if (moved > 0 && ez2_str_copy(&s, &s2) == EZ2_STR_OK) {
        int k;
        for (k = 0; k < s2.layers[moved].key_count; k++)
            if (s2.layers[moved].keys[k].frametype == 0)   /* keyframes; deltas stay */
                s2.layers[moved].keys[k].pos[0] += 40.0f;
        b = clip_shot(t, cm, f[1]);
        check(ez2_bga_clip_reload_str(cm, &s2), "reload_str takes the edit");
        c = clip_shot(t, cm, f[1]);
        ce = ez2_bga_clip_open_str(&s2, path);
        d = ce ? clip_shot(t, ce, f[1]) : 0;
        printf("      layer %d moved: %ld pixels changed\n", moved, diff(b, c));
        check(diff(b, c) > 0, "the edit shows");
        same(c, d, "the reloaded clip = the edited clip opened fresh");
        SDL_DestroySurface(b); SDL_DestroySurface(c); SDL_DestroySurface(d);
        ez2_bga_clip_free(ce);
        ez2_str_free(&s2);
    }
    ez2_bga_clip_free(cf);
    ez2_bga_clip_free(cm);
    ez2_str_free(&s);
}

static void test_scene(const char *path, EzCanvasTarget *t)
{
    static const double at[3] = { 1.0, 5.0, 20.0 };
    ez2_scr scr;
    ez2_bga *bf = 0, *bm = 0;
    SDL_Surface *a, *b;
    char what[160];
    int i;

    if (!load_scr(path, &scr)) {
        check(0, "the scene parses");
        return;
    }
    check(ez2_bga_open_file(path, &bf) == EZ2_BGA_OK &&
          ez2_bga_open_scr(&scr, path, &bm) == EZ2_BGA_OK,
          "the scene opens from its file and from its struct");
    for (i = 0; bf && bm && i < 3; i++) {
        a = scene_shot(t, bf, at[i]);
        b = scene_shot(t, bm, at[i]);
        if (i == 2)
            printf("      %.0f s: %ld lit pixels, %d sections drew\n", at[i], lit(a),
                   ez2_bga_drawn(bm));
        snprintf(what, sizeof what, "scene at %.0f s: from memory = from the file", at[i]);
        same(a, b, what);
        SDL_DestroySurface(a); SDL_DestroySurface(b);
    }
    ez2_bga_close(bf);
    ez2_bga_close(bm);
    ez2_scr_free(&scr);
}

/* the pass's notes, copied out (they last only until the next draw) */
static int notes_of(EzDrawNote **copy)
{
    const EzDrawNote *d = 0;
    int n = ezDrawListGet(&d);

    *copy = 0;
    if (n > 0) {
        *copy = (EzDrawNote *)malloc((size_t)n * sizeof **copy);
        memcpy(*copy, d, (size_t)n * sizeof **copy);
    }
    return n;
}

static void test_drawlist(const char *str_path, const char *scr_path, EzCanvasTarget *t)
{
    ez2_bga_clip *c = ez2_bga_clip_open(str_path);
    ez2_bga *b = 0;
    EzDrawNote *tn = 0, *wn = 0;
    const EzDrawNote *d = 0;
    char file[1100], line[1024];
    FILE *f;
    int nt, nw, i, lines = 0, tagged = 1, scr_tagged = 1, frame;

    if (!c) {
        check(0, "draw list: the clip opens");
        return;
    }
    frame = ez2_bga_clip_frames(c) / 3;
    ezDrawListEnable(1);

    ezCanvasTargetBegin(t, 640, 480);
    ezDrawListClear();
    ez2_bga_clip_draw(c, frame);
    nt = notes_of(&tn);
    snprintf(file, sizeof file, "%s/draws.jsonl", g_dir);
    check(ezDrawListWrite(file), "draw list: the pass writes as a file too");
    ezCanvasTargetEnd();
    ezDrawListClear();
    check(ezDrawListGet(&d) == 0, "draw list: Clear empties it");

    ezSetOutputRect(0);
    ezFillRect(0, 0, 0, 0, 0xff000000);
    ez2_bga_clip_draw(c, frame);
    nw = notes_of(&wn);

    printf("      frame %d: %d quads in the target, %d in the window\n", frame, nt, nw);
    check(nt > 0, "draw list: a clip frame's quads are kept");
    check(nt == nw && (nt == 0 || !memcmp(tn, wn, (size_t)nt * sizeof *tn)),
          "draw list: the target's notes are the window's (canvas pixels, not the flip)");
    for (i = 0; i < nt; i++)
        if (!tn[i].tex[0] || !tn[i].clip[0] || strcmp(tn[i].clip, tn[0].clip) != 0)
            tagged = 0;
    check(tagged, "draw list: every quad names its texture and the clip");
    if (nt > 0)
        printf("      tagged \"%s\", first texture \"%s\"\n", tn[0].clip, tn[0].tex);
    f = fopen(file, "r");
    while (f && fgets(line, sizeof line, f))
        lines++;
    if (f)
        fclose(f);
    remove(file);
    check(lines == nt, "draw list: Get and the file agree on the count");

    if (ez2_bga_open_file(scr_path, &b) == EZ2_BGA_OK) {
        EzDrawNote *sn = 0;
        int ns;
        ezCanvasTargetBegin(t, 640, 480);
        ezDrawListClear();
        ez2_bga_draw(b, 20.0);
        ns = notes_of(&sn);
        ezCanvasTargetEnd();
        for (i = 0; i < ns; i++)
            if (strncmp(sn[i].clip, "scr:", 4) != 0)
                scr_tagged = 0;
        printf("      scene at 20 s: %d quads%s%s\n", ns, ns ? ", first from " : "", ns ? sn[0].clip : "");
        check(ns > 0 && scr_tagged, "draw list: a scene's quads name the record that drew them");
        free(sn);
        ez2_bga_close(b);
    }
    ezDrawListEnable(0);
    free(tn);
    free(wn);
    ez2_bga_clip_free(c);
}

int main(void)
{
    const char *root = getenv("EZ2_ROOT"), *str = getenv("EZ2_STR");
    const char *scr = getenv("EZ2_SCR"), *tmp = getenv("TMPDIR");
    EzCanvasTarget *t;

    if (!root || !str || !scr || !root[0] || !str[0] || !scr[0]) {
        printf("SKIP: EZ2_ROOT, EZ2_STR and EZ2_SCR name the game's files\n");
        return getenv("EZ2_SKIP_IF_ABSENT") ? 77 : 1;
    }
    if (!ezPlatformInit(640, 480, 0)) {
        printf("SKIP: no GL 3.3 context here\n");
        return 77;
    }
    ezSetAssetRoot(root);
    snprintf(g_dir, sizeof g_dir, "%s/ez2_clipmem_%d", tmp && tmp[0] ? tmp : "/tmp",
             (int)SDL_GetTicks());
    SDL_CreateDirectory(g_dir);

    t = ezCanvasTargetNew();
    test_clip(str, t);
    test_scene(scr, t);
    test_drawlist(str, scr, t);
    ezCanvasTargetFree(t);

    SDL_RemovePath(g_dir);
    ezPlatformShutdown();
    printf(failures ? "\nFAILED (%d)\n" : "\nPASSED\n", failures);
    return failures ? 1 : 0;
}

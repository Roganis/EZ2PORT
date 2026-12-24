/* THE TEXTURE PREFETCH (platform/platform.h, ezTexturePrefetch): what the
 * thread made is what a plain load makes, pixel for pixel - text plates, a
 * plate over its art, keyed bitmaps, a missing file - and the words, the
 * themes and the list may change under it at any moment.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Its own small tree in TMPDIR; needs no game. Headless with
 * SDL_VIDEODRIVER=offscreen; skips (77) where no GL 3.3 context can be made. */
#include "../platform/platform.h"
#include "../ez2/abm.h"
#include "../ez2/textspec.h"
#include "../ez2/theme.h"
#include "../ez2/ttf.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define N 40                    /* files: four kinds in turn */

static int failures;
static char g_dir[1024];
static char g_name[N][64];
static const char *g_list[N];

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

static void put(const char *name, const char *text)
{
    char p[1400];
    FILE *f;

    snprintf(p, sizeof p, "%s/%s", g_dir, name);
    f = fopen(p, "wb");
    if (f) {
        fputs(text, f);
        fclose(f);
    }
}

static void tree(void)
{
    static char manifest[16384];
    unsigned char px[64 * 32 * 3];
    char p[1400];
    int i, k, o;

    snprintf(p, sizeof p, "%s/system/songname", g_dir);
    SDL_CreateDirectory(p);
    snprintf(p, sizeof p, "%s/theme/system/songname", g_dir);
    SDL_CreateDirectory(p);
    o = snprintf(manifest, sizeof manifest,
                 "[fonts]\nbold = %s/third_party/fonts/Roboto-Bold.ttf\n"
                 "light = %s/third_party/fonts/FiraSans-Light.ttf\n",
                 EZ2_SOURCE_DIR, EZ2_SOURCE_DIR);
    for (i = 0; i < N; i++) {
        /* the game's spelling, which is not the disk's */
        snprintf(g_name[i], sizeof g_name[i], "System\\SongName\\s%02d.bmp", i);
        g_list[i] = g_name[i];
        for (k = 0; k < 64 * 32; k++) {
            px[k * 3 + 0] = (unsigned char)(k % 5 ? k * 7 + i * 31 : 0);
            px[k * 3 + 1] = (unsigned char)(k % 5 ? k * 3 + i * 17 : 0);
            px[k * 3 + 2] = (unsigned char)(k % 5 ? k + i : 0);
        }
        snprintf(p, sizeof p, "%s/system/songname/s%02d.abm", g_dir, i);
        if (i % 4 != 3)                         /* kind 3 has no file */
            ez2_abm_write(p, px, 64, 32);
        snprintf(p, sizeof p, "%s/theme/system/songname/s%02d.abm", g_dir, i);
        if (i % 4 == 0) {                       /* kind 0: a theme's copy too */
            memset(px, 200, sizeof px);
            ez2_abm_write(p, px, 64, 32);
        }
        if (i % 4 == 1)                         /* kind 1: words alone */
            o += snprintf(manifest + o, sizeof manifest - (size_t)o,
                          "[system/songname/s%02d.abm]\nsize = 64,32\n"
                          "line = t | 32,20,9 | %s | ffffff | center\n",
                          i, i % 8 == 1 ? "bold" : "light");
        if (i % 4 == 2)                         /* kind 2: words over the art */
            o += snprintf(manifest + o, sizeof manifest - (size_t)o,
                          "[system/songname/s%02d.abm]\nsize = 64,32\nbase = pack\n"
                          "line = t | 4,20,9 | bold | ff8000 | left\n", i);
    }
    put("manifest.ini", manifest);
    put("strings.ini", "t = Title\n");
    put("strings.xx.ini", "t = AUTRE\n");
}

/* every file drawn in a grid, shot */
static SDL_Surface *shoot(const char *name, int *made)
{
    char p[1400];
    SDL_Surface *s, *c;
    int i;

    ezSetOutputRect(0);
    ezFillRect(0, 0, 0, 0, 0xff204060);
    ezSetBlend(5, 6);
    ezSetCombiner(0);
    *made = 0;
    for (i = 0; i < N; i++) {
        EzTexture *t = ezTextureLoad(g_list[i]);

        if (t) {
            ezBindTexture(0, t);
            ezDrawTex(t, (float)(i % 8) * 80, (float)(i / 8) * 60, 64, 32, 0xffffffff);
            ezBindTexture(0, 0);
            ezTextureFree(t);
            (*made)++;
        }
    }
    snprintf(p, sizeof p, "%s/%s.bmp", g_dir, name);
    if (!ezScreenShot(p) || !(s = SDL_LoadBMP(p)))
        return 0;
    c = SDL_ConvertSurface(s, SDL_PIXELFORMAT_ABGR8888);
    SDL_DestroySurface(s);
    return c;
}

static int same(SDL_Surface *a, SDL_Surface *b)
{
    int y;

    if (!a || !b || a->w != b->w || a->h != b->h)
        return 0;
    for (y = 0; y < a->h; y++)
        if (memcmp((char *)a->pixels + (size_t)y * a->pitch,
                   (char *)b->pixels + (size_t)y * b->pitch, (size_t)a->w * 4) != 0)
            return 0;
    return 1;
}

static int all_ready(void)
{
    Uint64 t0 = SDL_GetTicks();
    int i;

    while (SDL_GetTicks() - t0 < 30000) {
        for (i = 0; i < N; i++)
            if (ezTextureReady(g_list[i]) != 1)
                break;
        if (i == N)
            return 1;
        SDL_Delay(1);
    }
    return 0;
}

/* One state of the words and the themes: loaded plainly, then prefetched. */
static SDL_Surface *state(const char *lang, int theme, const char *what)
{
    SDL_Surface *plain, *made;
    char p[1400];
    int a, b;

    ez2_theme_clear();
    snprintf(p, sizeof p, "%s/theme", g_dir);
    if (theme)
        ez2_theme_add(p);
    ez2_textspec_load(g_dir, lang);
    plain = shoot("plain", &a);
    ezTexturePrefetchOn(1);
    ezTexturePrefetch(g_list, N);
    check(all_ready(), "every file is ready, the missing ones too");
    made = shoot("made", &b);
    check(a == N - N / 4 && b == a, "the missing files are missing both ways");
    check(same(plain, made), what);
    ezTexturePrefetchOn(0);
    SDL_DestroySurface(made);
    return plain;
}

int main(void)
{
    const char *tmp = getenv("TMPDIR");
    SDL_Surface *en, *xx, *themed, *last;
    int i, n;

    if (!ezPlatformInit(1280, 960, 0)) {
        printf("SKIP: no GL 3.3 context here\n");
        return 77;
    }
    snprintf(g_dir, sizeof g_dir, "%s/ez2_prefetch_test", tmp && tmp[0] ? tmp : "/tmp");
    SDL_CreateDirectory(g_dir);
    ez2_ttf_set_dir(EZ2_SOURCE_DIR "/tests");
    tree();
    ezSetAssetRoot(g_dir);
    ez2_theme_set_root(g_dir);

    check(ezTextureReady(g_list[0]) == -1, "off: nobody is preparing anything");
    en = state(0, 0, "the prefetched textures are the plain ones, pixel for pixel");
    xx = state("xx", 0, "and in another language");
    themed = state(0, 1, "and under a theme");
    check(!same(en, xx) && !same(en, themed), "the three states do look different");

    /* everything changing while it works: the list, the language, the theme,
     * loads of what is not ready. Nothing may come out of an old state. */
    ezTexturePrefetchOn(1);
    for (i = 0; i < 400; i++) {
        ezTexturePrefetch(g_list + i % 7, N - i % 11 - 7);
        if (i % 3 == 0)
            SDL_DelayNS(200000);
        if (i % 4 == 1) {
            EzTexture *t = ezTextureLoad(g_list[(i * 7) % N]);

            if (t)
                ezTextureFree(t);
        }
        if (i % 5 == 2)
            ez2_textspec_load(g_dir, i % 2 ? "xx" : 0);
        if (i % 9 == 4)
            ez2_theme_clear();
        if (i % 50 == 49) {
            ezTexturePrefetchOn(0);
            ezTexturePrefetchOn(1);
        }
    }
    ez2_theme_clear();
    ez2_textspec_load(g_dir, 0);
    ezTexturePrefetch(g_list, N);
    ez2_textspec_load(g_dir, "xx");
    check(ezTextureReady(g_list[1]) == -1, "a change of language forgets what was made");
    ezTexturePrefetch(g_list, N);
    all_ready();
    last = shoot("last", &n);
    check(same(last, xx), "after 400 changes the picture is the language's own");
    ezTexturePrefetch(0, 0);
    check(ezTextureReady(g_list[1]) == 1, "what is made stays when the list is let go");

    /* the kept ones: there whatever the list, and again after a change */
    ezTexturePrefetchOn(0);
    ezTexturePrefetchOn(1);
    ezTexturePrefetchKeep(g_list, N);
    ezTexturePrefetch(g_list + 3, 5);
    check(all_ready(), "the kept ones are made after the list");
    ez2_textspec_load(g_dir, 0);
    check(ezTextureReady(g_list[1]) == -1, "a change forgets them too");
    ezTexturePrefetch(0, 0);
    check(all_ready(), "and the next list, an empty one, brings them back");
    SDL_DestroySurface(last);
    last = shoot("kept", &n);
    check(same(last, en), "in the new language");
    ezTexturePrefetchKeep(0, 0);

    SDL_DestroySurface(en);
    SDL_DestroySurface(xx);
    SDL_DestroySurface(themed);
    SDL_DestroySurface(last);
    ezPlatformShutdown();                       /* with the thread running */
    printf(failures ? "FAILED\n" : "PASSED\n");
    return failures ? 1 : 0;
}

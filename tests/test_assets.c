/* test_assets - the texture round-trip, flipbooks, movies and sounds
 * (EZ2EDIT-ROADMAP.md step 6, tools/ez2edit/core/assets.c and zip.c).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 *     test_assets SCRATCH        (the game from EZ2_ROOT)
 *
 * The zip half needs nothing: inflate against zlib's own streams (dynamic,
 * fixed and stored blocks) and a zip Python wrote, and our zip read back.
 * The rest runs on the real game into a scratch theme: a texture exported
 * and imported back at 1x (the game's depth, the picture unchanged), at 2x
 * (the pack's .dds, the .abm spelling gone), refused at another size
 * without a fit and taken with one, reset; a clip's textures as a zip and
 * a folder and back; the coin flipbook from three pictures (resampled to
 * its 59 frames), a still that rewrites coin.str, and its reset; a movie
 * re-encoded from the game's .spv, then copied as it is, then made from
 * pictures; a sound out as WAV and back in with the same PCM. Exits 77
 * without the game.
 */
#include "../tools/ez2edit/core/assets.h"
#include "../tools/ez2edit/core/doc_clip.h"
#include "../tools/ez2edit/core/zip.h"
#include "../ez2/abm.h"
#include "../ez2/cfgdir.h"
#include "../ez2/file.h"
#include "../ez2/ssf.h"
#include "../ez2/theme.h"
#include "../ez2/vfs.h"
#include "../platform/platform.h"
#ifdef EZ2_HAVE_VIDEO
#include "../media/video.h"
#endif

#include "test_assets_vectors.h"

#include <SDL3/SDL.h>

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int failed;

static void check(int ok, const char *what, const char *msg)
{
    printf("%s %s%s%s\n", ok ? "ok:  " : "FAIL:", what, msg && msg[0] ? " - " : "", msg ? msg : "");
    if (!ok)
        failed++;
}

static int exists(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0;
}

static void rm_tree(const char *p)
{
    DIR *d = opendir(p);
    struct dirent *e;
    while (d && (e = readdir(d)) != 0) {
        char c[2048];
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        snprintf(c, sizeof c, "%s/%s", p, e->d_name);
        rm_tree(c);
    }
    if (d) {
        closedir(d);
        SDL_RemovePath(p);
    } else {
        remove(p);
    }
}

static int count_files(const char *p)
{
    DIR *d = opendir(p);
    struct dirent *e;
    int n = 0;
    while (d && (e = readdir(d)) != 0) {
        char c[2048];
        struct stat st;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        snprintf(c, sizeof c, "%s/%s", p, e->d_name);
        if (stat(c, &st) == 0 && S_ISDIR(st.st_mode))
            n += count_files(c);
        else
            n++;
    }
    if (d)
        closedir(d);
    return n;
}

static int decode_abm(const char *file, ez2_image *img)
{
    size_t n = 0;
    unsigned char *b = ez2_file_read(file, &n);
    int ok = b && ez2_abm_decode(b, n, img) == EZ2_ABM_OK;
    free(b);
    return ok;
}

/* ---- zip ---- */

typedef struct { int n; char names[8][64]; size_t sizes[8]; unsigned long crc[8]; } seen_t;

static int seen(const char *name, const unsigned char *data, size_t n, void *ctx)
{
    seen_t *s = (seen_t *)ctx;
    if (s->n < 8) {
        snprintf(s->names[s->n], sizeof s->names[0], "%s", name);
        s->sizes[s->n] = n;
        s->crc[s->n] = ez2_crc32(data, n);
        s->n++;
    }
    return 1;
}

static void zip_tests(const char *scratch)
{
    size_t n = 0;
    unsigned char *o;
    const struct { const char *what; const unsigned char *in; size_t n; } v[] = {
        { "inflate: dynamic Huffman", k_dynamic, sizeof k_dynamic },
        { "inflate: fixed Huffman", k_fixed, sizeof k_fixed },
        { "inflate: stored", k_stored, sizeof k_stored },
    };
    size_t i;
    seen_t s;
    char err[300], path[1024];
    ez2_zip_w *z;

    for (i = 0; i < 3; i++) {
        o = ez2_inflate(v[i].in, v[i].n, &n);
        check(o && n == K_TEXT_LEN && ez2_crc32(o, n) == K_TEXT_CRC, v[i].what, 0);
        free(o);
    }
    o = ez2_inflate(k_dynamic, sizeof k_dynamic / 2, &n);
    check(o == 0, "inflate: a cut stream is refused", 0);
    free(o);

    memset(&s, 0, sizeof s);
    snprintf(path, sizeof path, "%s/python.zip", scratch);
    {
        FILE *f = fopen(path, "wb");
        fwrite(k_zip, 1, sizeof k_zip, f);
        fclose(f);
    }
    check(ez2_zip_each(path, seen, &s, err, sizeof err) == 2 && s.n == 2 &&
          !strcmp(s.names[0], "a/deflated.txt") && s.sizes[0] == K_TEXT_LEN && s.crc[0] == K_TEXT_CRC &&
          !strcmp(s.names[1], "b/stored.txt") && s.sizes[1] == 12,
          "zip: Python's zip read (the folder skipped)", err);

    snprintf(path, sizeof path, "%s/ours.zip", scratch);
    z = ez2_zip_create(path);
    ez2_zip_add(z, "x/one.txt", "one", 3);
    ez2_zip_add(z, "two.bin", k_stored, sizeof k_stored);
    check(ez2_zip_close(z), "zip: written", 0);
    memset(&s, 0, sizeof s);
    check(ez2_zip_each(path, seen, &s, err, sizeof err) == 2 && !strcmp(s.names[0], "x/one.txt") &&
          s.sizes[1] == sizeof k_stored && s.crc[1] == ez2_crc32(k_stored, sizeof k_stored),
          "zip: ours read back", err);
}

/* ---- the game ---- */

int main(int argc, char **argv)
{
    const char *root = getenv("EZ2_ROOT");
    char scratch[1024], theme[1100], cfg[1100], msg[2400], p[2400], g[1100];
    const char *rel = "system/title/title_intro/coin0000.abm";
    const char *clip = "system/title/title_intro/coin.str";
    int gw = 0, gh = 0;

    if (argc < 2) {
        fprintf(stderr, "usage: test_assets SCRATCH\n");
        return 2;
    }
    snprintf(scratch, sizeof scratch, "%s", argv[1]);
    rm_tree(scratch);
    snprintf(cfg, sizeof cfg, "%s/cfg/x", scratch);
    ez2_vfs_makedirs(cfg);
    snprintf(cfg, sizeof cfg, "%s/cfg", scratch);
    ez2_cfgdir_set(cfg);
    zip_tests(scratch);

    if (!root || !root[0] || !ez2_asset_texture_file(root, rel, g, sizeof g)) {
        printf("SKIP: no game in EZ2_ROOT (the zip half %s)\n", failed ? "FAILED" : "passed");
        return failed ? 1 : 77;
    }
    snprintf(theme, sizeof theme, "%s/theme", scratch);
    snprintf(p, sizeof p, "%s/theme.ini", theme);
    ez2_vfs_makedirs(p);
    ezSetAssetRoot(root);
    ez2_theme_set_root(root);
    ez2_theme_add(theme);

    /* ---- one texture, out and back ---- */
    {
        char png[1100], tf[4][1024];
        ez2_image game, mine, big;
        memset(&game, 0, sizeof game);
        memset(&mine, 0, sizeof mine);
        decode_abm(g, &game);
        gw = game.width;
        gh = game.height;
        snprintf(png, sizeof png, "%s/coin0000.png", scratch);
        check(ez2_asset_export_png(root, theme, rel, clip, -1, png, msg, sizeof msg) && exists(png),
              "texture exported as PNG", msg);
        check(ez2_asset_import_texture(root, theme, rel, png, EZ2_ASSET_FIT_NONE, msg, sizeof msg),
              "...and imported back", msg);
        check(ez2_asset_theme_textures(theme, rel, tf, 4) == 1 && decode_abm(tf[0], &mine) &&
              mine.bpp == game.bpp && mine.width == gw && mine.height == gh,
              "at the game's depth and size", tf[0]);
        if (mine.rgba && game.rgba) {
            size_t i, px = (size_t)gw * gh * 4;
            double diff = 0;
            for (i = 0; i < px; i++)
                if (i % 4 != 3)
                    diff += abs(mine.rgba[i] - game.rgba[i]);
            diff /= (double)px * 3 / 4;
            snprintf(msg, sizeof msg, "mean difference %.3f", diff);
            check(diff < 1.0, "the picture unchanged by the round trip", msg);
        }
        /* twice the size: the pack's .dds, and the .abm spelling gone */
        if (ez2_picture_fit(&game, gw * 2, gh * 2, EZ2_FIT_STRETCH, &big)) {
            check(ez2_asset_import_image(root, theme, rel, &big, EZ2_ASSET_FIT_NONE, msg, sizeof msg) &&
                  ez2_asset_theme_textures(theme, rel, tf, 4) == 1 && strstr(tf[0], ".dds") != 0,
                  "2x -> a BC3 .dds, one spelling", msg);
            ez2_image_free(&big);
        }
        /* another size: refused without a fit, nothing written; taken with one */
        if (ez2_picture_fit(&game, gw + 3, gh, EZ2_FIT_STRETCH, &big)) {
            check(!ez2_asset_import_image(root, theme, rel, &big, EZ2_ASSET_FIT_NONE, msg, sizeof msg) &&
                  ez2_asset_theme_textures(theme, rel, tf, 4) == 1 && strstr(tf[0], ".dds") != 0,
                  "another size refused without a fit", msg);
            check(ez2_asset_import_image(root, theme, rel, &big, EZ2_FIT_CONTAIN, msg, sizeof msg) &&
                  ez2_asset_theme_textures(theme, rel, tf, 4) == 1 && strstr(tf[0], ".dds") == 0,
                  "...and contained with one", msg);
            ez2_image_free(&big);
        }
        /* the same spelling again: what it replaces is kept (Q8) */
        ez2_asset_import_texture(root, theme, rel, png, EZ2_ASSET_FIT_NONE, msg, sizeof msg);
        snprintf(p, sizeof p, "%s.bak1", tf[0]);
        check(exists(p), "the file an import replaced is kept as .bak1", p);
        ez2_asset_reset_texture(theme, rel, msg, sizeof msg);
        check(ez2_asset_theme_textures(theme, rel, tf, 4) == 0 && !exists(p), "reset: copy and backups gone", msg);
        ez2_image_free(&game);
        if (mine.rgba)
            ez2_image_free(&mine);
    }

    /* ---- a clip's textures as a zip and as a folder, and back ---- */
    {
        char zip[1100], dir[1100], tdir[1200];
        const char *clips[] = { clip };
        const char *paths[] = { "system/title/title_intro/coin.str" };
        int out, in;
        (void)paths;
        snprintf(zip, sizeof zip, "%s/coin.zip", scratch);
        out = ez2_asset_export_set(root, theme, 0, 0, clips, 1, zip, 0, msg, sizeof msg);
        check(out >= 59, "a clip's textures exported as a zip", msg);
        in = ez2_asset_import_set(root, theme, zip, EZ2_ASSET_FIT_NONE, msg, sizeof msg);
        snprintf(tdir, sizeof tdir, "%s/system", theme);
        check(in == out && count_files(tdir) == out, "...and imported back, every one", msg);
        rm_tree(tdir);
        snprintf(dir, sizeof dir, "%s/coin-folder", scratch);
        out = ez2_asset_export_set(root, theme, &rel, 1, 0, 0, dir, 1, msg, sizeof msg);
        snprintf(p, sizeof p, "%s/README.txt", dir);
        check(out == 1 && exists(p), "one texture exported as a folder with its README", msg);
        in = ez2_asset_import_set(root, theme, dir, EZ2_ASSET_FIT_NONE, msg, sizeof msg);
        check(in == 1 && count_files(tdir) == 1, "...and the folder imported back", msg);
        rm_tree(tdir);
    }

    /* ---- the flipbook: three pictures resampled to 59 frames; a still ---- */
    {
        char run[64][512], pics[3][1100];
        const char *files[3];
        int nr = ez2_asset_run(root, rel, run, 64), i;
        char tdir[1200];
        snprintf(tdir, sizeof tdir, "%s/system", theme);
        check(nr == 59, "the coin run is 59 frames", run[0]);
        for (i = 0; i < 3; i++) {
            snprintf(pics[i], sizeof pics[i], "%s/pic%d.png", scratch, i);
            ez2_asset_export_png(root, theme, run[i * 20], clip, -1, pics[i], msg, sizeof msg);
            files[i] = pics[i];
        }
        check(ez2_asset_import_run(root, theme, rel, files, 3, EZ2_ASSET_FIT_NONE, msg, sizeof msg) &&
              count_files(tdir) == 59, "the run imported from three pictures", msg);
        ez2_asset_reset_run(root, theme, rel, clip, msg, sizeof msg);
        check(!exists(tdir) || count_files(tdir) == 0, "...and reset", msg);

        check(ez2_asset_still(root, theme, rel, clip, pics[1], EZ2_ASSET_FIT_NONE, msg, sizeof msg),
              "a still for the run", msg);
        {
            ez2_doc_clip d;
            char err[600];
            int L, one = 0;
            if (ez2_doc_clip_open(&d, root, clip, err, sizeof err)) {
                for (L = 0; L < d.str.layer_count; L++)
                    one += d.str.layers[L].texture_count == 1 &&
                           !strcmp(d.str.layers[L].textures[0], "coin0000.bmp");
                check(d.from_theme && one > 0, "...the theme's coin.str shows one picture", d.file);
                ez2_doc_clip_close(&d);
            } else {
                check(0, "...the theme's coin.str opens", err);
            }
        }
        ez2_asset_reset_run(root, theme, rel, clip, msg, sizeof msg);
        check(!exists(tdir) || count_files(tdir) == 0, "...and the still reset, clip and frame", msg);
    }

    /* ---- a movie ---- */
#ifdef EZ2_HAVE_VIDEO
    {
        const char *mrel = "system/result/bg/result_bg.spv";
        char spv[1100], mp4[1100], copy[1100];
        const char *files[1];
        ez2_video *v = 0;
        if (!ez2_asset_have_ffmpeg())
            printf("skip: the movies - no ffmpeg to run on the PATH\n");
        else if (ez2_asset_movie_file(root, theme, mrel, spv, sizeof spv)) {
            files[0] = spv;
            check(ez2_asset_import_movie(root, theme, mrel, files, 1, 0, msg, sizeof msg) &&
                  strstr(msg, "re-encoded") != 0, "a movie re-encoded from the game's .spv", msg);
            check(ez2_asset_movie_file(root, theme, mrel, mp4, sizeof mp4) && strstr(mp4, theme) == mp4 &&
                  ez2_video_open(mp4, &v) == 0 && !strcmp(ez2_video_codec(v), "h264"),
                  "...an h264 .mp4 in the theme", mp4);
            if (v)
                ez2_video_close(v);
            snprintf(copy, sizeof copy, "%s/movie.mp4", scratch);
            SDL_CopyFile(mp4, copy);
            files[0] = copy;
            check(ez2_asset_import_movie(root, theme, mrel, files, 1, 0, msg, sizeof msg) &&
                  strstr(msg, "copied") != 0, "an h264 .mp4 copied as it is", msg);
            {
                char pics[2][1100];
                const char *pf[2];
                snprintf(pics[0], sizeof pics[0], "%s/pic0.png", scratch);
                snprintf(pics[1], sizeof pics[1], "%s/pic2.png", scratch);
                pf[0] = pics[0];
                pf[1] = pics[1];
                check(ez2_asset_import_movie(root, theme, mrel, pf, 2, 30, msg, sizeof msg) &&
                      strstr(msg, "encoded at 30 fps") != 0, "a movie from pictures", msg);
            }
            ez2_asset_reset_movie(root, theme, mrel, msg, sizeof msg);
            check(ez2_asset_movie_file(root, theme, mrel, mp4, sizeof mp4) && strstr(mp4, theme) != mp4,
                  "...and reset to the game's", msg);
        }
    }
#endif

    /* ---- a sound ---- */
    {
        const char *srel = "system/title/start.ssf";
        char wav[1100], gs[1100], ts[1100];
        size_t a = 0, b = 0;
        unsigned char *ga, *tb;
        ez2_ssf s1, s2;
        snprintf(wav, sizeof wav, "%s/start.wav", scratch);
        check(ez2_asset_export_wav(root, theme, srel, wav, msg, sizeof msg) && exists(wav),
              "a sound exported as WAV", msg);
        check(ez2_asset_import_sound(root, theme, srel, wav, msg, sizeof msg), "...and imported back", msg);
        ez2_asset_sound_file(root, "", srel, gs, sizeof gs);
        ez2_asset_sound_file(root, theme, srel, ts, sizeof ts);
        ga = ez2_file_read(gs, &a);
        tb = ez2_file_read(ts, &b);
        check(strstr(ts, theme) == ts && ga && tb && ez2_ssf_parse(ga, a, &s1) == EZ2_SSF_OK &&
              ez2_ssf_parse(tb, b, &s2) == EZ2_SSF_OK && s1.data_bytes == s2.data_bytes &&
              s1.channels == s2.channels && s1.sample_rate == s2.sample_rate &&
              !memcmp(s1.data, s2.data, s1.data_bytes), "...the same PCM as the game's", ts);
        free(ga);
        free(tb);
        ez2_asset_reset_sound(theme, srel, msg, sizeof msg);
        ez2_asset_sound_file(root, theme, srel, ts, sizeof ts);
        check(strstr(ts, theme) != ts, "...and reset", ts);
    }

    printf("%s\n", failed ? "FAILED" : "PASSED");
    return failed ? 1 : 0;
}

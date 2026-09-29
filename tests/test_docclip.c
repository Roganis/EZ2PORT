/* The editor's clip document (EZ2EDIT-ROADMAP.md step 1).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * tools/ez2edit/core/doc_clip.c opens a clip by game path or by file and
 * keeps its player made from memory. Checked against the game:
 *
 *   - a game path resolves, and a file under the root gets its game path
 *     back;
 *   - NO STALE PICTURE: 200 seeks, forward and back and repeated, on the
 *     title loop (system/title/titleloop/Title.str, else EZ2_STR) - each
 *     frame drawn by the document's player equals a fresh clip's drawing of
 *     that frame, pixel for pixel. A scrubbed player that kept state from
 *     the frame before would show here;
 *   - an edit (a layer moved) shows after ez2_doc_clip_refresh.
 *
 * Needs the game (EZ2_ROOT, EZ2_STR); skips (77) without it.
 */
#include "../tools/ez2edit/core/doc_clip.h"
#include "../platform/platform.h"
#include "../scene/bga.h"
#include "../ez2/theme.h"
#include "../ez2/vfs.h"

#include <SDL3/SDL.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

static unsigned char g_a[640 * 480 * 4], g_b[640 * 480 * 4];

/* a clip frame into the target, read back as RGBA (the shot's route) */
static int draw(EzCanvasTarget *t, ez2_bga_clip *c, int frame, unsigned char *out, const char *tmp)
{
    SDL_Surface *s, *cv;
    int ok = 0;

    if (!ezCanvasTargetBegin(t, 640, 480))
        return 0;
    ez2_bga_clip_draw(c, frame);
    if (ezScreenShot(tmp) && (s = SDL_LoadBMP(tmp)) != 0) {
        cv = SDL_ConvertSurface(s, SDL_PIXELFORMAT_ABGR8888);
        if (cv && cv->w == 640 && cv->h == 480) {
            int y;
            for (y = 0; y < 480; y++)
                memcpy(out + (size_t)y * 640 * 4, (unsigned char *)cv->pixels + (size_t)y * cv->pitch, 640 * 4);
            ok = 1;
        }
        SDL_DestroySurface(cv);
        SDL_DestroySurface(s);
    }
    ezCanvasTargetEnd();
    remove(tmp);
    return ok;
}

int main(void)
{
    const char *root = getenv("EZ2_ROOT"), *str = getenv("EZ2_STR"), *tmpd = getenv("TMPDIR");
    char title[2048], tmp[1100], err[512];
    const char *path;
    ez2_doc_clip d, e;
    EzCanvasTarget *t;
    int i, frame, stale = 0, drawn = 0;

    if (!root || !root[0] || !str || !str[0]) {
        printf("SKIP: EZ2_ROOT and EZ2_STR name the game's files\n");
        return getenv("EZ2_SKIP_IF_ABSENT") ? 77 : 1;
    }
    if (!ezPlatformInit(640, 480, 0)) {
        printf("SKIP: no GL 3.3 context here\n");
        return 77;
    }
    ezSetAssetRoot(root);
    ez2_theme_set_root(root);
    snprintf(tmp, sizeof tmp, "%s/ez2_docclip_%d.bmp", tmpd && tmpd[0] ? tmpd : "/tmp",
             (int)SDL_GetTicks());

    /* a file under the root gets its game path back */
    check(ez2_doc_clip_open(&d, root, str, err, sizeof err), "EZ2_STR opens as a file");
    printf("      game path \"%s\", %d layers, %d frames, loop %d\n", d.game_path,
           d.str.layer_count, d.frames, d.period);
    check(d.game_path[0] != 0 && !d.from_theme, "and knows its game path (no theme registered)");
    /* ...which opens again as a game path, to the same file */
    check(ez2_doc_clip_open(&e, root, d.game_path, err, sizeof err) &&
          strcmp(e.file, d.file) == 0, "the game path resolves to the same file");
    ez2_doc_clip_close(&e);
    ez2_doc_clip_close(&d);
    check(!ez2_doc_clip_open(&e, root, "bg/no/such.str", err, sizeof err),
          "a game path that is not there is refused, with a reason");
    printf("      \"%s\"\n", err);

    /* the title loop if the tree has it: 300 frames of noisy flipbook */
    path = ez2_vfs_resolve(root, "system\\title\\titleloop\\Title.str", title, sizeof title)
           ? title : str;
    if (!ez2_doc_clip_open(&d, root, path, err, sizeof err)) {
        check(0, err);
        return 1;
    }
    t = ezCanvasTargetNew();
    srand(1234);
    for (i = 0; i < 200; i++) {
        ez2_bga_clip *fresh;
        /* forward runs, jumps back, repeats: a scrub */
        frame = (i % 7 == 0) ? rand() % (d.frames + 1)
              : (i % 11 == 0) ? frame : (frame + 1 + rand() % 5) % (d.frames + 1);
        if (i == 0) frame = 0;
        fresh = ez2_bga_clip_open_str(&d.str, d.file);
        if (!fresh || !draw(t, d.clip, frame, g_a, tmp) || !draw(t, fresh, frame, g_b, tmp)) {
            check(0, "a frame draws");
            break;
        }
        drawn++;
        if (memcmp(g_a, g_b, sizeof g_a) != 0) {
            if (!stale)
                printf("      first stale frame: seek %d, frame %d\n", i, frame);
            stale++;
        }
        ez2_bga_clip_free(fresh);
    }
    printf("      %s: %d seeks over %d frames\n", path, drawn, d.frames);
    check(drawn == 200 && stale == 0, "no stale picture: every scrubbed frame is the fresh clip's");

    /* an edit shows after refresh */
    {
        int L, moved = -1;
        for (L = 1; L < d.str.layer_count && moved < 0; L++)
            if (d.str.layers[L].key_count > 0)
                moved = L;
        draw(t, d.clip, 10, g_a, tmp);
        if (moved > 0) {
            int k;
            for (k = 0; k < d.str.layers[moved].key_count; k++)
                if (d.str.layers[moved].keys[k].frametype == 0)
                    d.str.layers[moved].keys[k].pos[0] += 64.0f;
        }
        check(ez2_doc_clip_refresh(&d), "refresh takes the edited struct");
        draw(t, d.clip, 10, g_b, tmp);
        check(moved > 0 && memcmp(g_a, g_b, sizeof g_a) != 0, "and the edit shows");
    }

    ezCanvasTargetFree(t);
    ez2_doc_clip_close(&d);
    ezPlatformShutdown();
    printf(failures ? "\nFAILED (%d)\n" : "\nPASSED\n", failures);
    return failures ? 1 : 0;
}

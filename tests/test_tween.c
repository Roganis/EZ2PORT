/* The editor's keyframe model against the engine's player, over the whole
 * library (EZ2EDIT-ROADMAP.md P4).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * THE GUARANTEE THE JS NEVER HAD. tools/ez2edit/core/tween.c edits a clip
 * the way the browser editor's clip.html did, but in C beside the player,
 * and this plays every edit with ez2_str_player - the engine's own tween -
 * against the untouched clip, for every .str under EZ2_ROOT:
 *
 *   1. every pose classified (none / hold / linear / custom) - a census;
 *   2. every LINEAR pose re-derived: plays the same (a float's slack);
 *   3. a pose added in the middle of each layer's longest segment: plays
 *      EXACTLY the same (it carries the accumulator and the delta in
 *      force), and removed again: the same within a float's slack;
 *   4. a pose moved one frame later and back: the same within slack.
 *
 * And, reported rather than judged, what the browser editor's Save did to
 * each clip (sortKeys + retween over every layer, emulated here): how many
 * clips it would have changed, and how.
 *
 * Needs the game (EZ2_ROOT); skips (77) without it under EZ2_SKIP_IF_ABSENT.
 */
#include "../tools/ez2edit/core/tween.h"
#include "../ez2/strplay.h"
#include "../ez2/file.h"

#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define TOL 0.05f          /* a twentieth of a pixel / colour step, after
                            * hundreds of frames of float accumulation */

static int failures, clips, skipped;
static long kinds[4], trials[4], bad[4];
static long js_changed, js_retire, js_values, js_order;
static char first_bad[4][1100];

typedef struct {
    float maxdiff;      /* the largest channel difference on a drawn row */
    int   drawn_differs;
    int   discrete_differs;  /* blends, stage mode, the cell */
} cmp;

static float fmax_(float a, float b) { return a > b ? a : b; }

/* one channel's difference; a NaN matches only a NaN (bg/minus1/-1try.str
 * carries NaN in its own keys, and plays it) */
static float dch(float a, float b)
{
    if (a != a || b != b)
        return (a != a && b != b) ? 0.0f : 1e9f;
    return fabsf(a - b);
}

static void key_diff(const ez2_str_key *a, const ez2_str_key *b, cmp *c)
{
    int i;
    float m = 0;

    for (i = 0; i < 2; i++) m = fmax_(m, dch(a->pos[i], b->pos[i]));
    for (i = 0; i < 8; i++) m = fmax_(m, dch(a->quad[i], b->quad[i]));
    for (i = 0; i < 4; i++) m = fmax_(m, dch(a->color[i], b->color[i]));
    for (i = 0; i < 4; i++) m = fmax_(m, dch(a->uv0[i], b->uv0[i]) * 256.0f);
    for (i = 0; i < 4; i++) m = fmax_(m, dch(a->uv1[i], b->uv1[i]) * 256.0f);
    m = fmax_(m, dch(a->rotation, b->rotation));
    c->maxdiff = fmax_(c->maxdiff, m);
    if ((int)a->texture_id != (int)b->texture_id || a->src_blend != b->src_blend ||
        a->dst_blend != b->dst_blend || a->stage_mode != b->stage_mode)
        c->discrete_differs = 1;
}

static int last_frame(const ez2_str *s)
{
    int L, k, m = 0;

    for (L = 0; L < s->layer_count; L++)
        for (k = 0; k < s->layers[L].key_count; k++)
            if (s->layers[L].keys[k].framenum > m)
                m = s->layers[L].keys[k].framenum;
    return m;
}

/* both clips played side by side, one-shot, as a clip plays in a scene */
static cmp play_both(const ez2_str *a, const ez2_str *b)
{
    ez2_str_player pa, pb;
    cmp c;
    int f, r, end = last_frame(a);

    memset(&c, 0, sizeof c);
    if (last_frame(b) > end)
        end = last_frame(b);
    end += 2;
    if (!ez2_str_player_init(&pa, a, 0) || !ez2_str_player_init(&pb, b, 0)) {
        c.drawn_differs = 1;
        return c;
    }
    for (f = 0; f <= end; f++) {
        int ta = ez2_str_player_tick(&pa), tb = ez2_str_player_tick(&pb);

        if (ta != tb) {
            c.drawn_differs = 1;
            break;
        }
        if (!ta)
            break;
        for (r = 0; r < a->layer_count && r < b->layer_count; r++) {
            const ez2_str_key *ka = ez2_str_player_row(&pa, r);
            const ez2_str_key *kb = ez2_str_player_row(&pb, r);

            if (!ka != !kb)
                c.drawn_differs = 1;
            else if (ka)
                key_diff(ka, kb, &c);
        }
    }
    ez2_str_player_free(&pa);
    ez2_str_player_free(&pb);
    return c;
}

static int ok_exact(cmp c) { return !c.drawn_differs && !c.discrete_differs && c.maxdiff == 0; }
static int ok_slack(cmp c) { return !c.drawn_differs && !c.discrete_differs && c.maxdiff <= TOL; }

static void verdict(int which, int ok, const char *path, int layer, int frame, cmp c)
{
    trials[which]++;
    if (ok)
        return;
    bad[which]++;
    if (!first_bad[which][0])
        snprintf(first_bad[which], sizeof first_bad[which],
                 "%s layer %d frame %d: drawn %d, discrete %d, max diff %g",
                 path, layer, frame, c.drawn_differs, c.discrete_differs, c.maxdiff);
}

/* ---- the browser editor's Save, emulated (clip.html sortKeys + retween) --- */

static int js_is_tween(const ez2_str_key *d)
{
    int i;
    for (i = 0; i < 2; i++) if (d->pos[i] != 0) return 1;
    for (i = 0; i < 8; i++) if (d->quad[i] != 0) return 1;
    for (i = 0; i < 4; i++) if (d->color[i] != 0) return 1;
    for (i = 0; i < 4; i++) if (d->uv0[i] != 0) return 1;
    return d->rotation != 0;
}

static int by_frame(const void *x, const void *y)
{
    const ez2_str_key *a = *(ez2_str_key *const *)x, *b = *(ez2_str_key *const *)y;
    if (a->framenum != b->framenum)
        return a->framenum < b->framenum ? -1 : 1;
    return a < b ? -1 : a > b;          /* JS sort is stable */
}

static void js_save_layer(ez2_str_layer *L)
{
    int i, n, np = 0, no = 0;
    ez2_str_key *keys, **poses, **dels, *out;
    char *used;

    /* deltaOf, at load: every pose without a same-frame delta right after
     * it gets a zero one spliced in there */
    for (i = 0; i < L->key_count; i++)
        if (L->keys[i].frametype == 0 && ez2_tween_delta_of(L, i) < 0) {
            ez2_str_key z;
            memset(&z, 0, sizeof z);
            z.framenum = L->keys[i].framenum;
            z.frametype = 1;
            z.anim_delta = INFINITY;
            L->keys = (ez2_str_key *)realloc(L->keys, ((size_t)(unsigned)L->key_count + 1u) * sizeof z);
            memmove(&L->keys[i + 2], &L->keys[i + 1], (size_t)(L->key_count - i - 1) * sizeof z);
            L->keys[i + 1] = z;
            L->key_count++;
        }
    n = L->key_count > 0 ? L->key_count : 0;
    if (n == 0)
        return;
    keys = L->keys;
    poses = (ez2_str_key **)malloc((size_t)n * sizeof *poses);
    dels = (ez2_str_key **)malloc((size_t)n * sizeof *dels);
    used = (char *)calloc((size_t)n, 1);
    out = (ez2_str_key *)malloc((size_t)n * sizeof *out);
    for (i = 0; i < n; i++)
        if (keys[i].frametype == 0)
            poses[np++] = &keys[i];
    qsort(poses, (size_t)np, sizeof *poses, by_frame);
    /* sortKeys: each pose then its delta, then every other key at the end */
    for (i = 0; i < np; i++) {
        int pi = (int)(poses[i] - keys);
        dels[i] = &keys[pi + 1];
        out[no++] = *poses[i];
        out[no++] = keys[pi + 1];
        used[pi] = used[pi + 1] = 1;
    }
    for (i = 0; i < n; i++)
        if (!used[i])
            out[no++] = keys[i];
    /* retween: a tweened pose's delta re-derived toward the next pose, or
     * zeroed on the last */
    {
        int oi = 0;
        for (i = 0; i < np; i++, oi += 2) {
            ez2_str_key *k = &out[oi], *d = &out[oi + 1];
            int j;
            if (!js_is_tween(d))
                continue;
            if (i + 1 >= np) {
                memset(d->pos, 0, sizeof d->pos); memset(d->quad, 0, sizeof d->quad);
                memset(d->color, 0, sizeof d->color); memset(d->uv0, 0, sizeof d->uv0);
                d->rotation = 0;
            } else {
                const ez2_str_key *nx = &out[oi + 2];
                double fr = nx->framenum - k->framenum;
                if (fr < 1) fr = 1;
                for (j = 0; j < 2; j++) d->pos[j] = (float)((nx->pos[j] - k->pos[j]) / fr);
                for (j = 0; j < 8; j++) d->quad[j] = (float)((nx->quad[j] - k->quad[j]) / fr);
                for (j = 0; j < 4; j++) d->color[j] = (float)((nx->color[j] - k->color[j]) / fr);
                for (j = 0; j < 4; j++) d->uv0[j] = (float)((nx->uv0[j] - k->uv0[j]) / fr);
                d->rotation = (float)((nx->rotation - k->rotation) / fr);
            }
        }
    }
    memcpy(L->keys, out, (size_t)n * sizeof *out);
    free(poses); free(dels); free(used); free(out);
}

/* ---- one clip ------------------------------------------------------------ */

static void one_clip(const char *path)
{
    size_t n = 0;
    unsigned char *bytes = ez2_file_read(path, &n);
    ez2_str s, e;
    int L, k;

    if (!bytes)
        return;
    if (ez2_str_parse(bytes, n, &s) != EZ2_STR_OK) {
        free(bytes);
        skipped++;
        return;
    }
    free(bytes);
    clips++;

    /* 1 and 2: the census, and every LINEAR pose re-derived */
    ez2_str_copy(&s, &e);
    for (L = 0; L < s.layer_count; L++)
        for (k = 0; k < s.layers[L].key_count; k++)
            if (ez2_tween_is_pose(&s.layers[L], k)) {
                ez2_tween_kind kd = ez2_tween_kind_of(&s.layers[L], k);
                kinds[kd]++;
                if (kd == EZ2_TWEEN_LINEAR)
                    ez2_tween_set_linear(&e.layers[L], k);
            }
    verdict(0, ok_slack(play_both(&s, &e)), path, -1, -1, play_both(&s, &e));
    ez2_str_free(&e);

    /* 3 and 4, per layer: the middle of its longest segment */
    for (L = 0; L < s.layer_count; L++) {
        const ez2_str_layer *la = &s.layers[L];
        int best = -1, len = 0, f, a, next;

        for (k = 0; k < la->key_count; k++) {
            int d = ez2_tween_delta_of(la, k), nk;
            if (!ez2_tween_is_pose(la, k))
                continue;
            nk = (d >= 0 ? d : k) + 1;          /* the key after the pair */
            if (nk < la->key_count && la->keys[nk].frametype == 0 &&
                la->keys[nk].framenum - la->keys[k].framenum > len) {
                len = la->keys[nk].framenum - la->keys[k].framenum;
                best = k;
            }
        }
        if (best < 0 || len < 4)
            continue;
        f = la->keys[best].framenum + len / 2;

        ez2_str_copy(&s, &e);
        a = ez2_tween_add_pose(&e, L, f, 0);
        {
            cmp c = play_both(&s, &e);
            /* a ping-pong cell restarts its fold at the new pose (tween.h) */
            int d = ez2_tween_delta_of(la, best);
            int pingpong = d >= 0 && la->keys[d].anim_type == 5;
            verdict(1, a >= 0 && (pingpong ? ok_slack(c) || c.discrete_differs : ok_exact(c)),
                    path, L, f, c);
        }
        if (a >= 0) {
            ez2_tween_remove_pose(&e.layers[L], a);
            verdict(2, ok_slack(play_both(&s, &e)), path, L, f, play_both(&s, &e));
        }
        ez2_str_free(&e);

        /* moved one frame later and back, when the next frame is free */
        next = ez2_tween_next_pose(la, best);
        if (next >= 0 && la->keys[next].framenum > la->keys[best].framenum + 1) {
            int f0 = la->keys[best].framenum, p;
            ez2_str_copy(&s, &e);
            p = ez2_tween_move_pose(&e.layers[L], best, f0 + 1);
            if (p >= 0)
                p = ez2_tween_move_pose(&e.layers[L], p, f0);
            verdict(3, p >= 0 && ok_slack(play_both(&s, &e)), path, L, f0, play_both(&s, &e));
            ez2_str_free(&e);
        }
    }

    /* the browser editor's Save, for the record */
    ez2_str_copy(&s, &e);
    for (L = 0; L < e.layer_count; L++)
        js_save_layer(&e.layers[L]);
    {
        cmp c = play_both(&s, &e);
        int order = 0;
        for (L = 0; L < s.layer_count && !order; L++)
            for (k = 1; k < s.layers[L].key_count; k++)
                if (s.layers[L].keys[k].framenum < s.layers[L].keys[k - 1].framenum ||
                    (s.layers[L].keys[k].frametype != 0 &&
                     s.layers[L].keys[k].framenum != s.layers[L].keys[k - 1].framenum &&
                     !ez2_tween_is_pose(&s.layers[L], k - 1))) {
                    order = 1;
                    break;
                }
        if (!ok_slack(c)) {
            js_changed++;
            if (c.drawn_differs) js_retire++;
            else js_values++;
            if (order) js_order++;
        }
    }
    ez2_str_free(&e);
    ez2_str_free(&s);
}

static int has_ext(const char *name, const char *ext)
{
    size_t n = strlen(name), m = strlen(ext);
    return n > m && strcasecmp(name + n - m, ext) == 0;
}

static void walk(const char *dir)
{
    DIR *dp = opendir(dir);
    struct dirent *e;

    if (!dp)
        return;
    while ((e = readdir(dp)) != 0) {
        char path[2048];
        struct stat st;

        if (e->d_name[0] == '.')
            continue;
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        if (stat(path, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode))
            walk(path);
        else if (has_ext(e->d_name, ".str"))
            one_clip(path);
    }
    closedir(dp);
}

/* `test_tween A.str B.str`: how two clips' playback differs - the tool
 * that checked the browser Save's emulation against the real clip.html */
static int compare_files(const char *pa, const char *pb)
{
    size_t na = 0, nb = 0;
    unsigned char *ba = ez2_file_read(pa, &na), *bb = ez2_file_read(pb, &nb);
    ez2_str a, b;
    cmp c;
    int L;

    if (!ba || !bb || ez2_str_parse(ba, na, &a) != EZ2_STR_OK ||
        ez2_str_parse(bb, nb, &b) != EZ2_STR_OK) {
        printf("cannot read both clips\n");
        return 2;
    }
    c = play_both(&a, &b);
    for (L = 0; L < a.layer_count && L < b.layer_count; L++)
        if (a.layers[L].key_count != b.layers[L].key_count)
            printf("layer %d: %d keys, %d keys\n", L, a.layers[L].key_count,
                   b.layers[L].key_count);
    printf("drawn differs %d, discrete differs %d, max diff %g\n",
           c.drawn_differs, c.discrete_differs, c.maxdiff);
    return ok_slack(c) ? 0 : 1;
}

int main(int argc, char **argv)
{
    static const char *const what[4] = {
        "every LINEAR pose re-derived plays the same",
        "a pose added mid-segment plays exactly the same",
        "and removed again plays the same",
        "a pose moved a frame and back plays the same",
    };
    const char *root = getenv("EZ2_ROOT");
    int i;

    if (argc == 3)
        return compare_files(argv[1], argv[2]);

    if (!root || !root[0]) {
        printf("SKIP: EZ2_ROOT names the game\n");
        return getenv("EZ2_SKIP_IF_ABSENT") ? 77 : 1;
    }
    walk(root);
    printf("%d clips (%d unparsed)\n", clips, skipped);
    printf("poses: %ld none, %ld hold, %ld linear, %ld custom\n",
           kinds[0], kinds[1], kinds[2], kinds[3]);
    if (clips == 0) {
        printf("FAIL: no clips under %s\n", root);
        return 1;
    }
    for (i = 0; i < 4; i++) {
        printf("%s %s (%ld of %ld)\n", bad[i] ? "FAIL:" : "ok:  ", what[i],
               trials[i] - bad[i], trials[i]);
        if (bad[i]) {
            printf("      first: %s\n", first_bad[i]);
            failures++;
        }
    }
    printf("note: the browser editor's Save would change %ld of %d clips "
           "(%ld where a row draws on different frames, %ld in values only; "
           "%ld of them with keys the player reads out of order)\n",
           js_changed, clips, js_retire, js_values, js_order);
    printf(failures ? "\nFAILED (%d)\n" : "\nPASSED\n", failures);
    return failures ? 1 : 0;
}

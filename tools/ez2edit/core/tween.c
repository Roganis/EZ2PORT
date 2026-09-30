/* The clip editor's keyframe model. See tween.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * Moved out of tools/editor/static/clip.html (deltaOf, isTween, retween,
 * activeKf, addKeyAt, moveKey, easeToNext), and changed where the JS could
 * change what the engine plays - see tween.h and tests/test_tween.c. */
#include "tween.h"

#include "../../../ez2/strplay.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ---- reading ------------------------------------------------------------- */

int ez2_tween_is_pose(const ez2_str_layer *L, int i)
{
    return L && i >= 0 && i < L->key_count && L->keys[i].frametype == 0;
}

int ez2_tween_delta_of(const ez2_str_layer *L, int pose)
{
    if (!ez2_tween_is_pose(L, pose) || pose + 1 >= L->key_count)
        return -1;
    if (L->keys[pose + 1].frametype != 0 &&
        L->keys[pose + 1].framenum == L->keys[pose].framenum)
        return pose + 1;
    return -1;
}

int ez2_tween_next_pose(const ez2_str_layer *L, int i)
{
    int j;

    for (j = i + 1; L && j < L->key_count; j++)
        if (L->keys[j].frametype == 0)
            return j;
    return -1;
}

int ez2_tween_prev_pose(const ez2_str_layer *L, int i)
{
    int j;

    for (j = i - 1; L && j >= 0; j--)
        if (L->keys[j].frametype == 0)
            return j;
    return -1;
}

int ez2_tween_pose_at(const ez2_str_layer *L, int frame)
{
    int j;

    for (j = 0; L && j < L->key_count; j++)
        if (L->keys[j].frametype == 0 && L->keys[j].framenum == frame)
            return j;
    return -1;
}

int ez2_tween_active(const ez2_str_layer *L, int frame)
{
    int j, best = -1, first = -1;

    for (j = 0; L && j < L->key_count; j++) {
        if (L->keys[j].frametype != 0)
            continue;
        if (first < 0)
            first = j;
        if (L->keys[j].framenum <= frame)
            best = j;
    }
    return best >= 0 ? best : first;
}

int ez2_tween_pose_count(const ez2_str_layer *L)
{
    int j, n = 0;

    for (j = 0; L && j < L->key_count; j++)
        n += L->keys[j].frametype == 0;
    return n;
}

/* the tweened channels, flattened: pos 2, quad 8, colour 4, rotation 1, uv0 4 */
#define CH 19

static void channels(const ez2_str_key *k, float *c)
{
    int i, n = 0;

    for (i = 0; i < 2; i++) c[n++] = k->pos[i];
    for (i = 0; i < 8; i++) c[n++] = k->quad[i];
    for (i = 0; i < 4; i++) c[n++] = k->color[i];
    c[n++] = k->rotation;
    for (i = 0; i < 4; i++) c[n++] = k->uv0[i];
}

static void set_channels(ez2_str_key *k, const float *c)
{
    int i, n = 0;

    for (i = 0; i < 2; i++) k->pos[i] = c[n++];
    for (i = 0; i < 8; i++) k->quad[i] = c[n++];
    for (i = 0; i < 4; i++) k->color[i] = c[n++];
    k->rotation = c[n++];
    for (i = 0; i < 4; i++) k->uv0[i] = c[n++];
}

/* the delta that takes pose a to pose b over their frames */
static void linear_delta(const ez2_str_key *a, const ez2_str_key *b, float *d)
{
    float ca[CH], cb[CH];
    float fr = (float)(b->framenum - a->framenum);
    int i;

    if (fr < 1.0f)
        fr = 1.0f;
    channels(a, ca);
    channels(b, cb);
    for (i = 0; i < CH; i++)
        d[i] = (cb[i] - ca[i]) / fr;
}

ez2_tween_kind ez2_tween_kind_of(const ez2_str_layer *L, int pose)
{
    int di = ez2_tween_delta_of(L, pose), ni, i, zero = 1;
    float dc[CH], want[CH];

    if (di < 0)
        return EZ2_TWEEN_NONE;
    channels(&L->keys[di], dc);
    for (i = 0; i < CH; i++)
        if (dc[i] != 0.0f)
            zero = 0;
    if (zero)
        return EZ2_TWEEN_HOLD;
    ni = ez2_tween_next_pose(L, di);
    if (ni < 0)
        return EZ2_TWEEN_CUSTOM;
    linear_delta(&L->keys[pose], &L->keys[ni], want);
    /* the authoring tool divided in its own precision; a float's worth of
     * slack either way is still "reaches the next pose" */
    for (i = 0; i < CH; i++) {
        /* NOT A NUMBER IS NOT A MATCH: bg/minus1/-1try.str carries NaN in
         * its poses and plain numbers in its deltas, and every comparison
         * with a NaN is false - so without this its deltas read as LINEAR
         * and re-deriving them wrote NaN where the file had a number. */
        if (isnan(dc[i]) || isnan(want[i]) || isinf(dc[i]) || isinf(want[i])) {
            if (!(isnan(dc[i]) && isnan(want[i])) && dc[i] != want[i])
                return EZ2_TWEEN_CUSTOM;
            continue;
        }
        if (fabsf(dc[i] - want[i]) > 1e-5f * fmaxf(1.0f, fabsf(want[i])) + 1e-6f)
            return EZ2_TWEEN_CUSTOM;
    }
    return EZ2_TWEEN_LINEAR;
}

int ez2_tween_sample(const ez2_str *s, int layer, int frame, ez2_str_key *out)
{
    ez2_str_player p;
    int ok;

    if (!s || layer < 0 || layer >= s->layer_count || frame < 0)
        return 0;
    if (!ez2_str_player_init(&p, s, 0))
        return 0;
    ez2_str_player_seek(&p, frame);
    ok = !p.finished && p.played == frame + 1 && p.rows[layer].drawn;
    if (ok && out)
        *out = p.rows[layer].out;
    ez2_str_player_free(&p);
    return ok;
}

/* ---- the list ------------------------------------------------------------ */

static int insert_keys(ez2_str_layer *L, int at, const ez2_str_key *k, int n)
{
    ez2_str_key *grown = (ez2_str_key *)realloc(L->keys,
                                                (size_t)(L->key_count + n) * sizeof *grown);
    if (!grown)
        return 0;
    L->keys = grown;
    memmove(&L->keys[at + n], &L->keys[at], (size_t)(L->key_count - at) * sizeof *grown);
    memcpy(&L->keys[at], k, (size_t)n * sizeof *k);
    L->key_count += n;
    return 1;
}

static void remove_keys(ez2_str_layer *L, int at, int n)
{
    memmove(&L->keys[at], &L->keys[at + n],
            (size_t)(L->key_count - at - n) * sizeof *L->keys);
    L->key_count -= n;
}

/* where a pose at `frame` goes: before the first key of a later frame */
static int slot_for(const ez2_str_layer *L, int frame)
{
    int j;

    for (j = 0; j < L->key_count; j++)
        if (L->keys[j].framenum > frame)
            return j;
    return L->key_count;
}

static ez2_str_key zero_delta(int frame)
{
    ez2_str_key d;

    memset(&d, 0, sizeof d);
    d.framenum = frame;
    d.frametype = 1;
    d.anim_delta = INFINITY;            /* a still cell (strplay's speed guard) */
    return d;
}

/* ---- editing --------------------------------------------------------------- */

int ez2_tween_set_linear(ez2_str_layer *L, int pose)
{
    int di, ni;
    float d[CH];

    if (!ez2_tween_is_pose(L, pose))
        return 0;
    ni = ez2_tween_next_pose(L, pose);
    if (ni < 0)
        return 0;
    di = ez2_tween_delta_of(L, pose);
    if (di < 0) {
        ez2_str_key z = zero_delta(L->keys[pose].framenum);
        if (!insert_keys(L, pose + 1, &z, 1))
            return 0;
        di = pose + 1;
        ni++;
    }
    linear_delta(&L->keys[pose], &L->keys[ni], d);
    set_channels(&L->keys[di], d);
    return 1;
}

int ez2_tween_set_hold(ez2_str_layer *L, int pose)
{
    int di = ez2_tween_delta_of(L, pose);
    float z[CH];

    if (!ez2_tween_is_pose(L, pose))
        return 0;
    if (di >= 0) {
        memset(z, 0, sizeof z);
        set_channels(&L->keys[di], z);
    }
    return 1;
}

int ez2_tween_ensure_delta(ez2_str_layer *L, int pose)
{
    int di = ez2_tween_delta_of(L, pose);
    ez2_str_key z;

    if (di >= 0 || !ez2_tween_is_pose(L, pose))
        return di;
    z = zero_delta(L->keys[pose].framenum);
    return insert_keys(L, pose + 1, &z, 1) ? pose + 1 : -1;
}

/* re-derive the pose at `frame` after an edit: toward its next pose, or a
 * hold when it no longer has one (it was LINEAR before the edit) */
static void relink(ez2_str_layer *L, int frame)
{
    int p = ez2_tween_pose_at(L, frame);

    if (p < 0)
        return;
    if (ez2_tween_next_pose(L, p) >= 0)
        ez2_tween_set_linear(L, p);
    else
        ez2_tween_set_hold(L, p);
}

static ez2_str_key default_pose(int frame)
{
    static const float quad[8] = { -64, 64, 64, -64, -64, -64, 64, 64 };
    ez2_str_key k;
    int i;

    memset(&k, 0, sizeof k);
    k.framenum = frame;
    k.pos[0] = 320; k.pos[1] = 240;
    k.uv0[2] = k.uv0[3] = 1;
    k.uv1[2] = k.uv1[3] = 1;
    memcpy(k.quad, quad, sizeof quad);
    for (i = 0; i < 4; i++) k.color[i] = 255;
    k.src_blend = 5;
    k.dst_blend = 6;
    k.anim_delta = INFINITY;
    return k;
}

int ez2_tween_add_pose(ez2_str *s, int layer, int frame, const ez2_str_key *fresh)
{
    ez2_str_layer *L;
    ez2_str_key pair[2];
    int a, n = 1, at;

    if (!s || layer < 0 || layer >= s->layer_count || frame < 0)
        return -1;
    L = &s->layers[layer];
    at = ez2_tween_pose_at(L, frame);
    if (at >= 0)
        return at;
    a = ez2_tween_active(L, frame);
    if (a < 0) {
        pair[0] = fresh ? *fresh : default_pose(frame);
    } else if (L->keys[a].framenum > frame) {
        pair[0] = L->keys[a];           /* before the first pose: its copy */
    } else {
        int di = ez2_tween_delta_of(L, a);

        /* what the row holds after `frame` is played - so the pose copied
         * there changes nothing - and the delta in force, so the motion
         * goes on as it was */
        if (!ez2_tween_sample(s, layer, frame, &pair[0]))
            pair[0] = L->keys[a];
        if (di >= 0) {
            pair[1] = L->keys[di];
            pair[1].framenum = frame;
            n = 2;
            /* a ping-pong cell counts from its pose's frame: carry the
             * distance run so far, unfolded */
            if (pair[1].anim_type == 5) {
                float speed = pair[1].anim_delta;
                if (!(speed <= 100000.0f))
                    speed = 0.0f;
                pair[0].texture_id = L->keys[a].texture_id +
                                     (float)(frame - L->keys[a].framenum) * speed;
            }
        }
    }
    pair[0].framenum = frame;
    pair[0].frametype = 0;
    at = slot_for(L, frame);
    if (!insert_keys(L, at, pair, n))
        return -1;
    return at;
}

int ez2_tween_remove_pose(ez2_str_layer *L, int pose)
{
    int prev, n, prev_linear;

    if (!ez2_tween_is_pose(L, pose))
        return 0;
    prev = ez2_tween_prev_pose(L, pose);
    prev_linear = prev >= 0 && ez2_tween_kind_of(L, prev) == EZ2_TWEEN_LINEAR;
    n = ez2_tween_delta_of(L, pose) >= 0 ? 2 : 1;
    remove_keys(L, pose, n);
    if (prev_linear)
        relink(L, L->keys[prev].framenum);
    return 1;
}

int ez2_tween_move_pose(ez2_str_layer *L, int pose, int frame)
{
    ez2_str_key pair[2];
    int n, j, old_prev, new_prev = -1, at;
    int self_lin, old_lin, new_lin, old_frame = -1, new_frame = -1;

    if (!ez2_tween_is_pose(L, pose) || frame < 0)
        return -1;
    at = ez2_tween_pose_at(L, frame);
    if (at >= 0)
        return at == pose ? pose : -1;

    /* who was LINEAR before the move, by the frames that do not change */
    self_lin = ez2_tween_kind_of(L, pose) == EZ2_TWEEN_LINEAR;
    old_prev = ez2_tween_prev_pose(L, pose);
    old_lin = old_prev >= 0 && ez2_tween_kind_of(L, old_prev) == EZ2_TWEEN_LINEAR;
    if (old_lin)
        old_frame = L->keys[old_prev].framenum;
    for (j = 0; j < L->key_count; j++)
        if (j != pose && L->keys[j].frametype == 0 && L->keys[j].framenum < frame &&
            (new_prev < 0 || L->keys[j].framenum >= L->keys[new_prev].framenum))
            new_prev = j;
    new_lin = new_prev >= 0 && ez2_tween_kind_of(L, new_prev) == EZ2_TWEEN_LINEAR;
    if (new_lin)
        new_frame = L->keys[new_prev].framenum;

    n = ez2_tween_delta_of(L, pose) >= 0 ? 2 : 1;
    memcpy(pair, &L->keys[pose], (size_t)n * sizeof *pair);
    remove_keys(L, pose, n);
    pair[0].framenum = frame;
    if (n == 2)
        pair[1].framenum = frame;
    at = slot_for(L, frame);
    if (!insert_keys(L, at, pair, n))
        return -1;

    if (old_lin)
        relink(L, old_frame);
    if (new_lin && new_frame != old_frame)
        relink(L, new_frame);
    if (self_lin)
        relink(L, frame);
    return ez2_tween_pose_at(L, frame);
}

static float ease_io(float t)
{
    return t < 0.5f ? 2.0f * t * t : 1.0f - (-2.0f * t + 2.0f) * (-2.0f * t + 2.0f) / 2.0f;
}

int ez2_tween_ease(ez2_str_layer *L, int pose, int pieces)
{
    ez2_str_key a, b, pair[2];
    float ca[CH], cb[CH], cm[CH];
    int bi, f0, f1, s, i, added = 0, di;

    if (!ez2_tween_is_pose(L, pose))
        return -1;
    bi = ez2_tween_next_pose(L, pose);
    if (bi < 0)
        return -1;
    a = L->keys[pose];
    b = L->keys[bi];
    f0 = a.framenum;
    f1 = b.framenum;
    if (pieces > f1 - f0) pieces = f1 - f0;
    if (pieces < 2) pieces = 2;
    di = ez2_tween_delta_of(L, pose);
    channels(&a, ca);
    channels(&b, cb);
    for (s = 1; s < pieces; s++) {
        float t = (float)s / (float)pieces, e = ease_io(t);
        int f = (int)lroundf((float)f0 + (float)(f1 - f0) * t);

        if (ez2_tween_pose_at(L, f) >= 0)
            continue;
        for (i = 0; i < CH; i++) {
            cm[i] = ca[i] + (cb[i] - ca[i]) * e;
            if (i < 15)                 /* pos, quad, colour, angle: whole units */
                cm[i] = roundf(cm[i]);
        }
        pair[0] = a;
        set_channels(&pair[0], cm);
        pair[0].framenum = f;
        pair[1] = zero_delta(f);
        if (di >= 0) {
            pair[1].anim_type = L->keys[di].anim_type;
            pair[1].anim_delta = L->keys[di].anim_delta;
        }
        if (!insert_keys(L, slot_for(L, f), pair, 2))
            return -1;
        added++;
    }
    /* the chain a .. b, every piece LINEAR to the next */
    for (i = ez2_tween_pose_at(L, f0); i >= 0 && L->keys[i].framenum < f1;
         i = ez2_tween_next_pose(L, i))
        ez2_tween_set_linear(L, i);
    return added;
}

void ez2_tween_edit_begin(const ez2_str_layer *L, int pose, ez2_tween_edit *e)
{
    int prev;

    e->self_frame = e->prev_frame = -1;
    if (!ez2_tween_is_pose(L, pose))
        return;
    if (ez2_tween_kind_of(L, pose) == EZ2_TWEEN_LINEAR)
        e->self_frame = L->keys[pose].framenum;
    prev = ez2_tween_prev_pose(L, pose);
    if (prev >= 0 && ez2_tween_kind_of(L, prev) == EZ2_TWEEN_LINEAR)
        e->prev_frame = L->keys[prev].framenum;
}

void ez2_tween_edit_end(ez2_str_layer *L, const ez2_tween_edit *e)
{
    if (e->self_frame >= 0)
        relink(L, e->self_frame);
    if (e->prev_frame >= 0)
        relink(L, e->prev_frame);
}

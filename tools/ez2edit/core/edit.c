/* The clip editor's edits beyond one pose. See edit.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE. */
#include "edit.h"
#include "tween.h"

#include "../../../ez2/clipjson.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define HEADER "ez2edit-key"

static int grow_layers(ez2_str *s, int n)
{
    ez2_str_layer *l = (ez2_str_layer *)realloc(s->layers, (size_t)n * sizeof *l);
    if (!l)
        return 0;
    s->layers = l;
    return 1;
}

int ez2_edit_layer_add(ez2_str *s, int at)
{
    if (at < 1) at = 1;
    if (at > s->layer_count) at = s->layer_count;
    if (s->layer_count == 0)
        at = 0;
    if (!grow_layers(s, s->layer_count + 1))
        return -1;
    memmove(&s->layers[at + 1], &s->layers[at],
            (size_t)(s->layer_count - at) * sizeof *s->layers);
    memset(&s->layers[at], 0, sizeof *s->layers);
    s->layer_count++;
    return at;
}

int ez2_edit_layer_duplicate(ez2_str *s, int L)
{
    ez2_str one, copy;
    int at;

    if (L < 0 || L >= s->layer_count)
        return -1;
    /* a deep copy of the one layer, through ez2_str_copy */
    memset(&one, 0, sizeof one);
    one.layer_count = 1;
    one.layers = &s->layers[L];
    if (ez2_str_copy(&one, &copy) != EZ2_STR_OK)
        return -1;
    at = L + 1;
    if (!grow_layers(s, s->layer_count + 1)) {
        ez2_str_free(&copy);
        return -1;
    }
    memmove(&s->layers[at + 1], &s->layers[at],
            (size_t)(s->layer_count - at) * sizeof *s->layers);
    s->layers[at] = copy.layers[0];     /* its arrays move in */
    free(copy.layers);
    s->layer_count++;
    return at;
}

int ez2_edit_layer_delete(ez2_str *s, int L)
{
    ez2_str_layer *la;

    if (L < 1 || L >= s->layer_count)
        return 0;
    la = &s->layers[L];
    free(la->textures);
    free(la->rects);
    free(la->keys);
    memmove(&s->layers[L], &s->layers[L + 1],
            (size_t)(s->layer_count - L - 1) * sizeof *s->layers);
    s->layer_count--;
    return 1;
}

int ez2_edit_layer_move(ez2_str *s, int from, int to)
{
    ez2_str_layer tmp;

    if (from < 1 || to < 1 || from >= s->layer_count || to >= s->layer_count)
        return 0;
    if (from == to)
        return 1;
    tmp = s->layers[from];
    if (from < to)
        memmove(&s->layers[from], &s->layers[from + 1], (size_t)(to - from) * sizeof tmp);
    else
        memmove(&s->layers[to + 1], &s->layers[to], (size_t)(from - to) * sizeof tmp);
    s->layers[to] = tmp;
    return 1;
}

int ez2_edit_texture_index(ez2_str *s, int L, const char *name)
{
    ez2_str_layer *la;
    char (*t)[EZ2_STR_NAME];
    int i;

    if (L < 0 || L >= s->layer_count || !name)
        return -1;
    la = &s->layers[L];
    for (i = 0; i < la->texture_count; i++)
        if (strcasecmp(la->textures[i], name) == 0)
            return i;
    t = (char (*)[EZ2_STR_NAME])realloc(la->textures, (size_t)(la->texture_count + 1) * EZ2_STR_NAME);
    if (!t)
        return -1;
    la->textures = t;
    memset(la->textures[la->texture_count], 0, EZ2_STR_NAME);
    snprintf(la->textures[la->texture_count], EZ2_STR_NAME, "%s", name);
    if (la->rects) {
        ez2_str_rect *r = (ez2_str_rect *)realloc(la->rects, (size_t)(la->texture_count + 1) * sizeof *r);
        if (!r)
            return -1;
        la->rects = r;
        memset(&la->rects[la->texture_count], 0, sizeof *r);
    }
    return la->texture_count++;
}

char *ez2_edit_copy_pose(const ez2_str *s, int L, int pose, int linear)
{
    const ez2_str_layer *la;
    ez2_str one;
    ez2_str_layer lay;
    ez2_str_key keys[2];
    char tex[1][EZ2_STR_NAME];
    char *json = 0, *out;
    size_t n = 0;
    int di, cell;

    if (L < 0 || L >= s->layer_count || !ez2_tween_is_pose(&s->layers[L], pose))
        return 0;
    la = &s->layers[L];
    di = ez2_tween_delta_of(la, pose);
    memset(&one, 0, sizeof one);
    memset(&lay, 0, sizeof lay);
    one.variant = EZ2_STR_V148;
    one.fps = s->fps;
    one.frame_count = 1;
    one.layer_count = 1;
    one.layers = &lay;
    keys[0] = la->keys[pose];
    lay.key_count = 1;
    if (di >= 0) {
        keys[1] = la->keys[di];
        lay.key_count = 2;
    }
    lay.keys = keys;
    cell = (int)keys[0].texture_id;
    memset(tex, 0, sizeof tex);
    if (cell >= 0 && cell < la->texture_count) {
        memcpy(tex[0], la->textures[cell], EZ2_STR_NAME);
        lay.textures = tex;
        lay.texture_count = 1;
        keys[0].texture_id = 0;         /* the one texture it carries */
    }
    if (ez2_str_to_json(&one, &json, &n) != 0 || !json)
        return 0;
    out = (char *)malloc(n + 64);
    if (out)
        snprintf(out, n + 64, HEADER " linear=%d\n%s", linear ? 1 : 0, json);
    free(json);
    return out;
}

int ez2_edit_paste_pose(ez2_str *s, int L, int frame, const char *text)
{
    ez2_str one;
    ez2_str_layer *la;
    ez2_str_key pair[2];
    ez2_tween_edit prev;
    const char *nl;
    int linear = 0, n, at, old, before;

    if (!text || strncmp(text, HEADER, strlen(HEADER)) != 0 || L < 0 || L >= s->layer_count)
        return -1;
    nl = strchr(text, '\n');
    if (!nl)
        return -1;
    sscanf(text + strlen(HEADER), " linear=%d", &linear);
    memset(&one, 0, sizeof one);
    if (ez2_str_from_json(nl + 1, strlen(nl + 1), &one) != 0 || one.layer_count < 1 ||
        one.layers[0].key_count < 1 || one.layers[0].keys[0].frametype != 0) {
        ez2_str_free(&one);
        return -1;
    }
    n = one.layers[0].key_count >= 2 ? 2 : 1;
    memcpy(pair, one.layers[0].keys, (size_t)n * sizeof *pair);
    pair[0].framenum = frame;
    if (n == 2)
        pair[1].framenum = frame;
    if (one.layers[0].texture_count > 0) {
        int t = ez2_edit_texture_index(s, L, one.layers[0].textures[0]);
        if (t >= 0)
            pair[0].texture_id = (float)t;
    }
    ez2_str_free(&one);

    la = &s->layers[L];
    old = ez2_tween_pose_at(la, frame);
    if (old >= 0)
        ez2_tween_remove_pose(la, old);
    /* the pose before it, if it tweened to what came next, now tweens to this */
    before = -1;
    for (at = 0; at < la->key_count; at++)
        if (la->keys[at].frametype == 0 && la->keys[at].framenum < frame)
            before = at;
    ez2_tween_edit_begin(la, before, &prev);   /* `before`'s own segment is what changes */
    for (at = 0; at < la->key_count && la->keys[at].framenum <= frame; at++)
        ;
    {
        ez2_str_key *k = (ez2_str_key *)realloc(la->keys, (size_t)(la->key_count + n) * sizeof *k);
        if (!k)
            return -1;
        la->keys = k;
        memmove(&la->keys[at + n], &la->keys[at], (size_t)(la->key_count - at) * sizeof *k);
        memcpy(&la->keys[at], pair, (size_t)n * sizeof *pair);
        la->key_count += n;
    }
    /* `before`'s own segment ends here now: its self_frame is what relinks */
    if (prev.self_frame >= 0) {
        ez2_tween_edit e = { prev.self_frame, -1 };
        ez2_tween_edit_end(la, &e);
    }
    /* copied LINEAR: re-derived toward its new next pose, or a hold when
     * it has none (relink's rule) */
    if (linear && ez2_tween_delta_of(la, at) >= 0) {
        ez2_tween_edit e = { frame, -1 };
        ez2_tween_edit_end(la, &e);
    }
    return ez2_tween_pose_at(la, frame);
}

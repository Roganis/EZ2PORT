/* The .str clip player, headless: the engine's tween rules on synthetic
 * clips, and - when EZ2_ROOT points at the game - on bg/Feel/s01.str.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "../ez2/strplay.h"
#include "../ez2/file.h"
#include "../ez2/vfs.h"

#include <math.h>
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

/* ---- a clip built by hand ------------------------------------------------- */

static ez2_str_key *key(ez2_str_layer *la, int frame, int type)
{
    ez2_str_key *k;
    la->keys = (ez2_str_key *)realloc(la->keys, (size_t)(la->key_count + 1) * sizeof *k);
    k = &la->keys[la->key_count++];
    memset(k, 0, sizeof *k);
    k->framenum = frame;
    k->frametype = type;
    return k;
}

static ez2_str_key *pose(ez2_str_layer *la, int frame, float alpha)
{
    ez2_str_key *k = key(la, frame, 0);
    k->pos[0] = 320.0f; k->pos[1] = 240.0f;
    k->quad[0] = -64; k->quad[1] = 64; k->quad[2] = 64; k->quad[3] = -64;
    k->quad[4] = -64; k->quad[5] = -64; k->quad[6] = 64; k->quad[7] = 64;
    k->uv0[2] = 1.0f; k->uv0[3] = 1.0f;
    k->color[0] = k->color[1] = k->color[2] = 255.0f;
    k->color[3] = alpha;
    k->src_blend = 5; k->dst_blend = 6;
    k->anim_delta = 1e30f;                    /* the +inf a still layer carries */
    return k;
}

static ez2_str_key *delta(ez2_str_layer *la, int frame)
{
    ez2_str_key *k = key(la, frame, 1);
    k->anim_delta = 1e30f;
    return k;
}

static void clip_init(ez2_str *c, int layers)
{
    memset(c, 0, sizeof *c);
    c->fps = 60;
    c->layer_count = layers;
    c->layers = (ez2_str_layer *)calloc((size_t)layers, sizeof *c->layers);
}

static void clip_free(ez2_str *c)
{
    int L;
    for (L = 0; L < c->layer_count; L++)
        free(c->layers[L].keys);
    free(c->layers);
}

static int near(float a, float b) { return fabs((double)a - (double)b) < 0.01; }

/* Layer 0 empty (the clear slot), layer 1: alpha 0 at 0, +5.1 a frame, 255
 * at 50, hold, -2.55 a frame from 100, 0 at 200 - bg/Feel/s01.str's shape. */
static void test_fade(void)
{
    ez2_str c;
    ez2_str_player p;
    const ez2_str_key *d;

    clip_init(&c, 2);
    c.frame_count = 200;
    pose(&c.layers[1], 0, 0.0f);
    delta(&c.layers[1], 0)->color[3] = 5.1f;
    pose(&c.layers[1], 50, 255.0f);
    delta(&c.layers[1], 50);
    pose(&c.layers[1], 100, 255.0f);
    delta(&c.layers[1], 100)->color[3] = -2.55f;
    pose(&c.layers[1], 200, 0.0f);

    check(ez2_str_player_init(&p, &c, 0), "player attaches");
    check(p.fc == 1, "an empty row 0 is exempt from the retire count");

    ez2_str_player_seek(&p, 0);
    d = ez2_str_player_row(&p, 1);
    check(d && near(d->color[3], 0.0f), "frame 0: the pose, alpha 0");
    check(ez2_str_player_row(&p, 0) == 0, "an empty row draws nothing");
    ez2_str_player_seek(&p, 25);
    d = ez2_str_player_row(&p, 1);
    check(d && near(d->color[3], 25 * 5.1f), "frame 25: 25 deltas in, alpha 127.5");
    check(p.played == 26, "26 ticks run");
    ez2_str_player_seek(&p, 49);
    d = ez2_str_player_row(&p, 1);
    check(d && near(d->color[3], 49 * 5.1f), "frame 49: alpha 249.9");
    ez2_str_player_seek(&p, 50);
    d = ez2_str_player_row(&p, 1);
    check(d && near(d->color[3], 255.0f), "frame 50: the pose snaps to 255 exactly");
    ez2_str_player_seek(&p, 150);
    d = ez2_str_player_row(&p, 1);
    check(d && near(d->color[3], 255.0f - 50 * 2.55f), "frame 150: fading out, 127.5");
    ez2_str_player_seek(&p, 200);
    d = ez2_str_player_row(&p, 1);
    check(d && near(d->color[3], 0.0f) && p.rows[1].cursor == -1,
          "frame 200: the last pose draws once and the row retires");
    ez2_str_player_seek(&p, 201);
    check(ez2_str_player_row(&p, 1) == 0 && ez2_str_player_finished(&p),
          "frame 201: a one-shot has finished, nothing draws");
    ez2_str_player_seek(&p, 500);
    check(ez2_str_player_finished(&p) && p.played == 201, "and stays finished, without ticking");

    /* rewind from outside */
    ez2_str_player_seek(&p, 10);
    d = ez2_str_player_row(&p, 1);
    check(d && near(d->color[3], 10 * 5.1f) && !ez2_str_player_finished(&p),
          "an earlier frame rewinds and replays");
    ez2_str_player_free(&p);
    clip_free(&c);
}

/* A zoom and a pan: quad and uv deltas, which the pose-lerping drawer
 * dropped. bg/Blue/conti01.str's shape. */
static void test_deltas(void)
{
    ez2_str c;
    ez2_str_player p;
    const ez2_str_key *d;
    ez2_str_key *k;

    clip_init(&c, 2);
    pose(&c.layers[1], 0, 255.0f)->uv0[0] = -1.4f;
    k = delta(&c.layers[1], 0);
    k->uv0[0] = 0.002f; k->quad[0] = -1.0f; k->quad[1] = 1.0f; k->pos[0] = -0.5f;
    k->rotation = 2.0f;
    pose(&c.layers[1], 100, 255.0f);

    ez2_str_player_init(&p, &c, 0);
    ez2_str_player_seek(&p, 40);
    d = ez2_str_player_row(&p, 1);
    check(d && near(d->uv0[0], -1.4f + 40 * 0.002f), "uv pans by the delta");
    check(d && near(d->quad[0], -64 - 40) && near(d->quad[1], 64 + 40), "the quad zooms by the delta");
    check(d && near(d->pos[0], 320 - 20), "the position moves by the delta");
    check(d && near(d->rotation, 80), "the angle turns by the delta");
    ez2_str_player_free(&p);
    clip_free(&c);
}

/* Two rows, the last key at 30: the period is 31 frames (0..30 drawn),
 * a rewind at 31, and a seek far past the end TERMINATES. */
static void test_loop(void)
{
    ez2_str c;
    ez2_str_player p;
    const ez2_str_key *d;

    clip_init(&c, 3);
    pose(&c.layers[1], 0, 10.0f);  delta(&c.layers[1], 0)->color[3] = 1.0f;
    pose(&c.layers[1], 30, 99.0f);
    pose(&c.layers[2], 0, 50.0f);  delta(&c.layers[2], 0);
    pose(&c.layers[2], 20, 60.0f);

    ez2_str_player_init(&p, &c, 1);
    check(p.fc == 2, "two tracked rows must retire");
    ez2_str_player_seek(&p, 25);
    check(ez2_str_player_row(&p, 2) == 0, "frame 25: the short row has retired");
    d = ez2_str_player_row(&p, 1);
    check(d && near(d->color[3], 35.0f), "  ...the long one still runs");
    ez2_str_player_seek(&p, 30);
    d = ez2_str_player_row(&p, 1);
    check(d && near(d->color[3], 99.0f) && p.retired == 2, "frame 30: the last pose, both retired");
    ez2_str_player_seek(&p, 31);
    d = ez2_str_player_row(&p, 1);
    check(d && near(d->color[3], 10.0f) && p.f8 == 1 && p.played == 32,
          "frame 31: the loop rewinds to the first pose, `played` keeps counting");
    d = ez2_str_player_row(&p, 2);
    check(d && near(d->color[3], 50.0f), "  ...and the short row is back");
    ez2_str_player_seek(&p, 31 * 100 + 12);
    d = ez2_str_player_row(&p, 1);
    check(d && near(d->color[3], 22.0f) && p.played == 31 * 100 + 13,
          "a seek 100 periods ahead terminates, at frame 12 of the period");
    ez2_str_player_seek(&p, 31 * 100 + 11);
    check(p.played == 31 * 100 + 12, "one frame back is a rewind and a replay");
    ez2_str_player_free(&p);
    clip_free(&c);
}

/* The cell index under the frame modes, and the +inf speed guard. */
static void test_cells(void)
{
    ez2_str c;
    ez2_str_player p;
    const ez2_str_key *d;
    ez2_str_key *k;

    clip_init(&c, 2);
    c.layers[1].texture_count = 4;
    pose(&c.layers[1], 0, 255.0f);
    k = delta(&c.layers[1], 0); k->anim_type = 2; k->anim_delta = 0.5f;   /* clamp */
    pose(&c.layers[1], 20, 255.0f);
    k = delta(&c.layers[1], 20); k->anim_type = 3; k->anim_delta = 1.0f;  /* wrap */
    pose(&c.layers[1], 40, 255.0f);
    k = delta(&c.layers[1], 40); k->anim_type = 5; k->anim_delta = 1.0f;  /* ping-pong */
    pose(&c.layers[1], 60, 255.0f);
    k = delta(&c.layers[1], 60); k->anim_type = 3;                         /* +inf: still */
    pose(&c.layers[1], 80, 255.0f);

    ez2_str_player_init(&p, &c, 0);
    ez2_str_player_seek(&p, 4);
    d = ez2_str_player_row(&p, 1);
    check(d && (int)d->texture_id == 2, "mode 2: cell 2 after four half-steps");
    ez2_str_player_seek(&p, 15);
    d = ez2_str_player_row(&p, 1);
    check(d && (int)d->texture_id == 3, "mode 2: clamps at the last cell");
    ez2_str_player_seek(&p, 25);
    d = ez2_str_player_row(&p, 1);
    check(d && (int)d->texture_id == 1, "mode 3: wraps (5 steps over 4 cells = 1)");
    ez2_str_player_seek(&p, 44);
    d = ez2_str_player_row(&p, 1);
    check(d && (int)d->texture_id == 2, "mode 5: ping-pong folds 4 over 3 to 2");
    ez2_str_player_seek(&p, 75);
    d = ez2_str_player_row(&p, 1);
    check(d && (int)d->texture_id == 0, "an infinite speed is zero: the cell holds");
    ez2_str_player_free(&p);
    clip_free(&c);
}

/* The shipped fade, when the game is at hand. */
static void test_feel(void)
{
    const char *root = getenv("EZ2_ROOT");
    char path[2048];
    unsigned char *bytes;
    size_t n;
    ez2_str c;
    ez2_str_player p;
    const ez2_str_key *d;

    if (!root || !root[0]) {
        printf("skip: EZ2_ROOT unset - bg/Feel/s01.str not played\n");
        return;
    }
    if (!ez2_vfs_resolve(root, "bg\\Feel\\s01.str", path, sizeof path) ||
        !(bytes = ez2_file_read(path, &n))) {
        printf("skip: bg/Feel/s01.str not found\n");
        return;
    }
    if (ez2_str_parse(bytes, n, &c) != EZ2_STR_OK) {
        check(0, "s01.str parses");
        free(bytes);
        return;
    }
    free(bytes);
    ez2_str_player_init(&p, &c, 0);
    ez2_str_player_seek(&p, 25);
    d = ez2_str_player_row(&p, 1);
    check(d && near(d->color[3], 25 * 5.1f), "Feel s01 layer 1 at 25: alpha 127.5, mid fade-in");
    ez2_str_player_seek(&p, 50);
    d = ez2_str_player_row(&p, 1);
    check(d && near(d->color[3], 255.0f), "  ...at 50: 255");
    ez2_str_player_seek(&p, 490);
    d = ez2_str_player_row(&p, 1);
    check(d && near(d->color[3], 255.0f - 50 * 2.55f), "  ...at 490: 127.5, mid fade-out");
    ez2_str_player_free(&p);
    ez2_str_free(&c);
}

int main(void)
{
    test_fade();
    test_deltas();
    test_loop();
    test_cells();
    test_feel();
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}

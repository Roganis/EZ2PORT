/* The editor's undo stack. See cmd.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE. */
#include "cmd.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEPTH 200

int ez2_str_equal(const ez2_str *a, const ez2_str *b)
{
    int L;

    if (a->variant != b->variant || a->fps != b->fps || a->frame_count != b->frame_count ||
        a->layer_count != b->layer_count || a->subtype != b->subtype)
        return 0;
    for (L = 0; L < a->layer_count; L++) {
        const ez2_str_layer *x = &a->layers[L], *y = &b->layers[L];
        if (x->texture_count != y->texture_count || x->key_count != y->key_count)
            return 0;
        if (x->texture_count > 0 &&
            memcmp(x->textures, y->textures, (size_t)x->texture_count * EZ2_STR_NAME) != 0)
            return 0;
        /* NO RECTS IS EVERY RECT UNSET (ez2/str.h: the whole file): a layer
         * the editor made has none, the JSON reader always allocates them */
        {
            int t;
            for (t = 0; t < x->texture_count; t++) {
                ez2_str_rect zero, rx, ry;
                memset(&zero, 0, sizeof zero);
                rx = x->rects && x->rects[t].valid ? x->rects[t] : zero;
                ry = y->rects && y->rects[t].valid ? y->rects[t] : zero;
                if (memcmp(&rx, &ry, sizeof rx) != 0)
                    return 0;
            }
        }
        /* ez2_str_key is ints and floats with no padding: the bits are the key */
        if (x->key_count > 0 &&
            memcmp(x->keys, y->keys, (size_t)x->key_count * sizeof *x->keys) != 0)
            return 0;
    }
    return 1;
}

void ez2_cmd_init(ez2_cmd_stack *c)
{
    memset(c, 0, sizeof *c);
    c->next_rev = 1;
}

static void drop_redo(ez2_cmd_stack *c)
{
    int i;
    for (i = 0; i < c->nredo; i++)
        ez2_str_free(&c->redo[i].str);
    c->nredo = 0;
}

void ez2_cmd_free(ez2_cmd_stack *c)
{
    int i;
    for (i = 0; i < c->nundo; i++)
        ez2_str_free(&c->undo[i].str);
    drop_redo(c);
    if (c->open)
        ez2_str_free(&c->before);
    free(c->undo);
    free(c->redo);
    memset(c, 0, sizeof *c);
}

static int grow(ez2_cmd_stack *c)
{
    if (c->cap == 0) {
        c->undo = (ez2_cmd_state *)calloc(DEPTH, sizeof *c->undo);
        c->redo = (ez2_cmd_state *)calloc(DEPTH, sizeof *c->redo);
        if (!c->undo || !c->redo)
            return 0;
        c->cap = DEPTH;
    }
    return 1;
}

void ez2_cmd_begin(ez2_cmd_stack *c, const ez2_str *doc, const char *label)
{
    if (c->open++)
        return;                         /* merged into the outer command */
    ez2_str_copy(doc, &c->before);
    snprintf(c->label, sizeof c->label, "%s", label ? label : "edit");
}

int ez2_cmd_is_open(const ez2_cmd_stack *c)
{
    return c->open > 0;
}

int ez2_cmd_end(ez2_cmd_stack *c, const ez2_str *doc)
{
    ez2_cmd_state *s;

    if (c->open == 0 || --c->open > 0)
        return 0;
    if (ez2_str_equal(&c->before, doc) || !grow(c)) {
        ez2_str_free(&c->before);
        return 0;
    }
    if (c->nundo == c->cap) {           /* the oldest falls off */
        ez2_str_free(&c->undo[0].str);
        memmove(&c->undo[0], &c->undo[1], (size_t)(c->cap - 1) * sizeof *c->undo);
        c->nundo--;
    }
    s = &c->undo[c->nundo++];
    s->str = c->before;                 /* the copy moves in */
    memset(&c->before, 0, sizeof c->before);
    snprintf(s->label, sizeof s->label, "%s", c->label);
    s->rev = c->rev;
    c->rev = c->next_rev++;
    drop_redo(c);
    return 1;
}

void ez2_cmd_cancel(ez2_cmd_stack *c, ez2_str *doc)
{
    if (c->open == 0)
        return;
    c->open = 0;
    ez2_str_free(doc);
    *doc = c->before;
    memset(&c->before, 0, sizeof c->before);
}

int ez2_cmd_undo(ez2_cmd_stack *c, ez2_str *doc)
{
    ez2_cmd_state *u, *r;
    ez2_str tmp;
    int rev;

    if (c->open) {
        c->open = 1;
        ez2_cmd_end(c, doc);
    }
    if (c->nundo == 0 || !grow(c))
        return 0;
    u = &c->undo[--c->nundo];
    r = &c->redo[c->nredo++];
    tmp = *doc;
    *doc = u->str;
    r->str = tmp;
    snprintf(r->label, sizeof r->label, "%s", u->label);
    rev = c->rev;
    c->rev = u->rev;
    r->rev = rev;
    return 1;
}

int ez2_cmd_redo(ez2_cmd_stack *c, ez2_str *doc)
{
    ez2_cmd_state *u, *r;
    ez2_str tmp;
    int rev;

    if (c->nredo == 0 || c->open)
        return 0;
    r = &c->redo[--c->nredo];
    u = &c->undo[c->nundo++];
    tmp = *doc;
    *doc = r->str;
    u->str = tmp;
    snprintf(u->label, sizeof u->label, "%s", r->label);
    rev = c->rev;
    c->rev = r->rev;
    u->rev = rev;
    return 1;
}

const char *ez2_cmd_undo_label(const ez2_cmd_stack *c)
{
    return c->nundo ? c->undo[c->nundo - 1].label : 0;
}

const char *ez2_cmd_redo_label(const ez2_cmd_stack *c)
{
    return c->nredo ? c->redo[c->nredo - 1].label : 0;
}

void ez2_cmd_mark_saved(ez2_cmd_stack *c)
{
    c->saved_rev = c->rev;
}

int ez2_cmd_dirty(const ez2_cmd_stack *c)
{
    return c->rev != c->saved_rev || c->open > 0;
}

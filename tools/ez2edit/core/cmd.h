/* The editor's undo stack (EZ2EDIT-ROADMAP.md step 2).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * EVERY EDIT IS BRACKETED: begin keeps a copy of the document as it was,
 * end files that copy under the edit's name. Undo swaps the document with
 * the copy, redo swaps it back - so "apply then undo gives the original
 * bytes" holds by construction, whatever the edit did. A clip is small (the
 * library's largest is a few hundred keys), so a whole copy per edit is
 * cheap; the stack keeps the last 200.
 *
 * A DRAG IS ONE COMMAND: begin at mouse-down, as many changes as the mouse
 * makes, end at release. A begin inside an open command does nothing, so
 * nested helpers merge into the outer one. An end that finds the document
 * unchanged files nothing (a click on a field is not an edit), and cancel
 * puts the document back as it was at begin.
 *
 * DIRTY is a revision number: every filed command is a new one, undo and
 * redo move back and forth between them, and the document is clean when
 * the revision is the one last saved - so undoing back to the saved state
 * is clean again.
 */
#ifndef EZ2EDIT_CMD_H
#define EZ2EDIT_CMD_H

#include "../../../ez2/str.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ez2_cmd_state {
    ez2_str str;
    char    label[64];
    int     rev;                /* the revision this state was */
} ez2_cmd_state;

typedef struct ez2_cmd_stack {
    ez2_cmd_state *undo, *redo;
    int nundo, nredo, cap;
    int open;                   /* nesting depth of begin */
    ez2_str before;             /* the document at the outer begin */
    char label[64];
    int rev, next_rev, saved_rev;
} ez2_cmd_stack;

void ez2_cmd_init(ez2_cmd_stack *c);
void ez2_cmd_free(ez2_cmd_stack *c);

void ez2_cmd_begin(ez2_cmd_stack *c, const ez2_str *doc, const char *label);
/* Returns 1 when a command was filed. */
int  ez2_cmd_end(ez2_cmd_stack *c, const ez2_str *doc);
void ez2_cmd_cancel(ez2_cmd_stack *c, ez2_str *doc);
int  ez2_cmd_is_open(const ez2_cmd_stack *c);

/* Swap `doc` with the state before the last command / after the last
 * undone one. Returns 1 when something changed. An open command is ended
 * first. */
int  ez2_cmd_undo(ez2_cmd_stack *c, ez2_str *doc);
int  ez2_cmd_redo(ez2_cmd_stack *c, ez2_str *doc);
const char *ez2_cmd_undo_label(const ez2_cmd_stack *c);   /* 0 when none */
const char *ez2_cmd_redo_label(const ez2_cmd_stack *c);

void ez2_cmd_mark_saved(ez2_cmd_stack *c);
int  ez2_cmd_dirty(const ez2_cmd_stack *c);

/* 1 when two clips are the same in every field the player or the writer
 * reads (floats compared as bits, so a NaN equals itself). */
int  ez2_str_equal(const ez2_str *a, const ez2_str *b);

#ifdef __cplusplus
}
#endif

#endif

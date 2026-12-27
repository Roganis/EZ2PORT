/* Song keys to numbers, whatever their case - a look-up, not a walk.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The game's own tables hold 436 songs and walk them; with thousands of added
 * songs a walk per song is what made the list slow to build. The keys are
 * POINTERS the caller keeps alive; the first of two equal keys is the one
 * found, as a walk from the top would. */
#ifndef EZ2_KEYMAP_H
#define EZ2_KEYMAP_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ez2_keymap {
    struct ez2_keymap_slot { const char *key; int value; } *slot;
    int cap, n;
} ez2_keymap;

/* Empty, with room for `expect` keys (it grows past them). 0 on no memory. */
int  ez2_keymap_init(ez2_keymap *m, int expect);
void ez2_keymap_free(ez2_keymap *m);
/* 1 when added, 0 when the key was there already (its value stays), -1 on no
 * memory. */
int  ez2_keymap_put(ez2_keymap *m, const char *key, int value);
/* The key's value, or -1. */
int  ez2_keymap_get(const ez2_keymap *m, const char *key);

#ifdef __cplusplus
}
#endif

#endif /* EZ2_KEYMAP_H */

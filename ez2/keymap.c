/* See keymap.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "keymap.h"
#include "util.h"

#include <stdlib.h>
#include <string.h>

/* ASCII case only, as ez2_ci_equal compares. */
static unsigned hash_of(const char *k)
{
    unsigned h = 2166136261u;

    for (; *k; k++) {
        unsigned char c = (unsigned char)*k;

        if (c >= 'A' && c <= 'Z')
            c = (unsigned char)(c + 32);
        h = (h ^ c) * 16777619u;
    }
    return h;
}

static struct ez2_keymap_slot *slot_of(const ez2_keymap *m, const char *key)
{
    unsigned mask = (unsigned)m->cap - 1, i = hash_of(key) & mask;

    while (m->slot[i].key && !ez2_ci_equal(m->slot[i].key, key))
        i = (i + 1) & mask;
    return &m->slot[i];
}

int ez2_keymap_init(ez2_keymap *m, int expect)
{
    int cap = 64;

    while (cap < expect * 2)
        cap *= 2;
    m->n = 0;
    m->slot = (struct ez2_keymap_slot *)calloc((size_t)cap, sizeof *m->slot);
    m->cap = m->slot ? cap : 0;
    return m->slot != 0;
}

void ez2_keymap_free(ez2_keymap *m)
{
    free(m->slot);
    memset(m, 0, sizeof *m);
}

int ez2_keymap_put(ez2_keymap *m, const char *key, int value)
{
    struct ez2_keymap_slot *s;

    if (!m->slot)
        return -1;
    if (m->n * 2 >= m->cap) {
        ez2_keymap big;
        int i;

        if (!ez2_keymap_init(&big, m->cap))
            return -1;
        for (i = 0; i < m->cap; i++)
            if (m->slot[i].key) {
                *slot_of(&big, m->slot[i].key) = m->slot[i];
                big.n++;
            }
        free(m->slot);
        *m = big;
    }
    s = slot_of(m, key);
    if (s->key)
        return 0;
    s->key = key;
    s->value = value;
    m->n++;
    return 1;
}

int ez2_keymap_get(const ez2_keymap *m, const char *key)
{
    const struct ez2_keymap_slot *s;

    if (!m->slot || !key)
        return -1;
    s = slot_of(m, key);
    return s->key ? s->value : -1;
}

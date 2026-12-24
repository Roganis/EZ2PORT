/* See selectcode.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "selectcode.h"

static const int kCode[] = { EZ2_CODE_FX1, EZ2_CODE_FX1, EZ2_CODE_FX1, -1 };

void ez2_select_code_tick(ez2_select_code *c, int pedal)
{
    /* 2 = held: down now and at the last tick */
    c->held = !pedal ? 0 : c->held ? 2 : 1;
    if (c->held != 2)
        c->len = 0;
}

int ez2_select_code_key(ez2_select_code *c, int code)
{
    int i;

    if (c->held != 2)
        return 0;
    c->seq[c->len++] = code;
    for (i = 0; i < c->len && kCode[i] == c->seq[i]; i++)
        ;
    if (i == c->len)
        return kCode[c->len] == -1;
    /* no prefix: a new run from this one alone. The code done is one key short
     * of that too, so the next FX1 is a first again. */
    c->seq[0] = code;
    c->len = 1;
    return 0;
}

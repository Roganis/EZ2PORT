/* EZ2AC `.scr` - the background scene timeline.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "scr.h"

#include <stdlib.h>
#include <string.h>

const char *ez2_scr_strerror(int err)
{
    switch (err) {
    case EZ2_SCR_OK:        return "ok";
    case EZ2_SCR_ERR_SHORT: return "too short";
    case EZ2_SCR_ERR_EMPTY: return "no .str references found";
    case EZ2_SCR_ERR_MEM:   return "out of memory";
    default:                return "unknown error";
    }
}

static unsigned int rd32(const unsigned char *p)
{
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
           ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

static int lower(int c)
{
    return (c >= 'A' && c <= 'Z') ? c + ('a' - 'A') : c;
}

static int name_char(int c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '-' || c == ' ' ||
           c == '.' || c == '&' || c == '\'' || c == '(' || c == ')' ||
           c == '+' || c == '!' || c == '~' || c == '@' || c == '#' ||
           c == '$' || c == '%' || c == '=' || c == '[' || c == ']';
}

/* Is the last extension of this name one a scene record can reference?
 * ".str" is the norm; ".bmp" occurs (bg/frantic/sdfdsfsdf.scr names
 * "back-tile.bmp" directly); no extension at all occurs too, in both the
 * legacy files and at least one SCR0 file (bg/rdm/old.error/rdm.scr names
 * "BACK"). Anything else is not a record, it is stray text. */
static int ext_ok(const unsigned char *d, size_t o, size_t len)
{
    size_t i;
    int dot = -1;

    for (i = 0; i < len; i++)
        if (d[o + i] == '.')
            dot = (int)i;
    if (dot < 0)
        return 1;                               /* bare stem */
    if (len - (size_t)dot != 4)
        return 0;
    return (lower(d[o + dot + 1]) == 's' && lower(d[o + dot + 2]) == 't' &&
            lower(d[o + dot + 3]) == 'r') ||
           (lower(d[o + dot + 1]) == 'b' && lower(d[o + dot + 2]) == 'm' &&
            lower(d[o + dot + 3]) == 'p');
}

/* Does a scene-record name start here? Returns its length, or 0. */
static size_t name_at(const unsigned char *d, size_t n, size_t o)
{
    size_t len = 0;

    while (o + len < n && len < EZ2_SCR_NAME && d[o + len] != 0) {
        if (!name_char(d[o + len]))
            return 0;
        len++;
    }
    if (o + len >= n || d[o + len] != 0)
        return 0;                               /* unterminated */
    if (len < 3)
        return 0;
    return ext_ok(d, o, len) ? len : 0;
}

int ez2_scr_is_cool(const ez2_scr_event *e)
{
    const char *p;

    for (p = e->name; *p; p++) {
        if (lower(p[0]) == 'c' && lower(p[1]) == 'o' &&
            lower(p[2]) == 'o' && lower(p[3]) == 'l')
            return 1;
        if (lower(p[0]) == 'i' && lower(p[1]) == 'b' && lower(p[2]) == 'a')
            return 1;
    }
    return 0;
}

void ez2_scr_free(ez2_scr *s)
{
    if (s == 0)
        return;
    free(s->events);
    s->events = 0;
    s->count = 0;
}

int ez2_scr_parse(const unsigned char *data, size_t n, ez2_scr *out)
{
    size_t o;
    int cap = 64;

    memset(out, 0, sizeof *out);
    if (n < 12)
        return EZ2_SCR_ERR_SHORT;

    out->has_magic = (memcmp(data, "SCR0", 4) == 0);

    out->events = (ez2_scr_event *)malloc((size_t)cap * sizeof *out->events);
    if (out->events == 0)
        return EZ2_SCR_ERR_MEM;

    /* Start at 8 so the two words in front of the earliest possible name are
     * inside the file. A name never begins before the header anyway. */
    for (o = 8; o < n; o++) {
        size_t len = name_at(data, n, o);
        ez2_scr_event *e;
        unsigned int type;

        if (len == 0)
            continue;

        /* The type word is the second check, and it is what lets the name rule
         * above stay loose enough for bare stems: a real record's type is a
         * small enum, while four bytes of ASCII read as a u32 never is. */
        type = rd32(data + o - 4);
        if (type > 255)
            continue;

        if (out->count == cap) {
            ez2_scr_event *bigger = (ez2_scr_event *)realloc(
                out->events, (size_t)cap * 2 * sizeof *out->events);
            if (bigger == 0) {
                ez2_scr_free(out);
                return EZ2_SCR_ERR_MEM;
            }
            out->events = bigger;
            cap *= 2;
        }

        e = &out->events[out->count++];
        e->tick = rd32(data + o - 8);
        e->type = type;
        memcpy(e->name, data + o, len);
        e->name[len] = 0;

        /* Skip past this name so a substring inside it cannot match again. */
        o += len;
    }

    if (out->count == 0) {
        ez2_scr_free(out);
        return EZ2_SCR_ERR_EMPTY;
    }
    return EZ2_SCR_OK;
}

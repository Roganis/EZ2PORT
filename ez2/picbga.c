/* A background made of pictures - see picbga.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "picbga.h"

#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int has_ext(const char *file, const char *const *ext)
{
    const char *dot = file ? strrchr(file, '.') : 0;

    for (; dot && *ext; ext++)
        if (ez2_ci_equal(dot, *ext))
            return 1;
    return 0;
}

int ez2_picbga_is_movie(const char *file)
{
    static const char *const kExt[] = { ".mp4", ".webm", ".mkv", ".avi", ".wmv",
                                        ".mpg", ".mpeg", ".mov", 0 };
    return has_ext(file, kExt);
}

int ez2_picbga_is_picture(const char *file)
{
    static const char *const kExt[] = { ".png", ".jpg", ".jpeg", ".bmp", 0 };
    return has_ext(file, kExt);
}

/* by time; at one time the file's own order, so the later line wins */
static int by_time(const void *a, const void *b)
{
    const ez2_picbga_event *x = (const ez2_picbga_event *)a, *y = (const ez2_picbga_event *)b;

    if (x->at != y->at)
        return x->at < y->at ? -1 : 1;
    return x->order - y->order;
}

/* room for one more: the arrays double */
static int grow(void **p, int n, size_t each)
{
    void *q;

    if (n && (n & (n - 1)))
        return 1;
    q = realloc(*p, (size_t)(n ? n * 2 : 1) * each);
    if (!q)
        return 0;
    *p = q;
    return 1;
}

int ez2_picbga_parse(const char *text, size_t n, ez2_picbga *out)
{
    static const char *const kTrack[EZ2_PICBGA_TRACKS] = { "base", "layer", "miss" };
    const char *p = text, *end;
    int t, i, k, shown = 0;

    if (!out)
        return 0;
    memset(out, 0, sizeof *out);
    if (!text)
        return 0;
    for (end = text + n; p < end; ) {
        const char *nl = (const char *)memchr(p, '\n', (size_t)(end - p));
        size_t len = (size_t)((nl ? nl : end) - p);
        char line[512], word[16];
        int at = 0, id = 0;
        double ms = 0;

        if (len >= sizeof line)
            len = sizeof line - 1;
        memcpy(line, p, len);
        line[len] = 0;
        p = nl ? nl + 1 : end;
        if (sscanf(line, " %15s", word) != 1 || word[0] == '#')
            continue;
        if (strcmp(word, "picture") == 0) {
            if (sscanf(line, " %*s %d %n", &id, &at) < 1 || at == 0 || id == 0 || !line[at])
                continue;
            if (!grow((void **)&out->pic, out->npic, sizeof *out->pic))
                break;
            out->pic[out->npic].id = id;
            snprintf(out->pic[out->npic].file, sizeof out->pic[0].file, "%s", ez2_trim(line + at));
            out->npic++;
            continue;
        }
        for (t = 0; t < EZ2_PICBGA_TRACKS && strcmp(word, kTrack[t]) != 0; t++)
            ;
        if (t == EZ2_PICBGA_TRACKS || sscanf(line, " %*s %lf %d", &ms, &id) != 2)
            continue;
        if (!grow((void **)&out->ev[t], out->nev[t], sizeof *out->ev[t]))
            break;
        out->ev[t][out->nev[t]].at = ms / 1000.0;
        out->ev[t][out->nev[t]].pic = id;               /* the number, until the end */
        out->ev[t][out->nev[t]].order = out->nev[t];
        out->nev[t]++;
    }
    for (t = 0; t < EZ2_PICBGA_TRACKS; t++) {
        for (i = 0; i < out->nev[t]; i++) {
            for (k = out->npic - 1; k >= 0 && out->pic[k].id != out->ev[t][i].pic; k--)
                ;
            out->ev[t][i].pic = k;
            shown += k >= 0;
        }
        if (out->nev[t])
            qsort(out->ev[t], (size_t)out->nev[t], sizeof *out->ev[t], by_time);
    }
    if (!shown)
        ez2_picbga_free(out);
    return shown > 0;
}

void ez2_picbga_free(ez2_picbga *p)
{
    int t;

    if (!p)
        return;
    free(p->pic);
    for (t = 0; t < EZ2_PICBGA_TRACKS; t++)
        free(p->ev[t]);
    memset(p, 0, sizeof *p);
}

int ez2_picbga_at(const ez2_picbga *p, int track, double seconds)
{
    int lo = 0, hi;

    if (!p || track < 0 || track >= EZ2_PICBGA_TRACKS)
        return -1;
    for (hi = p->nev[track]; lo < hi; ) {
        int mid = (lo + hi) / 2;

        if (p->ev[track][mid].at <= seconds)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo - 1;
}

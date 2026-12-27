/* Note placement. See scroll.h - every line here is a transcription.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "scroll.h"
#include "util.h"

#include <stdlib.h>
#include <string.h>

void ez2_scroll_init(ez2_scroll *s, float measure_scale, int beat,
                     float target)
{
    if (s == 0)
        return;
    s->base = measure_scale != 0.0f ? measure_scale : EZ2_SCROLL_MEASURE_SCALE;
    s->beat = beat > 0 ? beat : EZ2_SCROLL_BEAT;
    s->rate = target;
}

float ez2_scroll_target(int percent, float chart_multiplier)
{
    /* Panel::update2 @0x429dd0: `(g_speedPercent * 0.01f) * g_1b2e708`. The
     * multiply order is the original's - the percent is scaled first. */
    return ((float)percent * 0.01f) * chart_multiplier;
}

void ez2_scroll_tick(ez2_scroll *s, float target)
{
    /* chaseKeysScrollRate (../../src/gamepanels.cpp:6125): a tenth of the
     * remaining gap per tick, and NO snap - the original writes
     * `f3290 = d * 0.1f + f3290` and passes that straight to setScrollRate,
     * with only the `d != 0` guard in front of it. */
    float d;

    if (s == 0)
        return;
    d = target - s->rate;
    if (d != 0.0f)
        s->rate = d * EZ2_SCROLL_CHASE + s->rate;
}

float ez2_scroll_offset(const ez2_scroll *s, double note_tick, double now_tick,
                        float note_rate, float lane_rate)
{
    /* `48.0f / (float)(int)beat * (float)(start - now) * rate * fe8`, and
     * fe8 is `f3248[lane] * s->rate` = base * lane_rate * rate. */
    double k;

    if (s == 0)
        return 0.0f;
    k = 48.0 / (double)(s->beat > 0 ? s->beat : EZ2_SCROLL_BEAT);
    return (float)(k * (note_tick - now_tick) * (double)note_rate *
                   ((double)s->base * (double)lane_rate * (double)s->rate));
}

float ez2_scroll_y(const ez2_scroll *s, float judge_y,
                   double note_tick, double now_tick,
                   float note_rate, float lane_rate)
{
    /* `y = t - <offset> + e->f08` with t zero: the judgement line minus the
     * distance, so a note still to come sits ABOVE it. */
    return judge_y - ez2_scroll_offset(s, note_tick, now_tick,
                                       note_rate, lane_rate);
}

static int cmp_stop(const void *a, const void *b)
{
    unsigned int x = ((const ez2_stop *)a)->tick, y = ((const ez2_stop *)b)->tick;

    return x < y ? -1 : (x > y);
}

int ez2_stops_parse(const char *text, size_t n, ez2_stops *out)
{
    size_t pos = 0;
    int in = 0, cap = 0, i, k = 0;
    unsigned int end = 0;
    double before = 0.0;

    memset(out, 0, sizeof *out);
    while (text && pos < n) {
        char line[128], *p, *q;
        size_t len = 0;
        unsigned long tick, length;

        for (; pos < n && text[pos] != '\n'; pos++)
            if (len + 1 < sizeof line)
                line[len++] = text[pos];
        pos++;
        line[len] = 0;
        ez2_trim(line);
        if (line[0] == '[') {
            in = (p = strchr(line, ']')) != 0;
            if (in) {
                *p = 0;
                in = ez2_ci_equal(line + 1, "Stops");
            }
            continue;
        }
        if (!in || line[0] < '0' || line[0] > '9')
            continue;
        tick = strtoul(line, &p, 10);
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p++ != '=')
            continue;
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p < '0' || *p > '9')
            continue;
        length = strtoul(p, &q, 10);
        if (length == 0 || tick > 0x7ffffffful || length > 0x7ffffffful)
            continue;
        if (out->count == cap) {
            int more = cap ? cap * 2 : 32;
            ez2_stop *big = (ez2_stop *)realloc(out->at, (size_t)more * sizeof *big);

            if (!big) {
                ez2_stops_free(out);
                return -1;
            }
            out->at = big;
            cap = more;
        }
        out->at[out->count].tick = (unsigned int)tick;
        out->at[out->count++].length = (unsigned int)length;
    }
    if (out->count > 1)
        qsort(out->at, (size_t)out->count, sizeof *out->at, cmp_stop);
    /* one that starts inside another only adds what it lasts beyond it */
    for (i = 0; i < out->count; i++) {
        ez2_stop s = out->at[i];
        unsigned int e = s.tick + s.length;

        if (e <= end)
            continue;
        if (s.tick < end)
            s.tick = end;
        s.length = e - s.tick;
        s.before = before;
        before += (double)s.length;
        end = e;
        out->at[k++] = s;
    }
    out->count = k;
    return k;
}

void ez2_stops_free(ez2_stops *s)
{
    free(s->at);
    memset(s, 0, sizeof *s);
}

double ez2_stops_view(const ez2_stops *s, double tick)
{
    int lo = 0, hi = s->count;         /* how many begin before `tick` */
    double in;

    while (lo < hi) {
        int mid = (lo + hi) / 2;

        if ((double)s->at[mid].tick < tick)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo == 0)
        return tick;
    in = tick - (double)s->at[lo - 1].tick;
    if (in > (double)s->at[lo - 1].length)
        in = (double)s->at[lo - 1].length;
    return tick - s->at[lo - 1].before - in;
}

double ez2_stops_tick(const ez2_stops *s, double view)
{
    int lo = 0, hi = s->count;

    while (lo < hi) {
        int mid = (lo + hi) / 2;

        if ((double)s->at[mid].tick - s->at[mid].before < view)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo ? view + s->at[lo - 1].before + (double)s->at[lo - 1].length : view;
}

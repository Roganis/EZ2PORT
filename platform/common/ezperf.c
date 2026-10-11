/* THE PERFORMANCE OVERLAY (BENCHMARK-ROADMAP.md step 4) - frame rate and
 * pacing in a corner of every screen, real play included.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * `PerfOverlay = off | fps | full` in settings.ini (the DISPLAY page). The
 * test tools measure the machine on their own pages; this is the same
 * figures while a real song plays, which is where the cabinet's "sometimes
 * it is not smooth" happens. Off by default, never in faithful mode (the
 * caller decides) and never in the oracle's recordings.
 *
 *   fps    the last second: frames, the worst frame, hitches (a frame over
 *          one and a half of the median)
 *   full   and the swap against the time before it, the play clock's
 *          spread while a song feeds it, the audio path's late mix calls
 *
 * The figures are worked out four times a second from the platform's
 * histories through ez2/framestats.h; each line is drawn as ONE texture
 * (ezTextTexture) rebuilt only when its words change - the per-pixel text
 * would cost the cabinet milliseconds a frame. It draws last, after the
 * screen and before the inspector, and puts back the blend and text scale
 * it changed.
 */
#include "../platform.h"
#include "../../ez2/framestats.h"
#include "ezoracle.h"

#include <stdio.h>
#include <string.h>

#define LINES 4

static int    g_level;
static double g_at = -1e9;
static unsigned long long g_clock_seen;
static struct {
    char       s[128];
    EzTexture *t;
    int        w, h;
} g_line[LINES];

void ezPerfOverlay(int level)
{
    g_level = level < 0 ? 0 : level > 2 ? 2 : level;
}

static void set_line(int i, const char *s)
{
    if (strcmp(g_line[i].s, s) == 0 && (g_line[i].t || !s[0]))
        return;
    if (g_line[i].t)
        ezTextureFree(g_line[i].t);
    g_line[i].t = 0;
    g_line[i].w = g_line[i].h = 0;
    snprintf(g_line[i].s, sizeof g_line[i].s, "%s", s);
    if (s[0])
        g_line[i].t = ezTextTexture(s, &g_line[i].w, &g_line[i].h);
}

/* The last second of presents, out of the history. */
static void figures(void)
{
    static double iv[EZ_FRAME_HISTORY], sw[EZ_FRAME_HISTORY], wk[EZ_FRAME_HISTORY];
    ez2_frame_summary s;
    char line[128];
    int n = ezFrameHistory(iv, sw, wk, EZ_FRAME_HISTORY), from = n;
    double sum = 0.0;

    while (from > 0 && sum < 1000.0)
        sum += iv[--from];
    ez2_frame_summarize(iv + from, sw + from, wk + from, n - from, 0.0, &s);
    snprintf(line, sizeof line, "%.0f fps  worst %.1f ms  %d hitch%s", s.fps,
             s.worst_ms, s.late, s.late == 1 ? "" : "es");
    set_line(0, line);
    if (g_level < 2) {
        set_line(1, "");
        set_line(2, "");
        set_line(3, "");
        return;
    }
    snprintf(line, sizeof line, "swap %.1f ms, before it %.1f ms", s.swap_ms,
             s.work_ms);
    set_line(1, line);
    {
        /* the play clock, only while something feeds it */
        static double st[EZ_FRAME_HISTORY];
        unsigned long long seq = ezClockHistorySeq();
        ez2_frame_summary c;
        int m;

        if (seq != g_clock_seen) {
            m = ezClockHistory(st, 120);
            ez2_frame_summarize(st, 0, 0, m, 0.0, &c);
            snprintf(line, sizeof line, "play clock spread %.2f ms", c.spread_ms);
            set_line(2, line);
        } else {
            set_line(2, "");
        }
        g_clock_seen = seq;
    }
    {
        EzAudioStats a;

        ezAudioStats(&a);
        snprintf(line, sizeof line, "audio %.1f ms period, %d late", a.period_ms,
                 a.late_calls);
        set_line(3, line);
    }
}

void ezPerfDraw(void)
{
    int i, y = 4, wmax = 0, rows = 0, src, dst, scale;

    if (!g_level || ez2_oracle_on())
        return;
    if (ezTimeMsF() - g_at >= 250.0) {
        scale = ezGetTextScale();
        ezSetTextScale(1);
        figures();
        ezSetTextScale(scale);
        g_at = ezTimeMsF();
    }
    for (i = 0; i < LINES; i++)
        if (g_line[i].t) {
            rows++;
            if (g_line[i].w > wmax)
                wmax = g_line[i].w;
        }
    if (!rows)
        return;
    ezGetBlend(&src, &dst);
    ezPushAnchor(EZ_ANCHOR_CANVAS);
    ezFillRect(2, 2, wmax + 8, rows * 12 + 4, 0xff000000);
    ezSetCombiner(0);
    ezSetBlend(5, 6);
    for (i = 0; i < LINES; i++) {
        if (!g_line[i].t)
            continue;
        ezBindTexture(0, g_line[i].t);
        ezDrawTex(g_line[i].t, 6.0f, (float)y, (float)g_line[i].w,
                  (float)g_line[i].h, i == 0 ? 0xffffff80 : 0xffc0c0c0);
        y += 12;
    }
    ezBindTexture(0, 0);
    ezPopAnchor();
    ezSetBlend(src, dst);
}

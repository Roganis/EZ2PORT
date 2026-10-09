/* A copy of everything the port says, on disk.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * WHY. On a cabinet nobody is watching a terminal. The port says useful things
 * at startup - which folder it decided it was in, which executable the key
 * tables came out of, whether the exclusive audio open succeeded and if not
 * why, how many lamps a board offered - and every one of those is exactly what
 * you need when it does not work, and every one of them scrolls past into a
 * console window that is gone by the time anybody asks.
 *
 * So the same lines go to a file as well. Not INSTEAD of the console: someone
 * running it from a terminal to debug something should still see it, which
 * rules out the obvious `freopen` and makes this a tee.
 *
 * TWO SOURCES, ONE FILE. The platform layer says things through SDL_Log and
 * the tools say things through printf, so both have to be caught:
 *
 *   - SDL_Log is hooked, and the hook FORWARDS to whatever function was
 *     installed before it, so SDL's own stderr output is unchanged;
 *   - ezLogf is printf that also writes to the file, for the tools' own lines.
 *
 * BOUNDED, and appended rather than truncated. A crash you restart from is
 * exactly the case where the previous run's log is the thing you want, so a
 * run does not wipe the one before it - but a cabinet left running for a month
 * must not fill its disk either, so the file is truncated when it passes a
 * megabyte. Flushed line by line, because the run that needs reading is the
 * one that did not exit cleanly.
 */
#include "../platform.h"

#include <SDL3/SDL.h>

#include <stdarg.h>
#include <stdio.h>
#include <time.h>

#define EZ_LOG_MAX_BYTES  (1024 * 1024)

static FILE                 *g_log;
static char                  g_log_path[1024];
static SDL_LogOutputFunction g_prev;
static void                 *g_prev_data;

/* AND WHILE IT RUNS (PERF-REVIEW.md, footprint): the size was checked only
 * when the file opened, so a cabinet left on for weeks grew it without end.
 * Past twice the cap it starts again. */
static void log_written(void)
{
    if (!g_log)
        return;
    fflush(g_log);
    if (ftell(g_log) > 2L * EZ_LOG_MAX_BYTES) {
        FILE *f = freopen(g_log_path, "wb", g_log);

        g_log = f;
        if (g_log) {
            fprintf(g_log, "---- the log passed %d MB and started again ----\n",
                    2 * EZ_LOG_MAX_BYTES / (1024 * 1024));
            fflush(g_log);
        }
    }
}

static void SDLCALL log_hook(void *userdata, int category,
                             SDL_LogPriority priority, const char *message)
{
    if (g_log) {
        fprintf(g_log, "%s\n", message);
        log_written();
    }
    if (g_prev)
        g_prev(userdata, category, priority, message);
}

int ezLogOpen(const char *path)
{
    long size = 0;
    time_t now;
    struct tm *tmv;
    char stamp[64];

    if (g_log || !path || !path[0])
        return g_log != 0;

    {
        FILE *probe = fopen(path, "rb");

        if (probe) {
            if (fseek(probe, 0, SEEK_END) == 0)
                size = ftell(probe);
            fclose(probe);
        }
    }

    snprintf(g_log_path, sizeof g_log_path, "%s", path);
    g_log = fopen(path, size > EZ_LOG_MAX_BYTES ? "wb" : "ab");
    if (!g_log) {
        /* The one failure that cannot report itself into the log. Worth a
         * line: on a cabinet the usual cause is a data folder on read-only
         * media, and that is about to stop settings saving too. */
        fprintf(stderr, "ez2: cannot write %s - continuing without a log\n",
                path);
        return 0;
    }

    now = time(0);
    tmv = localtime(&now);
    if (tmv && strftime(stamp, sizeof stamp, "%Y-%m-%d %H:%M:%S", tmv))
        fprintf(g_log, "\n---- %s ----------------------------------------\n",
                stamp);
    fflush(g_log);

    SDL_GetLogOutputFunction(&g_prev, &g_prev_data);
    SDL_SetLogOutputFunction(log_hook, g_prev_data);
    return 1;
}

const char *ezLogPath(void)
{
    return g_log ? g_log_path : "";
}

void ezLogf(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    fflush(stdout);

    if (g_log) {
        va_start(ap, fmt);
        vfprintf(g_log, fmt, ap);
        va_end(ap);
        log_written();
    }
}

/* The same tee for the stderr side. Separate rather than a flag, because the
 * call sites read better and because stdout and stderr must stay on their own
 * streams - a cabinet's launcher may well be redirecting one and not the
 * other. */
void ezLogErrf(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fflush(stderr);

    if (g_log) {
        va_start(ap, fmt);
        vfprintf(g_log, fmt, ap);
        va_end(ap);
        log_written();
    }
}

void ezLogClose(void)
{
    if (!g_log)
        return;
    if (g_prev)
        SDL_SetLogOutputFunction(g_prev, g_prev_data);
    fclose(g_log);
    g_log = 0;
    g_prev = 0;
}

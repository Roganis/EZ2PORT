/* Running a plugin, which is a separate program at the end of a pipe.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * The protocol - newline-delimited JSON, one way - and why it is shaped that
 * way are in ../../ez2/pluginmsg.h. This is only the plumbing: spawn the
 * child, write lines to its stdin, and get out of the way when it dies.
 *
 * PORTABLE WITH NO #ifdef, because SDL3 has a process API (SDL_CreateProcess,
 * SDL_GetProcessInput). Doing it by hand would have been fork/exec/pipe on one
 * side and CreateProcess/CreatePipe on the other - two implementations of the
 * fiddliest kind of code, for a feature whose entire point is that it is
 * small.
 *
 * ---- the rules this follows, and they are not negotiable -----------------
 *
 * 1. THE GAME NEVER DIES BECAUSE A PLUGIN DID. A child that exits, crashes, or
 *    closes its input is noticed on the next write, logged once, and never
 *    written to again. The game does not care.
 * 2. THE GAME NEVER BLOCKS ON A PLUGIN. That is a real hazard here: a pipe
 *    has a finite buffer, and a plugin that stops reading will eventually
 *    make a write block forever, which on a cabinet is a freeze mid-song.
 *    v1 avoids it by ARITHMETIC rather than by machinery - see below.
 * 3. A PLUGIN IS NEVER REQUIRED. Nothing about the game changes when there
 *    is none, and `--plugin` naming a program that does not exist is a
 *    logged line, not a failure to start.
 *
 * ---- why there is no thread, and where that stops being enough -----------
 *
 * Writes happen at STAGE BOUNDARIES - a handful of lines per session, each a
 * few hundred bytes, into a pipe buffer that is 64 KB on Linux and 4 KB at
 * worst on Windows. A session cannot fill it, so a write cannot block, so the
 * queue and the writer thread that would be needed to guarantee that in
 * general are not needed yet.
 *
 * THAT ARGUMENT DIES THE MOMENT ANYTHING PER-FRAME IS SENT. At 60 Hz a
 * plugin that pauses for a second is 60 unread messages, and the buffer is
 * gone in seconds. If per-note or per-frame events are ever added, this file
 * needs a ring buffer and a thread that drops on overflow - and the drop is
 * the point, not the thread. Adding those events without adding that is how
 * the cabinet freezes.
 */
#include "../platform.h"

#include <SDL3/SDL.h>

#include <string.h>

static SDL_Process   *g_proc;
static SDL_IOStream  *g_in;
static int            g_broken;      /* said so once already */

int ezPluginStart(const char *command)
{
    /* SDL wants an argv, and a plugin is configured as one string - so it is
     * split on spaces here. Deliberately NOT a shell: handing the string to
     * `sh -c` would mean a settings file could run anything, and settings
     * files get copied between cabinets. A path with a space in it needs the
     * argv form, which is what --plugin-arg is for if it is ever wanted. */
    const char *argv[32];
    static char buf[1024];
    int argc = 0;
    char *p;

    if (g_proc || !command || !command[0])
        return g_proc != 0;

    SDL_strlcpy(buf, command, sizeof buf);
    p = buf;
    while (*p && argc < 31) {
        while (*p == ' ')
            *p++ = 0;
        if (!*p)
            break;
        argv[argc++] = p;
        while (*p && *p != ' ')
            p++;
    }
    argv[argc] = 0;
    if (argc == 0)
        return 0;

    {
        SDL_PropertiesID props = SDL_CreateProperties();

        if (!props)
            return 0;
        SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER,
                               (void *)argv);
        /* Its stdin is ours to write. Its stdout and stderr are INHERITED on
         * purpose: a plugin's own output belongs in the same place everything
         * else the port says goes, so `ez2play ... > log` catches both and a
         * plugin author can debug with a print statement. */
        SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER,
                              SDL_PROCESS_STDIO_APP);
        g_proc = SDL_CreateProcessWithProperties(props);
        SDL_DestroyProperties(props);
    }

    if (!g_proc) {
        SDL_Log("plugin: cannot run \"%s\" (%s) - continuing without it",
                command, SDL_GetError());
        return 0;
    }
    g_in = SDL_GetProcessInput(g_proc);
    if (!g_in) {
        SDL_Log("plugin: \"%s\" started but its input could not be opened",
                command);
        SDL_KillProcess(g_proc, true);
        SDL_DestroyProcess(g_proc);
        g_proc = 0;
        return 0;
    }
    g_broken = 0;
    SDL_Log("plugin: %s", command);
    return 1;
}

void ezPluginSend(const char *line)
{
    size_t n;

    if (!g_in || g_broken || !line)
        return;
    n = SDL_strlen(line);
    if (n == 0)
        return;

    if (SDL_WriteIO(g_in, line, n) != n) {
        /* Said ONCE: a plugin that died in stage one must not print this at
         * every stage after. */
        SDL_Log("plugin: stopped listening (%s) - nothing more will be sent",
                SDL_GetError());
        g_broken = 1;
        return;
    }
    SDL_FlushIO(g_in);

    /* AND THEN ASK WHETHER IT IS STILL ALIVE, because the write above does not
     * tell us. A plugin that exited leaves a pipe nobody is reading, and small
     * writes keep succeeding into the kernel's buffer until it fills - which,
     * at a few hundred bytes per stage against a 64 KB pipe, is never. So a
     * dead plugin would look healthy for the rest of the session and the line
     * above would never print.
     *
     * Non-blocking, and once per stage, so it costs nothing. Checked AFTER the
     * write rather than before: a plugin that read everything and then exited
     * did its job, and this reports it as done rather than as a lost message
     * we cannot prove was lost. */
    {
        int exitcode = 0;

        if (SDL_WaitProcess(g_proc, false, &exitcode)) {
            SDL_Log("plugin: exited (code %d) - nothing more will be sent",
                    exitcode);
            g_broken = 1;
        }
    }
}

int ezPluginRunning(void)
{
    return g_proc != 0 && !g_broken;
}

void ezPluginStop(void)
{
    if (!g_proc)
        return;

    /* CLOSING THE INPUT IS THE GOODBYE. A plugin reading its stdin to EOF -
     * which is what `for line in sys.stdin` does - gets a clean end and a
     * chance to write its file out. Killing it first would take that away
     * from every plugin that does the obvious thing. */
    if (g_in) {
        SDL_CloseIO(g_in);
        g_in = 0;
    }
    {
        int exitcode = 0;

        /* Briefly. A plugin that will not finish is not allowed to hold the
         * game's shutdown - somebody is waiting to put a coin in. */
        if (!SDL_WaitProcess(g_proc, false, &exitcode)) {
            SDL_Delay(200);
            if (!SDL_WaitProcess(g_proc, false, &exitcode)) {
                SDL_Log("plugin: still running at shutdown - stopping it");
                SDL_KillProcess(g_proc, false);
                SDL_WaitProcess(g_proc, true, &exitcode);
            }
        }
        if (exitcode != 0)
            SDL_Log("plugin: exited with code %d", exitcode);
    }
    SDL_DestroyProcess(g_proc);
    g_proc = 0;
    g_broken = 0;
}

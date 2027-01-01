/* Running a plugin, which is a separate program at the end of a pipe.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * The protocol - newline-delimited JSON - and why it is shaped that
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
 *    So the game only puts a line in a queue; see below.
 * 3. A PLUGIN IS NEVER REQUIRED. Nothing about the game changes when there
 *    is none, and `--plugin` naming a program that does not exist is a
 *    logged line, not a failure to start.
 *
 * ---- the writer ----------------------------------------------------------
 *
 * Each program has a thread that writes its lines. There was none while lines
 * went out at stage boundaries only, a few hundred bytes a pipe always holds;
 * then the card reader was told of every speed change, in the middle of a song.
 * The buffer was not what gave way: SDL_FlushIO is FlushFileBuffers on Windows,
 * which on a pipe waits until the other end has READ it, and the reader's
 * program is often busy with its serial line. Every change of P1's speed froze
 * the song, and P2's, with no reader to tell, did not (the owner's cabinet,
 * 2026-12-26). There is no flush now: a pipe's line is there once written.
 *
 * A program that stops reading fills the queue, and what comes then is dropped:
 * the drop is the point, not the thread.
 */
#include "../platform.h"

#include <SDL3/SDL.h>

#include <stdio.h>
#include <string.h>

/* THE WAY BACK (ezPluginRead) keeps the three rules: a read never waits, what
 * has no line's end yet stays here, and what a line may do is its caller's to
 * decide - the only one is tools/ez2play/cards.c, a player's card.
 *
 * Four may run: the operator's `--plugin`, the card readers' program twice
 * (CardReader in settings.ini) and the phones' (Phones). Each may answer. */
#define PROGRAMS EZ_PLUGINS
#define LINES 64                     /* more than a card and a song's speeds are */
typedef struct Program {
    SDL_Process  *proc;
    SDL_IOStream *in, *out;
    int           broken;            /* said so once already: the game's own */
    SDL_Thread   *writer;            /* what follows is its, under `lock` */
    SDL_Mutex    *lock;
    SDL_Condition *more;
    char         *line[LINES];       /* to be written, from `first` on */
    int           first, lines;
    int           ending;            /* no more will come: write these and end */
    int           failed;            /* the write did: the pipe is closed */
    char          buf[4096];         /* what it printed, up to a line's end */
    size_t        n;
    int           skip;              /* in the rest of a line too long to keep */
} Program;
static Program g_prog[PROGRAMS];

/* All of it, however slowly the program reads; 0 when it no longer does. */
static int write_line(Program *p, const char *s)
{
    size_t n = SDL_strlen(s), put;

    while (n) {
        put = SDL_WriteIO(p->in, s, n);
        s += put;
        n -= put;
        if (n && !put) {
            if (SDL_GetIOStatus(p->in) != SDL_IO_STATUS_NOT_READY)
                return 0;
            SDL_LockMutex(p->lock);     /* full: again shortly, unless told to go */
            if (p->ending > 1) {
                SDL_UnlockMutex(p->lock);
                return 0;
            }
            SDL_UnlockMutex(p->lock);
            SDL_Delay(5);
        }
    }
    return 1;
}

static int SDLCALL write_lines(void *arg)
{
    Program *p = (Program *)arg;

    SDL_LockMutex(p->lock);
    for (;;) {
        char *s;
        int ok;

        while (!p->lines && !p->ending)
            SDL_WaitCondition(p->more, p->lock);
        if (!p->lines || p->ending > 1)
            break;
        s = p->line[p->first];
        p->first = (p->first + 1) % LINES;
        p->lines--;
        SDL_UnlockMutex(p->lock);
        ok = write_line(p, s);
        SDL_free(s);
        SDL_LockMutex(p->lock);
        if (!ok) {
            p->failed = 1;
            break;
        }
    }
    SDL_UnlockMutex(p->lock);
    /* CLOSING THE INPUT IS THE GOODBYE, and it comes after the last line. A
     * plugin reading its stdin to EOF - which is what `for line in sys.stdin`
     * does - gets a clean end and a chance to write its file out. */
    SDL_CloseIO(p->in);
    return 0;
}

int ezPluginStartArgs(const char *const *argv)
{
    Program *p = g_prog;
    SDL_PropertiesID props;

    while (p < g_prog + PROGRAMS && p->proc)
        p++;
    if (p == g_prog + PROGRAMS || !argv || !argv[0])
        return 0;
    props = SDL_CreateProperties();
    if (!props)
        return 0;
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)argv);
    /* Its stdin is ours to write and its stdout ours to read, a line at a time
     * and never waited for (ezPluginRead); what is not a message goes on to our
     * own log, so a plugin author can still debug with a print statement. ITS
     * STDERR GOES THE SAME WAY and is not inherited: with no console there is
     * nothing to inherit, and "card reader on COM3" was in no log. */
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
    memset(p, 0, sizeof *p);
    p->proc = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    if (!p->proc) {
        SDL_Log("plugin: cannot run \"%s\" (%s) - continuing without it",
                argv[0], SDL_GetError());
        return 0;
    }
    p->in = SDL_GetProcessInput(p->proc);
    p->out = SDL_GetProcessOutput(p->proc);
    p->lock = SDL_CreateMutex();
    p->more = SDL_CreateCondition();
    if (p->in && p->lock && p->more)
        p->writer = SDL_CreateThread(write_lines, "ez2plugin", p);
    if (!p->writer) {
        SDL_Log("plugin: \"%s\" started but its input could not be opened", argv[0]);
        SDL_KillProcess(p->proc, true);
        SDL_DestroyProcess(p->proc);
        SDL_DestroyCondition(p->more);
        SDL_DestroyMutex(p->lock);
        memset(p, 0, sizeof *p);
        return 0;
    }
    return (int)(p - g_prog) + 1;
}

int ezPluginStart(const char *command)
{
    /* SDL wants an argv, and a plugin is configured as one string - so it is
     * split on spaces here. Deliberately NOT a shell: handing the string to
     * `sh -c` would mean a settings file could run anything, and settings
     * files get copied between cabinets. A path with a space in it needs the
     * argv form, ezPluginStartArgs. */
    const char *argv[32];
    char buf[1024];
    int argc = 0;
    char *p;

    if (!command || !command[0])
        return 0;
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
    if (argc == 0 || !ezPluginStartArgs(argv))
        return 0;
    SDL_Log("plugin: %s", command);
    return 1;
}

static void send_to(Program *p, const char *line, size_t n)
{
    int exitcode = 0, failed;
    char *s;

    if (!p->writer || p->broken || !(s = (char *)SDL_malloc(n + 1)))
        return;
    memcpy(s, line, n);
    s[n] = 0;
    SDL_LockMutex(p->lock);
    failed = p->failed;
    if (!failed && p->lines < LINES) {
        p->line[(p->first + p->lines++) % LINES] = s;
        s = 0;
        SDL_SignalCondition(p->more);
    }
    SDL_UnlockMutex(p->lock);
    SDL_free(s);                        /* no room, or nobody: dropped */
    if (failed) {
        /* Said ONCE: a plugin that died in stage one must not print this at
         * every stage after. */
        SDL_Log("plugin: stopped listening - nothing more will be sent");
        p->broken = 1;
        return;
    }

    /* AND THEN ASK WHETHER IT IS STILL ALIVE, because the write above does not
     * tell us. A plugin that exited leaves a pipe nobody is reading, and small
     * writes keep succeeding into the kernel's buffer until it fills - which,
     * at a few hundred bytes per stage against a 64 KB pipe, is never. So a
     * dead plugin would look healthy for the rest of the session and the line
     * above would never print.
     *
     * Non-blocking, and once per line, so it costs nothing. Checked AFTER the
     * write rather than before: a plugin that read everything and then exited
     * did its job, and this reports it as done rather than as a lost message
     * we cannot prove was lost. */
    if (SDL_WaitProcess(p->proc, false, &exitcode)) {
        SDL_Log("plugin: exited (code %d) - nothing more will be sent", exitcode);
        p->broken = 1;
    }
}

void ezPluginSend(const char *line)
{
    size_t n = line ? SDL_strlen(line) : 0;
    int i;

    for (i = 0; n && i < PROGRAMS; i++)
        send_to(&g_prog[i], line, n);
}

/* A line of `p`'s that is a message, else 0; the others are printed. */
static int read_from(Program *p, char *line, size_t cap)
{
    while (p->out) {
        char *nl = p->n ? (char *)memchr(p->buf, '\n', p->n) : 0;
        size_t got;

        if (nl) {
            size_t len = (size_t)(nl - p->buf), keep = len;
            int is = !p->skip && p->buf[0] == '{' && len < cap;

            while (keep && p->buf[keep - 1] == '\r')
                keep--;
            if (is) {
                memcpy(line, p->buf, keep);
                line[keep] = 0;
            } else if (!p->skip) {
                SDL_Log("%.*s", (int)keep, p->buf);
            }
            p->skip = 0;
            p->n -= len + 1;
            memmove(p->buf, nl + 1, p->n);
            if (is)
                return 1;
            continue;
        }
        if (p->n == sizeof p->buf) {    /* no line of ours is this long */
            p->n = 0;
            p->skip = 1;
        }
        got = SDL_ReadIO(p->out, p->buf + p->n, sizeof p->buf - p->n);
        if (!got) {
            if (SDL_GetIOStatus(p->out) != SDL_IO_STATUS_NOT_READY)
                p->out = 0;             /* it ended; the process owns the stream */
            return 0;
        }
        p->n += got;
    }
    return 0;
}

void ezPluginSendTo(int which, const char *line)
{
    size_t n = line ? SDL_strlen(line) : 0;

    if (n && which >= 0 && which < PROGRAMS)
        send_to(&g_prog[which], line, n);
}

int ezPluginReadFrom(int *which, char *line, int cap)
{
    int i;

    for (i = 0; i < PROGRAMS; i++)
        if (cap > 0 && read_from(&g_prog[i], line, (size_t)cap)) {
            *which = i;
            return 1;
        }
    return 0;
}

int ezPluginRead(char *line, int cap)
{
    int which;

    return ezPluginReadFrom(&which, line, cap);
}

int ezPluginAlive(int which)
{
    return which >= 0 && which < PROGRAMS && g_prog[which].proc && !SDL_WaitProcess(g_prog[which].proc, false, 0);
}

int ezPluginRunning(void)
{
    int i;

    for (i = 0; i < PROGRAMS; i++)
        if (g_prog[i].proc && !g_prog[i].broken)
            return 1;
    return 0;
}

static void stop_one(Program *p)
{
    char line[256];
    int exitcode = 0, waited;

    if (!p->proc)
        return;

    /* What is still to be said is, then its input is closed (write_lines). */
    SDL_LockMutex(p->lock);
    p->ending = 1;
    SDL_SignalCondition(p->more);
    SDL_UnlockMutex(p->lock);
    /* Briefly. A plugin that will not finish is not allowed to hold the
     * game's shutdown - somebody is waiting to put a coin in. Its last words
     * are read meanwhile, or a full pipe would be what holds it. */
    for (waited = 0; !SDL_WaitProcess(p->proc, false, &exitcode); waited += 10) {
        while (read_from(p, line, sizeof line))
            ;
        if (waited >= 200) {
            SDL_Log("plugin: still running at shutdown - stopping it");
            SDL_KillProcess(p->proc, false);
            SDL_WaitProcess(p->proc, true, &exitcode);
            break;
        }
        SDL_Delay(10);
    }
    while (read_from(p, line, sizeof line))
        ;
    /* it is gone, so nothing holds a write any more */
    SDL_LockMutex(p->lock);
    p->ending = 2;
    SDL_SignalCondition(p->more);
    SDL_UnlockMutex(p->lock);
    SDL_WaitThread(p->writer, 0);
    while (p->lines-- > 0) {
        SDL_free(p->line[p->first]);
        p->first = (p->first + 1) % LINES;
    }
    SDL_DestroyCondition(p->more);
    SDL_DestroyMutex(p->lock);
    if (exitcode != 0)
        SDL_Log("plugin: exited with code %d", exitcode);
    SDL_DestroyProcess(p->proc);
    memset(p, 0, sizeof *p);
}

void ezPluginStop(void)
{
    int i;

    for (i = 0; i < PROGRAMS; i++)
        stop_one(&g_prog[i]);
}

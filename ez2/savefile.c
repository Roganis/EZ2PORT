/* Writing a file the player would miss. See savefile.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#ifndef _WIN32
#define _XOPEN_SOURCE 700               /* realpath, fsync, fchmod */
#endif
#include "savefile.h"

#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

int ez2_savefile_replace(const char *from, const char *to)
{
#ifdef _WIN32
    /* rename() refuses an existing target here, and removing it first is the
     * very gap this file is about. A file somebody has open cannot be
     * replaced: ez2phones reads the cards, and has each for a moment only. */
    int tries;

    for (tries = 0;; tries++) {
        DWORD e;

        if (MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING |
                                  MOVEFILE_WRITE_THROUGH))
            return 1;
        e = GetLastError();
        if (tries == 10 ||
            (e != ERROR_ACCESS_DENIED && e != ERROR_SHARING_VIOLATION))
            return 0;
        Sleep(10);
    }
#else
    char dir[2048];
    char *slash;
    int fd;

    if (rename(from, to) != 0)
        return 0;
    /* the new name itself is on the disk once its folder is */
    if ((size_t)snprintf(dir, sizeof dir, "%s", to) >= sizeof dir)
        return 1;
    slash = strrchr(dir, '/');
    if (slash == dir)
        slash[1] = 0;
    else if (slash)
        *slash = 0;
    else
        snprintf(dir, sizeof dir, ".");
    fd = open(dir, O_RDONLY);
    if (fd >= 0) {
        (void)fsync(fd);
        close(fd);
    }
    return 1;
#endif
}

FILE *ez2_savefile_open(ez2_savefile *s, const char *path)
{
    if (!s)
        return 0;
    memset(s, 0, sizeof *s);
    if (!path || !path[0])
        return 0;
#ifndef _WIN32
    /* A settings file that is a link into someone's dotfiles stays one: the
     * file it points at is what gets replaced. */
    {
        char *real = realpath(path, 0);

        if (real) {
            int fits = strlen(real) < sizeof s->path;

            if (fits)
                snprintf(s->path, sizeof s->path, "%s", real);
            free(real);
            if (!fits)
                return 0;
        }
    }
#endif
    if (!s->path[0] &&
        (size_t)snprintf(s->path, sizeof s->path, "%s", path) >= sizeof s->path) {
        s->path[0] = 0;
        return 0;
    }
    snprintf(s->tmp, sizeof s->tmp, "%s.tmp", s->path);
    s->f = fopen(s->tmp, "wb");
    return s->f;
}

int ez2_savefile_commit(ez2_savefile *s)
{
    int ok;

    if (!s || !s->f)
        return 0;
    ok = !ferror(s->f) && fflush(s->f) == 0;
#ifdef _WIN32
    ok = ok && _commit(_fileno(s->f)) == 0;
#else
    {
        struct stat st;

        if (stat(s->path, &st) == 0)
            (void)fchmod(fileno(s->f), st.st_mode & 07777);
    }
    ok = ok && fsync(fileno(s->f)) == 0;
#endif
    if (fclose(s->f) != 0)
        ok = 0;
    s->f = 0;
    if (ok)
        ok = ez2_savefile_replace(s->tmp, s->path);
    if (!ok)
        remove(s->tmp);
    return ok;
}

void ez2_savefile_abandon(ez2_savefile *s)
{
    if (!s || !s->f)
        return;
    fclose(s->f);
    s->f = 0;
    remove(s->tmp);
}

int ez2_savefile_write(const char *path, const void *data, size_t n)
{
    ez2_savefile s;
    FILE *f = ez2_savefile_open(&s, path);

    if (!f)
        return 0;
    (void)fwrite(data, 1, n, f);        /* a short write is ferror's to report */
    return ez2_savefile_commit(&s);
}

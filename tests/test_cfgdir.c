/* Where the port's own settings live - the resolver in ez2/cfgdir.c.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Text and environment only: it touches no disk and needs no game, so it runs
 * on a build box and, more to the point, as a WINDOWS binary - which is the
 * platform the four hand-rolled copies of this logic all failed on. Every
 * order below is exercised by moving the environment out from under it, so
 * the Windows branch is checked on Linux and the Linux branches on Windows.
 */
#include "../ez2/cfgdir.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

/* setenv/unsetenv are POSIX and mingw has neither; _putenv_s is Windows and
 * glibc does not have that. `putenv("NAME=")` sets an EMPTY value on both,
 * which is exactly the case the resolver has to treat as unset - and treating
 * it that way is itself a rule worth pinning, since `XDG_CONFIG_HOME= ez2play`
 * must not resolve to `/ez2port`. */
static void set_env(const char *name, const char *value)
{
    /* putenv does NOT copy - the environment keeps a pointer to this string -
     * so each call needs storage that outlives it. The ring must therefore be
     * bigger than the number of calls below, or wrapping would silently change
     * a variable set earlier to whatever the reused slot now holds. Sixteen
     * against the seven this makes; if you add checks, count them. */
    static char buf[16][512];
    static int  slot;
    char *b = buf[slot++ % 16];

    snprintf(b, 512, "%s=%s", name, value);
    putenv(b);
}

int main(void)
{
    char path[1024];
    const char *dir;

    /* 1. The override wins over everything. */
    set_env("XDG_CONFIG_HOME", "/xdg");
    set_env("HOME", "/home/someone");
    set_env("APPDATA", "C:/Users/someone/AppData/Roaming");
    ez2_cfgdir_set("/drop/in/folder/ez2port");
    dir = ez2_cfgdir();
    check(dir && strcmp(dir, "/drop/in/folder/ez2port") == 0,
          "the override beats XDG_CONFIG_HOME, HOME and APPDATA - which is "
          "what puts a cabinet's settings in the folder you copied");

    check(ez2_cfgfile("keys.ini", path, sizeof path) &&
          strcmp(path, "/drop/in/folder/ez2port/keys.ini") == 0,
          "and a leaf hangs off it");

    /* 2. Dropped, XDG next. */
    ez2_cfgdir_set(0);
    dir = ez2_cfgdir();
    check(dir && strcmp(dir, "/xdg/ez2port") == 0,
          "with no override, $XDG_CONFIG_HOME/ez2port");

    /* 3. No XDG - and SET-BUT-EMPTY IS UNSET, or `XDG_CONFIG_HOME=` would
     *    resolve to `/ez2port` at the root of the filesystem. */
    set_env("XDG_CONFIG_HOME", "");
    ez2_cfgdir_set(0);
    dir = ez2_cfgdir();
    check(dir && strcmp(dir, "/home/someone/.config/ez2port") == 0,
          "an EMPTY XDG_CONFIG_HOME is unset, not a path - it falls through "
          "to ~/.config rather than resolving to /ez2port");

    /* 4. Neither, which is every stock Windows: APPDATA. THIS IS THE ONE THE
     *    four hand-written copies got wrong - they returned 0 here, so
     *    settings.ini, keys.ini and lights.ini never loaded and never saved. */
    set_env("HOME", "");
    ez2_cfgdir_set(0);
    dir = ez2_cfgdir();
    check(dir && strcmp(dir, "C:/Users/someone/AppData/Roaming/ez2port") == 0,
          "no HOME and no XDG - %APPDATA%/ez2port, which is the only one of "
          "the three a stock Windows has");

    /* 5. Nowhere at all is a real answer, not a crash or a bare leaf. */
    set_env("APPDATA", "");
    ez2_cfgdir_set(0);
    check(ez2_cfgdir() == 0, "and with none of the three, there is nowhere");
    path[0] = 'x';
    check(ez2_cfgfile("keys.ini", path, sizeof path) == 0,
          "so ez2_cfgfile fails rather than handing back a relative name that "
          "would write into whatever the working directory happens to be");

    /* 6. The resolution is re-done after a set, not cached from before it. */
    set_env("HOME", "/home/other");
    ez2_cfgdir_set("/tmp/x");
    ez2_cfgdir_set(0);
    dir = ez2_cfgdir();
    check(dir && strcmp(dir, "/home/other/.config/ez2port") == 0,
          "dropping an override re-resolves rather than serving a stale "
          "answer from before it was set");

    /* 7. An override too long to hold is REFUSED, not truncated - lop the
     *    tail off a deep path and you land on a parent, which exists, and
     *    settings quietly start living somewhere else. */
    {
        char huge[2048];

        memset(huge, 'd', sizeof huge - 1);
        huge[0] = '/';
        huge[sizeof huge - 1] = 0;
        set_env("HOME", "/home/someone");
        ez2_cfgdir_set(huge);
        dir = ez2_cfgdir();
        check(dir && strcmp(dir, "/home/someone/.config/ez2port") == 0,
              "an override too long to hold falls back to the per-user "
              "location rather than silently using a truncated path");
        ez2_cfgdir_set(0);
    }

    /* 8. Refusals. */
    check(ez2_cfgfile(0, path, sizeof path) == 0 &&
          ez2_cfgfile("keys.ini", 0, sizeof path) == 0 &&
          ez2_cfgfile("keys.ini", path, 0) == 0,
          "null and zero-length arguments are refused");

    check(ez2_cfgfile("keys.ini", path, 8) == 0 && path[0] == 0,
          "a buffer too small fails and blanks, rather than handing back a "
          "TRUNCATED path - half a directory name is a path to somewhere");

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}

/* Case-insensitive path resolution.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Self-contained: it builds a little tree in a scratch directory, because the
 * whole point is what the filesystem does with spellings.
 */
#include "../ez2/vfs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#define MKDIR(p) _mkdir(p)
#else
#include <sys/stat.h>
#define MKDIR(p) mkdir(p, 0777)
#endif

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

static void touch(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (f)
        fclose(f);
}

int main(void)
{
    char out[1024];
    const char *root = "test_vfs_tmp";

    MKDIR(root);
    MKDIR("test_vfs_tmp/Song");
    MKDIR("test_vfs_tmp/Other");
    touch("test_vfs_tmp/Song/ip_17.ssf");
    touch("test_vfs_tmp/Other/BAR1.abm");

    check(ez2_vfs_child(root, "song", out, sizeof out) &&
          strstr(out, "Song") != 0,
          "a directory resolves against a different case");

    /* THE ONE THAT COST 1,229 SAMPLES IN A 400-CHART SAMPLE: a .ezi names
     * IP_17.ssf and the file is ip_17.ssf. */
    check(ez2_vfs_resolve("test_vfs_tmp/Song", "IP_17.ssf", out, sizeof out) &&
          strstr(out, "ip_17.ssf") != 0,
          "and so does a FILE - the .ezi's spelling is not the disk's");

    /* A .ezi may name another song's folder with a relative path, and the
     * separator it uses is a backslash. */
    check(ez2_vfs_resolve("test_vfs_tmp/Song", "..\\other\\bar1.abm",
                          out, sizeof out) &&
          strstr(out, "BAR1.abm") != 0,
          "`..` pops, a backslash separates, and every component resolves "
          "ignoring case - all three at once, which is what a .ezi does");

    check(ez2_vfs_resolve("test_vfs_tmp/Song", "./ip_17.ssf", out, sizeof out),
          "a `.` component is skipped rather than looked up");

    check(ez2_vfs_resolve("test_vfs_tmp/Song", "nosuch.ssf",
                          out, sizeof out) == 0,
          "a name that is not there under any spelling fails, rather than "
          "handing back something that will not open");

    check(ez2_vfs_resolve(0, "x", out, sizeof out) == 0 &&
          ez2_vfs_resolve("test_vfs_tmp", 0, out, sizeof out) == 0,
          "null arguments are refused");

    remove("test_vfs_tmp/Song/ip_17.ssf");
    remove("test_vfs_tmp/Other/BAR1.abm");

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}

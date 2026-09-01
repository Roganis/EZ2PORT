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

#include <sys/stat.h>

#ifdef _WIN32
#include <direct.h>
#define MKDIR(p) _mkdir(p)
#else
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

/* WHAT A RESOLVED PATH HAS TO DO IS OPEN. Every caller feeds the result
 * straight to fopen, so this is the assertion that matters on any platform. */
static int opens(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    fclose(f);
    return 1;
}

/* ...AND WHETHER IT ALSO CARRIES THE DISK'S SPELLING IS A PROPERTY OF THE
 * FILESYSTEM, NOT OF THE RESOLVER. `ez2_vfs_child` tries the caller's spelling
 * first and returns it when it stats - which on a case-INSENSITIVE filesystem
 * is every time, so `out` comes back spelled the way it was asked for. That is
 * correct: the path opens. It is only where case matters that the resolver has
 * to hand back the real name, and there it does.
 *
 * Probed rather than #ifdef'd. `_WIN32` is not the question - a Windows build
 * pointed at a case-sensitive share, or a Linux build on an exFAT stick, both
 * exist, and the compile-time guess is wrong for both. */
static int case_sensitive_fs(void)
{
    struct stat st;
    return stat("test_vfs_tmp/song", &st) != 0;
}

/* A SIBLING'S EXTENSION HAS ITS OWN CASE, and the shipped data varies it. */
static void test_sibling(void)
{
    const char *root = getenv("EZ2_ROOT");
    char out[2048], chart[2048];
    static const char *const kOdd[] = {
        "sound/5souldestructer/radiomix1p-5souldestructer-he.ez",
        "sound/5kafat/catch1p-5kafat-hd.ez"
    };
    size_t i;
    int found = 0;

    check(!ez2_vfs_sibling(0, "ezi", out, sizeof out) &&
          !ez2_vfs_sibling("a.ez", 0, out, sizeof out) &&
          !ez2_vfs_sibling("a.ez", "ezi", 0, 0),
          "null arguments are refused rather than crashing");

    if (!root) {
        printf("skip: EZ2_ROOT unset - the odd-case siblings are not checked\n");
        return;
    }
    /* These two charts' keysound indexes are spelled .EZI and .ezI. Deriving
     * the name by string surgery finds neither, and both charts then play in
     * SILENCE rather than failing - which is why this is pinned by name.
     *
     * THE CHART PATH IS RESOLVED FIRST, exactly as every real caller reaches
     * one: `ez2_vfs_sibling` is handed a path that opens, and finds the
     * sibling's own spelling from there - it is not a second case-insensitive
     * resolver for the directories above. Building the path by hand here
     * instead made the test depend on how the OPERATOR spelled their data
     * folder: a tree shipping `Sound\` rather than `sound\` failed both of
     * these while the library worked perfectly. */
    for (i = 0; i < sizeof kOdd / sizeof kOdd[0]; i++) {
        if (!ez2_vfs_resolve(root, kOdd[i], chart, sizeof chart))
            continue;
        if (ez2_vfs_sibling(chart, "ezi", out, sizeof out)) {
            found++;
            printf("      %s\n", strrchr(out, '/') ? strrchr(out, '/') + 1 : out);
        }
    }
    check(found == 2,
          "both of the library's odd-case .ezi resolve - two files out of "
          "12,360, each one a chart that would otherwise play with no sound "
          "and no error");

    check(ez2_vfs_resolve(root, "sound/babydance/streetmix1p-Babydance.ez",
                          chart, sizeof chart) &&
          ez2_vfs_sibling(chart, "ezi", out, sizeof out),
          "and an ordinary lower-case sibling still resolves");
    check(!ez2_vfs_sibling(chart, "nosuchext", out, sizeof out),
          "an extension nothing carries resolves to nothing");
}

int main(void)
{
    char out[1024];
    const char *root = "test_vfs_tmp";
    int ci;

    MKDIR(root);
    MKDIR("test_vfs_tmp/Song");
    MKDIR("test_vfs_tmp/Other");
    touch("test_vfs_tmp/Song/ip_17.ssf");
    touch("test_vfs_tmp/Other/BAR1.abm");

    ci = !case_sensitive_fs();
    if (ci)
        printf("      (the filesystem here is case-insensitive, so the "
               "resolved SPELLING is not checked - only that it opens)\n");

    check(ez2_vfs_child(root, "song", out, sizeof out) &&
          (ci || strstr(out, "Song") != 0),
          "a directory resolves against a different case");

    /* THE ONE THAT COST 1,229 SAMPLES IN A 400-CHART SAMPLE: a .ezi names
     * IP_17.ssf and the file is ip_17.ssf. */
    check(ez2_vfs_resolve("test_vfs_tmp/Song", "IP_17.ssf", out, sizeof out) &&
          opens(out) && (ci || strstr(out, "ip_17.ssf") != 0),
          "and so does a FILE - the .ezi's spelling is not the disk's");

    /* A .ezi may name another song's folder with a relative path, and the
     * separator it uses is a backslash. */
    check(ez2_vfs_resolve("test_vfs_tmp/Song", "..\\other\\bar1.abm",
                          out, sizeof out) &&
          opens(out) && (ci || strstr(out, "BAR1.abm") != 0),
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

    test_sibling();

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}

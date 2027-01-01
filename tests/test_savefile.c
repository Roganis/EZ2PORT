/* A save that fails leaves the old file, and a damaged score file does not
 * lock its chart. See ../ez2/savefile.h and ez2_ranking_submit.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#ifndef _WIN32
#define _XOPEN_SOURCE 700
#endif
#include "../ez2/file.h"
#include "../ez2/keyconf.h"
#include "../ez2/lampcfg.h"
#include "../ez2/portcfg.h"
#include "../ez2/ranking.h"
#include "../ez2/savefile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#include <process.h>
#define MKDIR(p) _mkdir(p)
#define PID _getpid()
#else
#include <signal.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#define MKDIR(p) mkdir(p, 0755)
#define PID (int)getpid()
#endif

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

static int holds(const char *path, const char *want)
{
    size_t n = 0;
    unsigned char *p = ez2_file_read(path, &n);
    int same = p && n == strlen(want) && memcmp(p, want, n) == 0;

    free(p);
    return same;
}

static int exists(const char *path)
{
    FILE *f = fopen(path, "rb");

    if (f)
        fclose(f);
    return f != 0;
}

#ifdef _WIN32
static DWORD WINAPI let_go(void *f)
{
    Sleep(40);
    fclose((FILE *)f);
    return 0;
}
#endif

int main(void)
{
    const char *base = getenv("TMPDIR");
    char dir[600], path[800], tmp[900], sound[700];
    ez2_ranking t;
    FILE *f;
    int place;

    snprintf(dir, sizeof dir, "%s/ez2_savefile_%d", base ? base : "/tmp", PID);
    MKDIR(dir);
    snprintf(path, sizeof path, "%s/a.ini", dir);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);

    check(ez2_savefile_write(path, "one", 3) && holds(path, "one"), "a new file is written");
    check(ez2_savefile_write(path, "second", 6) && holds(path, "second"), "and replaced");
    check(!exists(tmp), "with no temporary file left");

    {
        ez2_savefile s;

        f = ez2_savefile_open(&s, path);
        if (f)
            fputs("half", f);
        check(f && holds(path, "second"), "the old file stands while the new one is written");
        ez2_savefile_abandon(&s);
        check(holds(path, "second") && !exists(tmp), "and after giving up");
    }
    check(!ez2_savefile_write("/no/such/folder/x", "a", 1), "a folder that is not there is a failure");

#ifndef _WIN32
    {
        /* a disk that fills up: writes past 1 KB fail */
        struct rlimit was, small;
        ez2_portcfg pc;
        ez2_keyconf kc;
        ez2_lampcfg lc;
        char set[800], keys[800], lamps[800];

        snprintf(set, sizeof set, "%s/settings.ini", dir);
        snprintf(keys, sizeof keys, "%s/keys.ini", dir);
        snprintf(lamps, sizeof lamps, "%s/lamps.ini", dir);
        ez2_savefile_write(set, "old", 3);
        ez2_savefile_write(keys, "old", 3);
        ez2_savefile_write(lamps, "old", 3);
        ez2_portcfg_defaults(&pc);
        ez2_keyconf_defaults(&kc);
        ez2_lampcfg_defaults(&lc);
        signal(SIGXFSZ, SIG_IGN);
        getrlimit(RLIMIT_FSIZE, &was);
        small = was;
        small.rlim_cur = 100;
        setrlimit(RLIMIT_FSIZE, &small);
        place = ez2_portcfg_save(set, &pc);
        check(!place, "settings on a full disk report the failure");
        check(ez2_keyconf_save(keys, &kc) != 0, "the key map too");
        check(!ez2_lampcfg_save(lamps, &lc), "and the lamps");
        setrlimit(RLIMIT_FSIZE, &was);
        check(holds(set, "old") && holds(keys, "old") && holds(lamps, "old"),
              "and all three old files are whole");
        check(ez2_portcfg_save(set, &pc) && ez2_keyconf_save(keys, &kc) == 0 &&
              ez2_lampcfg_save(lamps, &lc) && !holds(set, "old"),
              "with room again they save");
        remove(set); remove(keys); remove(lamps);
    }
    {
        char link[800];
        struct stat st;

        snprintf(link, sizeof link, "%s/link.ini", dir);
        chmod(path, 0600);
        if (symlink(path, link) == 0) {
            check(ez2_savefile_write(link, "via", 3) && holds(path, "via") &&
                  lstat(link, &st) == 0 && S_ISLNK(st.st_mode),
                  "a linked settings file stays a link");
            check(stat(path, &st) == 0 && (st.st_mode & 0777) == 0600, "and keeps its mode");
            remove(link);
        }
    }
#endif
#ifdef _WIN32
    /* ez2phones reading the file as it is saved */
    {
        HANDLE t;

        f = fopen(path, "rb");
        t = f ? CreateThread(0, 0, let_go, f, 0, 0) : 0;
        check(t && ez2_savefile_write(path, "late", 4) && holds(path, "late"),
              "a file somebody is reading is written as soon as they are done");
        if (t) { WaitForSingleObject(t, INFINITE); CloseHandle(t); }
    }
#endif
    remove(path);

    /* ---- a score file cut short ---- */
    snprintf(sound, sizeof sound, "%s/sound", dir);
    MKDIR(sound);
    snprintf(path, sizeof path, "%s/rank_5KeyMix_x.bin", sound);
    f = fopen(path, "wb");
    if (f) { fputs("cut", f); fclose(f); }
    place = ez2_ranking_submit(dir, "5KeyMix", "x", 0, "ROGA", 1234, &t);
    check(place == 0 && t.slots[0].score == 1234, "a score on a chart with a damaged table is kept");
    check(ez2_ranking_load(dir, "5KeyMix", "x", 0, &t) == EZ2_RANKING_OK &&
          t.slots[0].score == 1234, "and is on the disk");
    snprintf(tmp, sizeof tmp, "%s.bad", path);
    check(holds(tmp, "cut"), "with the damaged file set aside");
    check(ez2_ranking_submit(dir, "5KeyMix", "x", 0, "ROGA", 10, &t) == -1,
          "a score below the name's own is no failure, only no place");
    remove(tmp); remove(path);
    place = ez2_ranking_submit("/no/such/root", "5KeyMix", "x", 0, "ROGA", 5, &t);
    check(place == EZ2_RANKING_NOT_SAVED, "a score that cannot be written says so");
#ifdef _WIN32
    _rmdir(sound); _rmdir(dir);
#else
    rmdir(sound); rmdir(dir);
#endif

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}

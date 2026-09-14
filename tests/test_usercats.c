/* The port's own song-select banks, read from `<songs>/categories.ini`
 * (usercats.h): the default file, the order, the labels, an unknown name
 * being appended, and a song.ini landing in the bank it names.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "../ez2/usercats.h"
#include "../ez2/usersongs.h"
#include "../ez2/songdb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <direct.h>
#define EZ2_TEST_MKDIR(p) _mkdir(p)
#else
#define EZ2_TEST_MKDIR(p) mkdir(p, 0755)
#endif

static int fails;
static void check(int ok, const char *what)
{
    printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) fails++;
}

static void put(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    if (f) { fputs(text, f); fclose(f); }
}

static char *slurp(const char *path)
{
    static char buf[4096];
    FILE *f = fopen(path, "rb");
    size_t n = 0;

    buf[0] = 0;
    if (f) {
        n = fread(buf, 1, sizeof buf - 1, f);
        fclose(f);
    }
    buf[n] = 0;
    return buf;
}

int main(void)
{
    char root[512], ini[600], dir[600], path[700];
    const char *tmp = getenv("TMPDIR");
    ez2_songdb db;

    snprintf(root, sizeof root, "%s/ez2_usercats_test", tmp ? tmp : "/tmp");
    EZ2_TEST_MKDIR(root);
    snprintf(ini, sizeof ini, "%s/categories.ini", root);
    remove(ini);

    /* no root: no banks, and nothing written */
    ez2_usercats_load(0);
    check(ez2_usercats_count() == 0, "no root: no banks");
    check(ez2_usercats_default() < 0, "no root: no default bank");

    /* THE FILE IS WRITTEN WHEN IT IS ABSENT, and it is the set the port used
     * to compile in - so a tree that has never seen it behaves as before. */
    ez2_usercats_load(root);
    check(ez2_usercats_count() == 3, "the default file defines three banks");
    check(strcmp(ez2_usercats_name(0), "CUSTOM") == 0 &&
          strcmp(ez2_usercats_name(1), "DJM") == 0 &&
          strcmp(ez2_usercats_name(2), "BM3") == 0, "  ...CUSTOM, DJM, BM3");
    check(ez2_usercats_always(0) && !ez2_usercats_always(1),
          "  ...CUSTOM always, DJM only when it has songs");
    check(strcmp(ez2_usercats_art(1), "category_49.bmp") == 0,
          "  ...DJM keeps the Sortimage it always had");
    check(ez2_usercats_default() == 0, "  ...a song with no Category joins the first");
    check(strstr(slurp(ini), "[DJM]") != 0, "  ...and the file is on disk");

    /* the lookup a song.ini's Category goes through */
    check(ez2_usercats_find("djm") == 1, "the name matches case-insensitively");
    check(ez2_usercats_find("") < 0, "an empty name matches nothing");
    /* and a NUMERIC Category never reaches this lookup - usersongs.c tests
     * for digits first, or "3" would register a bank called "3" */
    check(ez2_usercats_count() == 3, "  ...and nothing was appended by that");

    /* AN UNKNOWN NAME IS APPENDED rather than dropped, so a library that
     * arrives with a bank of its own gets a tab with nothing edited first. */
    check(ez2_usercats_find("TECHNIKA") == 3, "an unknown bank is appended");
    check(strstr(slurp(ini), "[TECHNIKA]") != 0, "  ...and written to the file");
    ez2_usercats_load(root);
    check(ez2_usercats_count() == 4 &&
          strcmp(ez2_usercats_name(3), "TECHNIKA") == 0, "  ...and it survives a reload");

    /* THE FILE DECIDES THE ORDER AND THE LABELS - the whole point of it. */
    put(ini, "[DJM]\nName = DJMAX\n Show = always \n\n"
             "[MINE]\n; a comment\nArt = mine.bmp\n\n"
             "[CUSTOM]\n");
    ez2_usercats_load(root);
    check(ez2_usercats_count() == 3, "a rewritten file redefines the banks");
    check(strcmp(ez2_usercats_name(0), "DJM") == 0 &&
          strcmp(ez2_usercats_label(0), "DJMAX") == 0 &&
          ez2_usercats_always(0), "  ...order, label and Show all follow it");
    check(strcmp(ez2_usercats_label(1), "MINE") == 0 &&
          strcmp(ez2_usercats_art(1), "mine.bmp") == 0,
          "  ...a bank with no Name is labelled by its section");
    check(ez2_usercats_find("CUSTOM") == 2, "  ...CUSTOM moved to the end");

    /* and the merge puts the song in the bank its song.ini names */
    snprintf(dir, sizeof dir, "%s/mysong", root);
    EZ2_TEST_MKDIR(dir);
    snprintf(path, sizeof path, "%s/song.ini", dir);
    put(path, "[Song]\nKey = mysong\nTitle = My Song\nCategory = DJM\n\n"
              "[Charts]\nStreetMix.NM = 4\n");
    snprintf(path, sizeof path, "%s/streetmix1p-mysong.ez", dir);
    put(path, "EZFF");
    memset(&db, 0, sizeof db);
    ez2_usersongs_set_root(root);
    check(ez2_usersongs_merge(&db, "StreetMix") == 1, "one package merged");
    check(db.groups[EZ2_SONGDB_CATEGORIES + 0].count == 1,
          "  ...into the FIRST group, because DJM is first in the file now");
    ez2_songdb_free(&db);

    printf(fails ? "\n%d check(s) failed\n" : "\nall checks passed\n", fails);
    return fails ? 1 : 0;
}

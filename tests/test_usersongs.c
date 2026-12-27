/* The user-song packages: song.ini merged into a table, the folder and
 * asset lookups, and the plaintext readers (usersongs.h, file.c).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "../ez2/usersongs.h"
#include "../ez2/textspec.h"
#include "../ez2/songdb.h"
#include "../ez2/file.h"
#include "../ez2/keytable.h"
#include "../ez2/ranking.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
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

/* Does `hay` contain `needle`, ignoring case? The package folder's on-disk
 * spelling is what a case-sensitive file system hands back; on Windows the
 * literal path exists as typed and the resolver returns THAT spelling, and
 * either is the same folder. */
static int has_ci(const char *hay, const char *needle)
{
    size_t n = strlen(needle), i;
    for (i = 0; hay[i]; i++) {
        size_t k;
        for (k = 0; k < n && hay[i + k]; k++)
            if (tolower((unsigned char)hay[i + k]) != tolower((unsigned char)needle[k]))
                break;
        if (k == n)
            return 1;
    }
    return 0;
}

static void put(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    if (f) { fputs(text, f); fclose(f); }
}

int main(void)
{
    char root[512], dir[600], path[700], out[2048];
    ez2_songdb db;
    const char *tmp = getenv("TMPDIR");
    unsigned char *bytes;
    size_t n;
    int start = -1;

    snprintf(root, sizeof root, "%s/ez2_usersongs_test", tmp ? tmp : "/tmp");
    snprintf(dir, sizeof dir, "%s/MySong", root);
    EZ2_TEST_MKDIR(root);
    EZ2_TEST_MKDIR(dir);
    snprintf(path, sizeof path, "%s/song.ini", dir);
    put(path, "[Song]\nKey = mysong\nTitle = My Song\nCategory = 3\n\n"
              "[Charts]\nStreetMix.NM = 4 ; streetmix1p-mysong.ez\n"
              "StreetMix.HD = 8\n7StreetMix.NM = 5\n\n"
              "[Assets]\nDisc = disc.abm\nPreview = preview.ssf\n\n"
              "[Bga]\nFile = movie.mp4\nStartMs = 500\n");
    snprintf(path, sizeof path, "%s/disc.abm", dir);        put(path, "x");
    snprintf(path, sizeof path, "%s/movie.mp4", dir);       put(path, "x");
    snprintf(path, sizeof path, "%s/streetmix1p-mysong.ez", dir);
    {
        static const unsigned char ez[] = "EZFF\0\x08 plaintext chart bytes follow";
        FILE *f = fopen(path, "wb");
        if (f) { fwrite(ez, 1, sizeof ez - 1, f); fclose(f); }
    }
    snprintf(path, sizeof path, "%s/streetmix1p-mysong.ezi", dir);
    put(path, "1 1 kick.wav\n2 1 snare.wav\n");

    /* off: nothing resolves */
    ez2_usersongs_set_root(0);
    check(!ez2_usersongs_dir("mysong", out, sizeof out), "no root: no package");

    ez2_usersongs_set_root(root);
    check(ez2_usersongs_dir("MYSONG", out, sizeof out) && has_ci(out, "MySong"),
          "the package folder resolves case-insensitively");

    memset(&db, 0, sizeof db);
    check(ez2_usersongs_merge(&db, "StreetMix") == 1, "one package merged for StreetMix");
    check(db.count == 1 && strcmp(db.entries[0].key, "mysong") == 0,
          "  ...as the entry 'mysong'");
    check(db.count == 1 && db.entries[0].steps[0].level == 4 &&
          db.entries[0].steps[1].level == 8 && db.entries[0].steps[2].level == 0,
          "  ...with NM 4 and HD 8, no SHD");
    check(strcmp(db.entries[0].name, "My Song") == 0, "  ...the title as the name");
    check(db.groups[2].count == 1 && strcmp(db.groups[2].keys[0], "mysong") == 0,
          "  ...in category 3's group");
    check(ez2_usersongs_merge(&db, "StreetMix") == 0 && db.count == 1,
          "merging again adds nothing");
    check(ez2_usersongs_merge(&db, "ClubMix") == 0, "no ClubMix chart: not merged there");
    ez2_songdb_free(&db);

    check(ez2_usersongs_asset("mysong", "Disc", out, sizeof out) && strstr(out, "disc.abm"),
          "the Disc asset resolves");
    check(!ez2_usersongs_asset("mysong", "Songname", out, sizeof out),
          "an asset the ini does not name does not");
    check(ez2_usersongs_bga("mysong", out, sizeof out, &start) && start == 500 &&
          strstr(out, "movie.mp4"), "the movie and its 500 ms start");
    check(!ez2_usersongs_bga_pictures("mysong", out, sizeof out), "  and no pictures, which it does not name");

    /* a converter's title is text; a picture made by hand stays one */
    {
        char song[700], ini[800], bms[800];

        snprintf(song, sizeof song, "%s/text", root);
        EZ2_TEST_MKDIR(song);
        snprintf(ini, sizeof ini, "%s/manifest.ini", song);
        put(ini, "[system/x.abm]\nsize = 8,8\nline = \"x\" | 1,7,5 | bold | ffffff | left\n");
        snprintf(song, sizeof song, "%s/Theirs", root);
        EZ2_TEST_MKDIR(song);
        snprintf(ini, sizeof ini, "%s/song.ini", song);
        put(ini, "[Song]\nKey = theirs\nTitle = A title; longer than the thirty-two bytes of the table\n"
                 "Converter = any 1\n[Charts]\nStreetMix.NM = 3\n");
        snprintf(song, sizeof song, "%s/Bms", root);
        EZ2_TEST_MKDIR(song);
        snprintf(bms, sizeof bms, "%s/song.ini", song);
        put(bms, "[Song]\nKey = bms\nTitle = One\nArtist = Someone / movie: Another\nConverter = bmson2ez 1\n[Charts]\nStreetMix.NM = 3\n");
        if (ez2_textspec_load(strcat(strcpy(song, root), "/text"), 0) && ez2_textspec_song("probe", "p", 0)) {
            const char *t;

            memset(&db, 0, sizeof db);
            ez2_usersongs_merge(&db, "StreetMix");
            ez2_songdb_free(&db);
            t = ez2_textspec_words("system/songname/theirs.abm");
            check(t && strcmp(t, "A title; longer than the thirty-two bytes of the table") == 0,
                  "a converted song's title is text, whole");
            check(!ez2_textspec_has("system/songname/mysong.abm"), "one made by hand keeps its picture");
            /* asked for again with the same words, a plate is not drawn anew */
            {
                unsigned g = ez2_textspec_generation();

                check(ez2_textspec_song("bms", "One", "Someone") && ez2_textspec_generation() == g,
                      "one made from a BMS song has its artist, without who made its video");
                check(ez2_textspec_song("theirs", t, "") && ez2_textspec_generation() == g, "another converter's has the title alone");
            }
            ez2_textspec_load(song, 0);
            ez2_usersongs_titles();
            check(ez2_textspec_has("system/songname/theirs.abm"), "and it is there again after a new manifest");
        }
        remove(bms);
        remove(ini);                    /* the folder outlives this run */
    }

    /* the plaintext readers need no executable */
    snprintf(path, sizeof path, "%s/streetmix1p-mysong.ez", dir);
    bytes = ez2_file_read_decrypted(path, 0, EZ2_KEY_EZ, &n);
    check(bytes && n > 4 && memcmp(bytes, "EZFF", 4) == 0, "a plaintext EZFF reads as-is");
    free(bytes);
    snprintf(path, sizeof path, "%s/streetmix1p-mysong.ezi", dir);
    bytes = ez2_file_read_decrypted(path, 0, EZ2_KEY_EZI, &n);
    check(bytes && strncmp((char *)bytes, "1 1 kick.wav", 12) == 0, "a plaintext .ezi reads as-is");
    free(bytes);

    /* the ranking table lives in the package */
    check(ez2_ranking_path(root, "StreetMix", "mysong", 1, out, sizeof out) &&
          has_ci(out, "MySong") && strstr(out, "rank_StreetMix_mysong-hd.bin"),
          "the package keeps its own ranking file");

    printf("%s\n", fails ? "FAILED" : "PASSED");
    return fails ? 1 : 0;
}

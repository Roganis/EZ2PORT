/* The user-song packages: song.ini merged into a table, the folder and
 * asset lookups, and the plaintext readers (usersongs.h, file.c).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "../ez2/usersongs.h"
#include "../ez2/textspec.h"
#include "../ez2/usercats.h"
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

static void song_put(const char *root, const char *key, const char *title, int level)
{
    char path[1400], text[300];

    snprintf(path, sizeof path, "%s/%s", root, key);
    EZ2_TEST_MKDIR(path);
    snprintf(path, sizeof path, "%s/%s/song.ini", root, key);
    snprintf(text, sizeof text, "[Song]\nKey = %s\nTitle = %s\n[Charts]\nStreetMix.NM = %d\n",
             key, title, level);
    put(path, text);
}

/* The level NM has in a fresh merge, -1 when the song is not there. */
static int merged_level(const char *key, int *count)
{
    ez2_songdb db;
    const ez2_song_entry *e;
    int level;

    memset(&db, 0, sizeof db);
    ez2_usersongs_merge(&db, "StreetMix");
    e = ez2_songdb_find(&db, key);
    level = e ? e->steps[0].level : -1;
    if (count)
        *count = db.count;
    ez2_songdb_free(&db);
    return level;
}

static int fake_import(const char *folder, const char *out_root, char *key, size_t n)
{
    (void)folder;
    snprintf(key, n, "tomake");
    song_put(out_root, key, "Made", 14);
    return 1;
}

/* A folder of songs is a category. */
static void test_packs(const char *tmp)
{
    char root[1024], index[1100], path[1400], pack[1200], out[2048];
    const char *const names[] = { "Second_Pack", "[Label] First; pack", "delight",
                                  "A_name_longer_than_a_category_can_hold" };
    ez2_songdb db;
    int i, round, n;

    snprintf(root, sizeof root, "%s/ez2_songpacks_test", tmp);
    snprintf(index, sizeof index, "%s/ez2_songpacks_test.cache", tmp);
    EZ2_TEST_MKDIR(root);
    remove(index);
    snprintf(path, sizeof path, "%s/categories.ini", root);
    remove(path);
    for (i = 0; i < 4; i++) {
        char key[16];

        snprintf(pack, sizeof pack, "%s/%s", root, names[i]);
        EZ2_TEST_MKDIR(pack);
        snprintf(key, sizeof key, "inpack%d", i);
        song_put(pack, key, "P", 5 + i);
    }
    snprintf(pack, sizeof pack, "%s/Second_Pack", root);
    snprintf(path, sizeof path, "%s/later", pack);              /* from a run before */
    snprintf(out, sizeof out, "%s/song.ini", path);
    remove(out);
    snprintf(out, sizeof out, "%s/tomake/song.ini", pack);
    remove(out);
    snprintf(out, sizeof out, "%s/To Make/a.bmson", pack);
    remove(out);
    song_put(root, "loose", "L", 3);
    song_put(pack, "loose", "Another of the name", 19);
    snprintf(path, sizeof path, "%s/inpack0/song.ini", pack);   /* what a converter may have said */
    put(path, "[Song]\nKey = inpack0\nTitle = P\nCategory = DJM\n[Charts]\nStreetMix.NM = 5\n");

    ez2_usersongs_set_index(0);
    for (round = 0; round < 3; round++) {       /* new; from the index; the same again */
        ez2_usersongs_set_root(root);
        ez2_usersongs_set_index(index);
        if (round == 1)
            ez2_usersongs_scan();
        memset(&db, 0, sizeof db);
        n = ez2_usersongs_merge(&db, "StreetMix");
        check(n == 5 && ez2_usercats_count() == 7, "four packs and a loose song: four categories more");
        check(strcmp(ez2_usercats_name(3), "A_name_longer_than_a_category_c") == 0 &&
              strcmp(ez2_usercats_label(4), "Second Pack") == 0 &&
              strcmp(ez2_usercats_name(4), "Second_Pack") == 0 &&
              strcmp(ez2_usercats_name(5), "[Label] First; pack") == 0 &&
              strcmp(ez2_usercats_name(6), "delight") == 0,
              "  ...by name, a long one cut, underscores shown as spaces");
        check(db.groups[EZ2_SONGDB_CATEGORIES].count == 1 &&
              db.groups[EZ2_SONGDB_CATEGORIES + 4].count == 1 &&
              strcmp(db.groups[EZ2_SONGDB_CATEGORIES + 4].keys[0], "inpack0") == 0,
              "  ...the folder says which, not song.ini");
        ez2_songdb_free(&db);
    }
    check(merged_level("loose", 0) == 3, "of two songs of one name, the one outside a pack");
    check(ez2_usersongs_dir("INPACK1", out, sizeof out) && strstr(out, "/[Label] First; pack/inpack1"),
          "a song in a pack has its folder");
    check(!ez2_usersongs_dir("delight", out, sizeof out), "a pack is not a song, whatever its name");

    song_put(pack, "later", "New", 12);
    ez2_usersongs_scan();
    check(merged_level("later", 0) == 12, "a song put in a pack later is seen");

    /* one to convert, in a pack */
    snprintf(path, sizeof path, "%s/To Make", pack);
    EZ2_TEST_MKDIR(path);
    snprintf(path, sizeof path, "%s/To Make/a.bmson", pack);
    put(path, "{}");
    ez2_usersongs_set_importer(fake_import);
    check(merged_level("tomake", 0) == 14 && ez2_usersongs_dir("tomake", out, sizeof out) &&
          strstr(out, "/Second_Pack/tomake"), "one converted in a pack stays in it");
    ez2_usersongs_set_importer(0);
    ez2_usersongs_set_index(0);
    ez2_usersongs_set_root(0);
}

/* The file that stands for every song.ini, and the scan on a thread. */
static void test_index(const char *tmp)
{
    char root[1024], index[1100], path[1400], key[16], out[1400];
    int i, n = 0;

    snprintf(root, sizeof root, "%s/ez2_songindex_test", tmp);
    snprintf(index, sizeof index, "%s/ez2_songindex_test.cache", tmp);
    EZ2_TEST_MKDIR(root);
    remove(index);
    for (i = 0; i < 700; i++) {
        snprintf(key, sizeof key, "Song%03d", i);
        song_put(root, key, "T", 1 + i % 20);
    }
    ez2_usersongs_set_root(root);
    ez2_usersongs_set_index(index);
    check(merged_level("song699", &n) == 1 + 699 % 20 && n == 700, "700 songs merge");
    ez2_usersongs_set_root(root);           /* as a new start: nothing known but the file */
    ez2_usersongs_scan();
    check(merged_level("song123", &n) == 1 + 123 % 20 && n == 700, "and again from the index, on a thread");

    /* edited in place, to the same length: only the file's own time tells */
    song_put(root, "Song005", "Longer", 9);
    check(merged_level("song005", 0) == 9, "a song.ini edited in place is seen");
    ez2_usersongs_set_root(root);
    check(merged_level("song005", 0) == 9, "...and the index was brought up to date");
    song_put(root, "Song005", "Longer still", 7);
    ez2_usersongs_scan();
    merged_level("song005", 0);
    ez2_usersongs_scan();
    check(merged_level("song005", 0) == 7, "...by the threaded scan too, the next time at the latest");

    song_put(root, "NewOne", "N", 11);
    check(ez2_usersongs_dir("NewOne", out, sizeof out), "a new folder answers before any scan");
    ez2_usersongs_scan();
    check(merged_level("newone", &n) == 11 && n == 701, "a new folder is seen");
    snprintf(path, sizeof path, "%s/NewOne/song.ini", root);
    remove(path);
    check(merged_level("newone", &n) == -1 && n == 700, "and one that lost its song.ini is gone");
    check(!ez2_usersongs_dir("notthere", out, sizeof out), "a shipped song has no folder");

    {   /* a damaged file is not believed */
        FILE *f = fopen(index, "r+b");

        check(f != 0, "the index was written");
        if (f) {
            fseek(f, 3000, SEEK_SET);
            fputs("damaged", f);
            fclose(f);
        }
        ez2_usersongs_set_root(root);
        ez2_usersongs_scan();
        check(merged_level("song010", &n) == 11 && n == 700, "a damaged index is read past");
        put(index, "EZ2SONG2");
        ez2_usersongs_set_root(root);
        check(merged_level("song010", &n) == 11 && n == 700, "and a cut one");
    }
    ez2_usersongs_set_index(0);
    ez2_usersongs_set_root(0);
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
    put(path, "[Song]\nKey = mysong\nTitle = My Song\nCategory = 3\nVersion = 11 ; ver.be\n\n"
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
    check(db.count == 1 && db.entries[0].kind == 11 && ez2_usersongs_version("mysong") == 11,
          "  ...from the game it says");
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
            check(ez2_usersongs_version("theirs") == -1, "one that does not say is from none");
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

    test_index(tmp ? tmp : "/tmp");
    test_packs(tmp ? tmp : "/tmp");
    printf("%s\n", fails ? "FAILED" : "PASSED");
    return fails ? 1 : 0;
}

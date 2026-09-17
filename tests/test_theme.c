/* The theme overlay (ez2/theme.h): a theme's file wins for the kinds a theme
 * may replace, the game's own stands for everything else, and no theme means
 * no change.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "../ez2/theme.h"
#include "../ez2/vfs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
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
    if (f) {
        fputs("x", f);
        fclose(f);
    }
}

static int ends_with_ci(const char *s, const char *tail)
{
    size_t n = strlen(s), t = strlen(tail);
    size_t i;
    if (t > n)
        return 0;
    for (i = 0; i < t; i++) {
        int a = s[n - t + i], b = tail[i];
        if (a == '\\') a = '/';
        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (a != b)
            return 0;
    }
    return 1;
}

int main(void)
{
    char base[512], game[600], theme1[600], theme2[600], out[2048];
    const char *tmp = getenv("TMPDIR");

    snprintf(base, sizeof base, "%s/ez2theme_%ld", tmp && tmp[0] ? tmp : "/tmp",
             (long)time(0));
    snprintf(game, sizeof game, "%s/game", base);
    snprintf(theme1, sizeof theme1, "%s/t1", base);
    snprintf(theme2, sizeof theme2, "%s/t2", base);
    MKDIR(base); MKDIR(game); MKDIR(theme1); MKDIR(theme2);
    {
        char p[700];
        snprintf(p, sizeof p, "%s/System", game); MKDIR(p);
        snprintf(p, sizeof p, "%s/System/Title", game); MKDIR(p);
        snprintf(p, sizeof p, "%s/System/Title/Title.str", game); touch(p);
        snprintf(p, sizeof p, "%s/System/Title/logo.abm", game); touch(p);
        snprintf(p, sizeof p, "%s/System/5keymix.gds", game); touch(p);
        snprintf(p, sizeof p, "%s/system", theme1); MKDIR(p);
        snprintf(p, sizeof p, "%s/system/title", theme1); MKDIR(p);
        snprintf(p, sizeof p, "%s/system/title/TITLE.STR", theme1); touch(p);
        snprintf(p, sizeof p, "%s/system/5KEYMIX.GDS", theme1); touch(p);
        snprintf(p, sizeof p, "%s/system", theme2); MKDIR(p);
        snprintf(p, sizeof p, "%s/system/title", theme2); MKDIR(p);
        snprintf(p, sizeof p, "%s/system/title/title.str", theme2); touch(p);
        snprintf(p, sizeof p, "%s/system/title/logo.abm", theme2); touch(p);
    }

    /* No theme: the game's own, exactly as before. */
    check(ez2_theme_count() == 0, "no theme registered at start");
    check(ez2_vfs_resolve(game, "system\\title\\Title.str", out, sizeof out) &&
          strstr(out, "/game/") != 0, "without themes the game tree resolves");

    ez2_theme_set_root(game);
    check(ez2_theme_add(theme1) && ez2_theme_add(theme2), "two themes added");
    check(ez2_theme_count() == 2, "count is two");

    /* The first theme wins, in its own spelling. */
    check(ez2_vfs_resolve(game, "system\\title\\Title.str", out, sizeof out) &&
          strstr(out, "/t1/") != 0 && ends_with_ci(out, "title/TITLE.STR"),
          "the first theme's clip wins");
    /* A file only the second theme has comes from it. */
    check(ez2_vfs_resolve(game, "system\\title\\logo.abm", out, sizeof out) &&
          strstr(out, "/t2/") != 0, "the second theme's texture is found");
    /* A .gds is not a theme's to change, even when a theme carries one. */
    check(ez2_vfs_resolve(game, "system\\5keymix.gds", out, sizeof out) &&
          strstr(out, "/game/") != 0, "a .gds stays the game's");
    check(!ez2_theme_allows("foo.ini") && !ez2_theme_allows("chart.ez") &&
          ez2_theme_allows("A.STR") && ez2_theme_allows("x.pvi"),
          "the allow list by extension");
    /* A directory resolved first, then a file under it - the way skin.c and
     * the screens work - still lands in the theme. */
    {
        char dir[2048];
        check(ez2_vfs_resolve(game, "system\\title", dir, sizeof dir) &&
              ez2_vfs_resolve(dir, "Title.str", out, sizeof out) &&
              strstr(out, "/t1/") != 0, "a two-step resolve lands in the theme");
    }
    /* A path outside the game root is never redirected. */
    check(!ez2_vfs_resolve(theme2, "nothere.str", out, sizeof out),
          "a miss outside the root is a miss");
    check(ez2_theme_rel(game, out, sizeof out) && out[0] == 0, "root's rel is empty");
    {
        char longer[700];
        snprintf(longer, sizeof longer, "%sx", game);
        check(!ez2_theme_rel(longer, out, sizeof out), "a lookalike root is not the root");
    }
    /* The card: theme.ini's fields, and a folder without one named for itself. */
    {
        ez2_theme_info info;
        char p[700];
        FILE *f;

        snprintf(p, sizeof p, "%s/theme.ini", theme1);
        f = fopen(p, "wb");
        if (f) {
            fputs("; a card\n[theme]\nName = Neon\nVersion = 1.2\nAuthor = me\n"
                  "GameVersion = 1510\nDescription = glow\n", f);
            fclose(f);
        }
        check(ez2_theme_read_info(theme1, &info) && strcmp(info.name, "Neon") == 0 &&
              strcmp(info.version, "1.2") == 0 && strcmp(info.author, "me") == 0 &&
              info.game_version == 1510 && strcmp(info.description, "glow") == 0,
              "theme.ini is read");
        f = fopen(p, "wb");
        if (f) {
            fputs("[Theme]\nName = Caps\nGameVersion = 150\n", f);
            fclose(f);
        }
        check(ez2_theme_read_info(theme1, &info) && strcmp(info.name, "Caps") == 0 &&
              info.game_version == 150, "[Theme] in any case is the card");
        check(!ez2_theme_read_info(theme2, &info) && strcmp(info.name, "t2") == 0 &&
              info.game_version == 0, "no card: named for the folder, any data");
    }
    /* Cleared, the game tree is back. */
    ez2_theme_clear();
    check(ez2_vfs_resolve(game, "system\\title\\Title.str", out, sizeof out) &&
          strstr(out, "/game/") != 0, "cleared: the game tree again");

    printf("%s\n", failures ? "theme: FAIL" : "theme: ok");
    return failures ? 1 : 0;
}

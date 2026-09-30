/* test_themes - core/themes.c's answers as JSON, for tests/test_themes.py
 * to hold against tools/editor/themes.py (EZ2EDIT-ROADMAP.md step 8).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 *   test_themes list    THEME
 *   test_themes diff    THEME ROOT SCREENS
 *   test_themes card    DIR NAME VERSION AUTHOR DESCRIPTION GAMEVERSION
 *   test_themes remove  THEME REL          test_themes restore THEME REL
 *   test_themes export  THEME ZIP          test_themes import  THEME ZIP [replace]
 *   test_themes new     THEME NAME ROOT EXE
 *   test_themes play    THEME [FOLDER...]  test_themes playlist THEME
 *   test_themes rename  DIR NAME
 */
#include "../tools/ez2edit/core/themes.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void jstr(const char *s)
{
    putchar('"');
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') putchar('\\');
        putchar(*s);
    }
    putchar('"');
}

int main(int argc, char **argv)
{
    char err[700] = "", out[2400];
    if (argc >= 3 && !strcmp(argv[1], "list")) {
        ez2_theme_row *r;
        int n = ez2_themes_list(argv[2], &r), i;
        putchar('[');
        for (i = 0; i < n; i++) {
            printf("%s{\"dir\":", i ? "," : "");
            jstr(r[i].dir);
            printf(",\"folder\":"); jstr(r[i].folder);
            printf(",\"name\":"); jstr(r[i].card.name);
            printf(",\"version\":"); jstr(r[i].card.version);
            printf(",\"author\":"); jstr(r[i].card.author);
            printf(",\"game_version\":"); jstr(r[i].card.game_version);
            printf(",\"current\":%s,\"playing\":%d}", r[i].current ? "true" : "false", r[i].playing);
        }
        printf("]\n");
        free(r);
        return 0;
    }
    if (argc >= 5 && !strcmp(argv[1], "diff")) {
        ez2_theme_file *f;
        long long total = 0;
        int orphans = 0, n = ez2_theme_diff(argv[2], argv[3], argv[4], &f, &total, &orphans), i;
        printf("{\"total\":%lld,\"orphans\":%d,\"files\":[", total, orphans);
        for (i = 0; i < n; i++) {
            printf("%s{\"path\":", i ? "," : "");
            jstr(f[i].path);
            printf(",\"size\":%lld,\"kind\":", f[i].size);
            jstr(f[i].kind);
            printf(",\"for\":");
            if (f[i].has_for) jstr(f[i].stands_for); else printf("null");
            putchar('}');
        }
        printf("]}\n");
        free(f);
        return 0;
    }
    if (argc >= 8 && !strcmp(argv[1], "card")) {
        ez2_theme_card c;
        memset(&c, 0, sizeof c);
        snprintf(c.name, sizeof c.name, "%s", argv[3]);
        snprintf(c.version, sizeof c.version, "%s", argv[4]);
        snprintf(c.author, sizeof c.author, "%s", argv[5]);
        snprintf(c.description, sizeof c.description, "%s", argv[6]);
        snprintf(c.game_version, sizeof c.game_version, "%s", argv[7]);
        return ez2_theme_write_card(argv[2], &c) ? 0 : 1;
    }
    if (argc >= 4 && !strcmp(argv[1], "remove"))
        return ez2_theme_remove(argv[2], argv[3], err, sizeof err) ? 0 : (printf("error: %s\n", err), 1);
    if (argc >= 4 && !strcmp(argv[1], "restore"))
        return ez2_theme_restore(argv[2], argv[3], err, sizeof err) ? 0 : (printf("error: %s\n", err), 1);
    if (argc >= 4 && !strcmp(argv[1], "export"))
        return ez2_theme_export(argv[2], argv[3], err, sizeof err) ? 0 : (printf("error: %s\n", err), 1);
    if (argc >= 4 && !strcmp(argv[1], "import")) {
        int ok = ez2_theme_import(argv[2], argv[3], argc > 4, out, sizeof out, err, sizeof err);
        printf("%s: %s\n", ok ? "ok" : "error", err);
        return ok ? 0 : 1;
    }
    if (argc >= 6 && !strcmp(argv[1], "new")) {
        int ok = ez2_theme_new(argv[2], argv[3], argv[4], argv[5], out, sizeof out, err, sizeof err);
        printf("%s: %s\n", ok ? "ok" : "error", ok ? out : err);
        return ok ? 0 : 1;
    }
    if (argc >= 3 && !strcmp(argv[1], "play"))
        return ez2_theme_set_playlist(argv[2], (const char *const *)argv + 3, argc - 3, err, sizeof err) ? 0 :
               (printf("error: %s\n", err), 1);
    if (argc >= 3 && !strcmp(argv[1], "playlist")) {
        char l[64][256];
        int n = ez2_theme_playlist(argv[2], l, 64), i;
        for (i = 0; i < n; i++)
            printf("%s%s", i ? "," : "", l[i]);
        printf("\n");
        return 0;
    }
    if (argc >= 4 && !strcmp(argv[1], "rename")) {
        int ok = ez2_theme_rename(argv[2], argv[3], out, sizeof out, err, sizeof err);
        printf("%s: %s\n", ok ? "ok" : "error", ok ? out : err);
        return ok ? 0 : 1;
    }
    fprintf(stderr, "usage: see the head of tests/test_themes.c\n");
    return 2;
}

/* test_screens - core/screens.c's answers as JSON, for tests/test_screens.py
 * to hold against tools/editor/screens.py (EZ2EDIT-ROADMAP.md step 7a).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 *   test_screens list  SCREENS                              the screens
 *   test_screens roles SCREENS THEME                        every screen's roles
 *   test_screens save  SCREENS THEME NAME SECTION KEY VALUE [SECTION KEY VALUE...]
 *                                                           (VALUE "-" removes)
 *   test_screens reset SCREENS THEME NAME SECTION
 *   test_screens argv  PLAY EXE ROOT THEME NAME shot|launch BMP DRAWS WIDE
 *   test_screens boxes SCREENS THEME NAME DRAWS BASE...
 */
#include "../tools/ez2edit/core/screens.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void jstr(const char *s)
{
    putchar('"');
    for (; *s; s++) {
        if (*s == '"' || *s == '\\')
            putchar('\\');
        putchar(*s);
    }
    putchar('"');
}

static void list_json(const char *csv)
{
    const char *p = csv;
    int first = 1;
    putchar('[');
    while (*p) {
        const char *e = strstr(p, ", ");
        const char *c = strchr(p, ',');
        size_t n;
        char buf[256];
        (void)c;
        n = e ? (size_t)(e - p) : strlen(p);
        snprintf(buf, sizeof buf, "%.*s", (int)n, p);
        if (!first) putchar(',');
        jstr(buf);
        first = 0;
        p += n + (e ? 2 : 0);
    }
    putchar(']');
}

static void keys_json(const char *csv)
{
    const char *p = csv;
    int first = 1;
    putchar('[');
    while (*p) {
        const char *c = strchr(p, ',');
        size_t n = c ? (size_t)(c - p) : strlen(p);
        char buf[256];
        snprintf(buf, sizeof buf, "%.*s", (int)n, p);
        if (!first) putchar(',');
        jstr(buf);
        first = 0;
        p += n + (c ? 1 : 0);
    }
    putchar(']');
}

int main(int argc, char **argv)
{
    if (argc >= 3 && !strcmp(argv[1], "list")) {
        ez2_screen_entry e[64];
        int n = ez2_screen_list(argv[2], e, 64), i;
        putchar('[');
        for (i = 0; i < n; i++) {
            printf("%s{\"name\":", i ? "," : "");
            jstr(e[i].name);
            printf(",\"manifest\":");
            jstr(e[i].manifest);
            printf(",\"label\":");
            jstr(e[i].label);
            putchar('}');
        }
        printf("]\n");
        return 0;
    }
    if (argc >= 4 && !strcmp(argv[1], "roles")) {
        ez2_screen_entry e[64];
        int n = ez2_screen_list(argv[2], e, 64), i, k;
        putchar('[');
        for (i = 0; i < n; i++) {
            ez2_screen_info info;
            if (!ez2_screen_roles(argv[2], argv[3], e[i].name, &info))
                continue;
            printf("%s{\"name\":", i ? "," : "");
            jstr(info.name);
            printf(",\"manifest\":");
            jstr(info.manifest);
            printf(",\"phases\":%s,\"theme_has\":%s,\"unknown_theme_sections\":", info.phases ? "true" : "false",
                   info.theme_has ? "true" : "false");
            list_json(info.unknown);
            printf(",\"roles\":[");
            for (k = 0; k < info.nroles; k++) {
                const ez2_screen_role *r = &info.roles[k];
                printf("%s{\"section\":", k ? "," : "");
                jstr(r->section);
                printf(",\"kind\":"); jstr(r->kind);
                printf(",\"role\":"); jstr(r->role);
                printf(",\"path\":"); jstr(r->path);
                printf(",\"default_path\":"); jstr(r->default_path);
                printf(",\"inherited\":%s,\"pattern\":%s,\"x\":%.6g,\"y\":%.6g,\"has_xy\":%s,\"anchor\":",
                       r->inherited ? "true" : "false", r->pattern ? "true" : "false", r->x, r->y,
                       r->has_xy ? "true" : "false");
                jstr(r->anchor);
                printf(",\"default_x\":");
                if (r->has_default_x) jstr(r->default_x); else printf("null");
                printf(",\"default_y\":");
                if (r->has_default_y) jstr(r->default_y); else printf("null");
                printf(",\"theme_keys\":");
                keys_json(r->theme_keys);
                printf(",\"absolute\":%s,\"movable\":%s}", r->absolute ? "true" : "false",
                       r->movable ? "true" : "false");
            }
            printf("]}");
            ez2_screen_info_free(&info);
        }
        printf("]\n");
        return 0;
    }
    if (argc >= 8 && !strcmp(argv[1], "save")) {
        ez2_screen_change ch[32];
        int n = 0, i;
        char err[600];
        for (i = 5; i + 2 < argc && n < 32; i += 3, n++) {
            ch[n].section = argv[i];
            ch[n].key = argv[i + 1];
            ch[n].value = strcmp(argv[i + 2], "-") ? argv[i + 2] : 0;
        }
        if (!ez2_screen_save(argv[2], argv[3], argv[4], ch, n, err, sizeof err)) {
            printf("error: %s\n", err);
            return 1;
        }
        printf("ok\n");
        return 0;
    }
    if (argc >= 6 && !strcmp(argv[1], "reset")) {
        return ez2_screen_reset(argv[2], argv[3], argv[4], argv[5]) ? 0 : 1;
    }
    if (argc >= 11 && !strcmp(argv[1], "argv")) {
        const char *av[64];
        char buf[2048];
        int n = ez2_screen_argv(argv[2], argv[3], argv[4], argv[5], argv[6], !strcmp(argv[7], "launch"),
                                argv[8], argv[9], atoi(argv[10]), av, 64, buf, sizeof buf), i;
        putchar('[');
        for (i = 0; i < n; i++) {
            if (i) putchar(',');
            jstr(av[i]);
        }
        printf("]\n");
        return 0;
    }
    if (argc >= 6 && !strcmp(argv[1], "boxes")) {
        ez2_screen_info info;
        ez2_screen_box *b;
        int n, i, j, k;
        if (!ez2_screen_roles(argv[2], argv[3], argv[4], &info))
            return 1;
        n = ez2_screen_boxes(&info, argv[5], (const char *const *)argv + 6, argc - 6, &b);
        putchar('{');
        for (i = 0; i < n; i++) {
            printf("%s", i ? "," : "");
            jstr(b[i].section);
            printf(":{\"anchor\":[%d,%d],\"quads\":[", b[i].anchor[0], b[i].anchor[1]);
            for (j = 0; j < b[i].nquads; j++) {
                printf("%s[", j ? "," : "");
                for (k = 0; k < 8; k++)
                    printf("%s%.1f", k ? "," : "", b[i].quads[j][k]);
                putchar(']');
            }
            printf("]}");
        }
        printf("}\n");
        ez2_screen_boxes_free(b, n);
        ez2_screen_info_free(&info);
        return 0;
    }
    fprintf(stderr, "usage: see the head of tests/test_screens.c\n");
    return 2;
}

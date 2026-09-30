/* test_plates - core/plates.c's answers as JSON / PNG, for tests/
 * test_plates.py to hold against tools/editor/text.py and ez2asset plate
 * (EZ2EDIT-ROADMAP.md step 8).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 *   test_plates list   TEXT
 *   test_plates get    TEXT THEME REL
 *   test_plates save   TEXT THEME REL [LINE...]      no LINE: reset the plate
 *   test_plates render TEXT LANG OVERLAY REL BASE SCALE OUT.png   ("-" for none)
 *   test_plates word   TEXT LANG KEY
 */
#include "../tools/ez2edit/core/plates.h"
#include "../ez2/abm.h"
#include "../ez2/ttf.h"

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

static void line_json(const ez2_plate_line *l, int themed)
{
    printf("{\"key\":");
    if (l->is_lit) printf("null"); else jstr(l->key);
    printf(",\"lit\":");
    if (l->is_lit) jstr(l->lit); else printf("null");
    printf(",\"x\":%.10g,\"baseline\":%.10g,\"cap\":%.10g,\"face\":", l->x, l->baseline, l->cap);
    jstr(l->face);
    printf(",\"oblique\":%s,\"colour\":", l->oblique ? "true" : "false");
    jstr(l->colour);
    printf(",\"halo\":");
    if (l->halo[0]) jstr(l->halo); else printf("null");
    printf(",\"align\":");
    jstr(l->align);
    printf(",\"max_width\":%d", l->max_width);
    if (themed >= 0)
        printf(",\"themed\":%s", themed ? "true" : "false");
    putchar('}');
}

static void plate_json(const ez2_plate *p, int themed)
{
    int i;
    printf("{\"section\":");
    jstr(p->section);
    printf(",\"size\":");
    if (p->has_size) jstr(p->size); else printf("null");
    printf(",\"mask\":");
    if (p->has_mask) jstr(p->mask); else printf("null");
    printf(",\"base\":");
    if (p->has_base) jstr(p->base); else printf("null");
    printf(",\"lines\":[");
    for (i = 0; i < p->nlines; i++) {
        if (i) putchar(',');
        line_json(&p->lines[i], themed ? p->lines[i].themed : -1);
    }
    printf("]}");
}

int main(int argc, char **argv)
{
    if (argc >= 3 && !strcmp(argv[1], "list")) {
        ez2_plate *p;
        int n = ez2_plates_list(argv[2], &p), i;
        putchar('[');
        for (i = 0; i < n; i++) {
            if (i) putchar(',');
            plate_json(&p[i], 0);
        }
        printf("]\n");
        ez2_plates_free(p, n);
        return 0;
    }
    if (argc >= 5 && !strcmp(argv[1], "get")) {
        ez2_plate d, e;
        int has;
        if (!ez2_plate_get(argv[2], argv[3], argv[4], &d, &e, &has)) {
            printf("null\n");
            return 0;
        }
        printf("{\"default\":");
        plate_json(&d, 0);
        printf(",\"effective\":");
        plate_json(&e, 1);
        printf(",\"theme_has\":%s}\n", has ? "true" : "false");
        ez2_plate_free(&d);
        ez2_plate_free(&e);
        return 0;
    }
    if (argc >= 5 && !strcmp(argv[1], "save")) {
        int n = argc - 5, i;
        ez2_plate_line *l = (ez2_plate_line *)calloc((size_t)(n ? n : 1), sizeof *l);
        char err[600];
        for (i = 0; i < n; i++)
            if (!ez2_plate_parse_line(argv[5 + i], &l[i])) {
                printf("error: unparsed %s\n", argv[5 + i]);
                return 1;
            }
        if (!ez2_plate_save(argv[2], argv[3], argv[4], l, n ? n : -1, err, sizeof err)) {
            printf("error: %s\n", err);
            return 1;
        }
        printf("ok\n");
        return 0;
    }
    if (argc >= 9 && !strcmp(argv[1], "render")) {
        char err[600], dir[1024], *slash;
        int w = 0, h = 0;
        unsigned char *px;
        ez2_image img;
        snprintf(dir, sizeof dir, "%s", argv[0]);
        if ((slash = strrchr(dir, '/')) != 0) { *slash = 0; ez2_ttf_set_dir(dir); }
        px = ez2_plate_render(argv[2], strcmp(argv[3], "-") ? argv[3] : 0, strcmp(argv[4], "-") ? argv[4] : 0,
                              argv[5], strcmp(argv[6], "-") ? argv[6] : 0, atoi(argv[7]), &w, &h, err, sizeof err);
        if (!px) {
            printf("error: %s\n", err);
            return 1;
        }
        memset(&img, 0, sizeof img);
        img.width = w; img.height = h; img.rgba = px; img.bpp = 32; img.has_alpha = 1;
        ez2_image_write_png(&img, argv[8]);
        free(px);
        printf("ok %dx%d\n", w, h);
        return 0;
    }
    if (argc >= 5 && !strcmp(argv[1], "word")) {
        printf("%s\n", ez2_plate_word(argv[2], argv[3], argv[4]));
        return 0;
    }
    fprintf(stderr, "usage: see the head of tests/test_plates.c\n");
    return 2;
}

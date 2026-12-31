/* The port's own song-select banks, from a file - see usercats.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "usercats.h"
#include "util.h"
#include "vfs.h"
#include "file.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LEAF "categories.ini"

typedef struct {
    char name[EZ2_USERCAT_NAME];
    char label[EZ2_USERCAT_NAME];
    char art[64];
    int  always;
} Bank;

static Bank g_bank[EZ2_USERCAT_MAX];
static int  g_count;
static char g_root[2048];
static char g_path[2048];

/* THE DEFAULT FILE IS THE OLD HARD-CODED SET, WRITTEN OUT. Everything the
 * three compiled-in banks did is expressed here, so a tree that has never
 * seen this file behaves exactly as it did before it existed: CUSTOM always
 * present (a bmson folder has to have somewhere to land before it is
 * converted), DJM and BM3 only once they hold something. */
static const char kDefault[] =
    "; The port's own song-select banks, drawn after the game's 47.\n"
    "; One [section] per bank, IN THE ORDER THEY APPEAR on the strip.\n"
    ";\n"
    ";   Name = what the tab says      (default: the section name)\n"
    ";   Show = always | nonempty      (default: nonempty - an empty bank\n"
    ";                                  gets no tab)\n"
    ";   Art  = a System\\SongSelect\\Sortimage file to use instead of the\n"
    ";          rendered label\n"
    ";\n"
    "; A folder of songs in the songs folder is a bank of its own name, and is\n"
    "; appended below by itself.\n"
    "; A song joins a bank by name: song.ini's [Song] Category = <section>.\n"
    "; A Category naming a bank that is not here is appended below, so a new\n"
    "; library gets a tab without editing anything first.\n"
    "\n"
    "[CUSTOM]\n"
    "Name = CUSTOM\n"
    "Show = always\n"
    "Art = category_48.bmp\n"
    "\n"
    "[DJM]\n"
    "Name = DJM\n"
    "Art = category_49.bmp\n"
    "\n"
    "[BM3]\n"
    "Name = BM3\n"
    "Art = category_50.bmp\n";

static void add_bank(const char *name)
{
    Bank *b;

    if (g_count >= EZ2_USERCAT_MAX || name == 0 || name[0] == 0)
        return;
    b = &g_bank[g_count++];
    memset(b, 0, sizeof *b);
    snprintf(b->name, sizeof b->name, "%s", name);
    snprintf(b->label, sizeof b->label, "%s", name);
}

static void parse(char *text)
{
    char *line = text;

    g_count = 0;
    while (line && *line) {
        char *nl = strchr(line, '\n');
        char *p, *eq;

        if (nl)
            *nl = 0;
        p = ez2_trim(line);
        if (*p == '[') {
            char *end = strrchr(p, ']');     /* a folder may be "[Label] Pack" */
            if (end) {
                *end = 0;
                add_bank(ez2_trim(p + 1));
            }
        } else if (*p && *p != ';' && *p != '#' && g_count > 0 &&
                   (eq = strchr(p, '=')) != 0) {
            Bank *b = &g_bank[g_count - 1];
            char *key, *val;

            *eq = 0;
            key = ez2_trim(p);
            val = ez2_trim(eq + 1);
            if (ez2_ci_equal(key, "Name"))
                snprintf(b->label, sizeof b->label, "%s", val);
            else if (ez2_ci_equal(key, "Art"))
                snprintf(b->art, sizeof b->art, "%s", val);
            else if (ez2_ci_equal(key, "Show"))
                b->always = ez2_ci_equal(val, "always");
        }
        line = nl ? nl + 1 : 0;
    }
}

/* Append one section. The file is only ever GROWN here - the player's own
 * order, labels and comments are left exactly as they are, because rewriting
 * it wholesale would throw them away every time a new library appeared. */
static void append_section(const Bank *b)
{
    FILE *f;

    if (!g_path[0])
        return;
    f = fopen(g_path, "a");
    if (f == 0)
        return;
    fprintf(f, "\n[%s]\n", b->name);
    if (strcmp(b->label, b->name) != 0)
        fprintf(f, "Name = %s\n", b->label);
    fclose(f);
}

void ez2_usercats_load(const char *root)
{
    unsigned char *text;
    char *buf;
    size_t n = 0;

    g_count = 0;
    g_root[0] = g_path[0] = 0;
    if (root == 0 || root[0] == 0)
        return;
    snprintf(g_root, sizeof g_root, "%s", root);
    if (!ez2_vfs_child(g_root, LEAF, g_path, sizeof g_path))
        snprintf(g_path, sizeof g_path, "%s/%s", g_root, LEAF);

    text = ez2_file_read(g_path, &n);
    if (text == 0) {
        FILE *f = fopen(g_path, "w");

        if (f) {
            fwrite(kDefault, 1, sizeof kDefault - 1, f);
            fclose(f);
        }
        /* parse() writes into its buffer, so the default gets a copy too */
        buf = (char *)malloc(sizeof kDefault);
        if (buf) {
            memcpy(buf, kDefault, sizeof kDefault);
            parse(buf);
            free(buf);
        }
        return;
    }
    buf = (char *)malloc(n + 1);
    if (buf) {
        memcpy(buf, text, n);
        buf[n] = 0;
        parse(buf);
        free(buf);
    }
    free(text);
}

int         ez2_usercats_count(void) { return g_count; }
static int  ok(int i) { return i >= 0 && i < g_count; }
const char *ez2_usercats_name(int i)  { return ok(i) ? g_bank[i].name  : ""; }
const char *ez2_usercats_label(int i) { return ok(i) ? g_bank[i].label : ""; }
const char *ez2_usercats_art(int i)   { return ok(i) ? g_bank[i].art   : ""; }
int         ez2_usercats_always(int i){ return ok(i) ? g_bank[i].always : 0; }
int         ez2_usercats_default(void){ return g_count > 0 ? 0 : -1; }

/* `name` cut to what a bank holds, between two characters, not inside one:
 * a longer name would never match its own section, and be appended each time. */
static void cut_name(char out[EZ2_USERCAT_NAME], const char *name)
{
    size_t n = strlen(name);

    if (n >= EZ2_USERCAT_NAME) {
        n = EZ2_USERCAT_NAME - 1;
        while (n && ((unsigned char)name[n] & 0xc0) == 0x80)
            n--;
    }
    memcpy(out, name, n);
    out[n] = 0;
    ez2_trim(out);
}

static int find_or_add(const char *name, int pack)
{
    static int said;
    char cut[EZ2_USERCAT_NAME];
    int i;

    if (name == 0)
        return -1;
    cut_name(cut, name);
    if (cut[0] == 0)
        return -1;
    for (i = 0; i < g_count; i++)
        if (ez2_ci_equal(g_bank[i].name, cut))
            return i;
    if (!g_root[0])
        return -1;
    if (g_count >= EZ2_USERCAT_MAX) {
        if (!said)
            printf("categories: %d is the most; no room for \"%s\", its songs go in the first\n",
                   EZ2_USERCAT_MAX, cut);
        said = 1;
        return -1;
    }
    add_bank(cut);
    if (pack) {
        char *p = g_bank[g_count - 1].label;

        for (; *p; p++)
            if (*p == '_')
                *p = ' ';
        ez2_trim(g_bank[g_count - 1].label);
        if (!g_bank[g_count - 1].label[0])
            snprintf(g_bank[g_count - 1].label, sizeof g_bank[0].label, "%s", cut);
    }
    append_section(&g_bank[g_count - 1]);
    return g_count - 1;
}

int ez2_usercats_find(const char *name)   { return find_or_add(name, 0); }
int ez2_usercats_pack(const char *folder) { return find_or_add(folder, 1); }

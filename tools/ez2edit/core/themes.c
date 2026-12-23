/* Themes as objects. See themes.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * Ported from tools/editor/themes.py (read_card, write_card, list_themes,
 * counterpart, diff, remove, restore, export_zip, import_zip, new), and
 * the play list written the way the game reads it. */
#include "themes.h"

#include "assets.h"
#include "io.h"
#include "screens.h"
#include "../../../ez2/zip.h"
#include "../../../ez2/cfgdir.h"
#include "../../../ez2/file.h"
#include "../../../ez2/opini.h"
#include "../../../ez2/vfs.h"

#include <SDL3/SDL.h>

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

/* ---- small things ------------------------------------------------------------- */

static int is_dir(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static int is_file(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && !S_ISDIR(st.st_mode);
}

static void strip_slashes(char *p)
{
    size_t l = strlen(p);
    while (l > 1 && (p[l - 1] == '/' || p[l - 1] == '\\'))
        p[--l] = 0;
}

static const char *base_name(const char *p)
{
    const char *a = strrchr(p, '/'), *b = strrchr(p, '\\');
    if (b > a) a = b;
    return a ? a + 1 : p;
}

static void parent_of(const char *p, char *out, size_t n)
{
    char t[2048];
    snprintf(t, sizeof t, "%s", p);
    strip_slashes(t);
    {
        char *a = strrchr(t, '/'), *b = strrchr(t, '\\');
        if (b > a) a = b;
        if (a) *a = 0;
        else snprintf(t, sizeof t, ".");
    }
    snprintf(out, n, "%s", t);
}

static int ends_ci(const char *s, const char *t)
{
    size_t a = strlen(s), b = strlen(t);
    return a >= b && !strcasecmp(s + a - b, t);
}

static int is_backup(const char *p)
{
    size_t l = strlen(p);
    return l > 5 && !strncasecmp(p + l - 5, ".bak", 4) && p[l - 1] >= '1' && p[l - 1] <= '3';
}

/* re.sub(r"[^A-Za-z0-9 _.-]", "_", name).strip(" .") */
static void sanitize(const char *in, char *out, size_t n)
{
    size_t i, o = 0;
    char t[512];
    for (i = 0; in[i] && o + 1 < sizeof t; i++) {
        unsigned char c = (unsigned char)in[i];
        t[o++] = (char)(isalnum(c) && c < 128 ? c : (c == ' ' || c == '_' || c == '.' || c == '-') ? c : '_');
    }
    t[o] = 0;
    {
        char *a = t, *b = t + o;
        while (a < b && (*a == ' ' || *a == '.')) a++;
        while (b > a && (b[-1] == ' ' || b[-1] == '.')) b--;
        snprintf(out, n, "%.*s", (int)(b - a), a);
    }
}

/* a relative path that stays inside its folder */
static int safe_rel(const char *rel)
{
    const char *p = rel;
    if (!rel[0] || rel[0] == '/' || rel[0] == '\\' || (rel[0] && rel[1] == ':'))
        return 0;
    while (*p) {
        const char *e = p;
        while (*e && *e != '/' && *e != '\\') e++;
        if (e - p == 2 && p[0] == '.' && p[1] == '.')
            return 0;
        p = *e ? e + 1 : e;
    }
    return 1;
}

static void rm_tree(const char *p)
{
    DIR *d;
    struct dirent *e;
    if (!is_dir(p)) {
        remove(p);
        return;
    }
    if ((d = opendir(p)) != 0) {
        while ((e = readdir(d)) != 0) {
            char c[2200];
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
                continue;
            snprintf(c, sizeof c, "%s/%s", p, e->d_name);
            rm_tree(c);
        }
        closedir(d);
    }
    SDL_RemovePath(p);                  /* an empty folder, on every platform */
}

static int make_dir(const char *p)
{
    char probe[2200];
    snprintf(probe, sizeof probe, "%s/x", p);
    return ez2_vfs_makedirs(probe);
}

/* ---- INI: common.read_ini (sections in order, a later key wins) ------------------- */

typedef struct { char sec[128]; char k[64]; char v[1024]; } kv_t;

static int read_ini(const char *path, kv_t **out)
{
    size_t len = 0;
    unsigned char *b = ez2_file_read(path, &len);
    char *text, *line, *save = 0, cur[128] = "";
    int n = 0, have_sec = 0;
    *out = 0;
    if (!b)
        return 0;
    text = (char *)malloc(len + 1);
    memcpy(text, b, len);
    text[len] = 0;
    free(b);
    line = text;
    if (!strncmp(line, "\xef\xbb\xbf", 3))
        line += 3;
    for (line = strtok_r(line, "\r\n", &save); line; line = strtok_r(0, "\r\n", &save)) {
        char *c = strchr(line, ';'), *a = line, *e;
        if (c) *c = 0;
        while (*a && isspace((unsigned char)*a)) a++;
        e = a + strlen(a);
        while (e > a && isspace((unsigned char)e[-1])) *--e = 0;
        if (!*a)
            continue;
        if (*a == '[' && strchr(a, ']')) {
            char *z = strchr(a, ']');
            char *s = a + 1;
            *z = 0;
            while (*s && isspace((unsigned char)*s)) s++;
            e = s + strlen(s);
            while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
            snprintf(cur, sizeof cur, "%s", s);
            have_sec = 1;
        } else if (strchr(a, '=') && have_sec) {
            char *eq = strchr(a, '='), *k = a, *v = eq + 1;
            int i;
            *eq = 0;
            e = k + strlen(k);
            while (e > k && isspace((unsigned char)e[-1])) *--e = 0;
            while (*v && isspace((unsigned char)*v)) v++;
            for (i = 0; i < n; i++)
                if (!strcmp((*out)[i].sec, cur) && !strcmp((*out)[i].k, k))
                    break;
            if (i == n) {
                *out = (kv_t *)realloc(*out, (size_t)(n + 1) * sizeof **out);
                n++;
            }
            snprintf((*out)[i].sec, sizeof (*out)[i].sec, "%s", cur);
            snprintf((*out)[i].k, sizeof (*out)[i].k, "%s", k);
            snprintf((*out)[i].v, sizeof (*out)[i].v, "%s", v);
        }
    }
    free(text);
    return n;
}

/* ---- the folder and the cards -------------------------------------------------------- */

void ez2_themes_dir(const char *theme, char *out, size_t n)
{
    char parent[2048];
    parent_of(theme, parent, sizeof parent);
    if (!strcasecmp(base_name(parent), "themes") || !ez2_cfgdir()) {
        snprintf(out, n, "%s", parent);
        return;
    }
    snprintf(out, n, "%s/themes", ez2_cfgdir());
}

static const char *const CARD_KEYS[] = { "Name", "Version", "Author", "Description", "GameVersion" };

static char *card_field(ez2_theme_card *c, int i)
{
    switch (i) {
    case 0: return c->name;
    case 1: return c->version;
    case 2: return c->author;
    case 3: return c->description;
    default: return c->game_version;
    }
}

static size_t card_size(int i)
{
    ez2_theme_card c;
    switch (i) {
    case 0: return sizeof c.name;
    case 1: return sizeof c.version;
    case 2: return sizeof c.author;
    case 3: return sizeof c.description;
    default: return sizeof c.game_version;
    }
}

void ez2_theme_read_card(const char *dir, ez2_theme_card *card)
{
    static const char *const leaves[] = { "theme.ini", "mod.ini" };
    int l, i, k;
    memset(card, 0, sizeof *card);
    for (l = 0; l < 2; l++) {
        char p[2200];
        kv_t *kv;
        int n;
        snprintf(p, sizeof p, "%s/%s", dir, leaves[l]);
        if (!is_file(p))
            continue;
        n = read_ini(p, &kv);
        for (i = 0; i < n; i++)
            if (!strcasecmp(kv[i].sec, "theme") || !strcasecmp(kv[i].sec, "mod"))
                for (k = 0; k < 5; k++)
                    if (!strcmp(kv[i].k, CARD_KEYS[k]))
                        snprintf(card_field(card, k), card_size(k), "%s", kv[i].v);
        free(kv);
        break;
    }
    if (!card->name[0]) {
        char t[1024];
        snprintf(t, sizeof t, "%s", dir);
        strip_slashes(t);
        snprintf(card->name, sizeof card->name, "%s", base_name(t));
    }
}

int ez2_theme_write_card(const char *dir, const ez2_theme_card *card)
{
    char p[2200], sec[128] = "Theme", vals[5][600];
    kv_t *kv;
    int n, i, k;
    ez2_ini_update u[5];
    static const char *const header[] = {
        "; a theme's card (ez2/theme.h); GameVersion must match the data's or the port refuses it", 0 };
    snprintf(p, sizeof p, "%s/theme.ini", dir);
    n = read_ini(p, &kv);
    for (i = 0; i < n; i++)
        if (!strcasecmp(kv[i].sec, "theme") || !strcasecmp(kv[i].sec, "mod")) {
            snprintf(sec, sizeof sec, "%s", kv[i].sec);
            break;
        }
    free(kv);
    for (k = 0; k < 5; k++) {
        const char *v = card_field((ez2_theme_card *)card, k);
        char *o = vals[k], *a, *e;
        size_t j;
        snprintf(o, sizeof vals[k], "%s", v);
        for (j = 0; o[j]; j++)
            if (o[j] == '\n') o[j] = ' ';
        a = o;
        while (*a && isspace((unsigned char)*a)) a++;
        e = a + strlen(a);
        while (e > a && isspace((unsigned char)e[-1])) *--e = 0;
        memmove(o, a, strlen(a) + 1);
        u[k].section = sec;
        u[k].key = CARD_KEYS[k];
        u[k].value = o[0] ? o : 0;
        u[k].remove_section = 0;
    }
    return ez2_ini_merge(p, u, 5, is_file(p) ? 0 : header);
}

int ez2_theme_data_version(const char *root, const char *exe)
{
    char vpath[2048];
    if (!root || !root[0] || !ez2_vfs_resolve(root, "system\\title\\common\\version.ini", vpath, sizeof vpath))
        return 0;
    return ez2_ini_int_at(vpath, exe, "GameVersion", 0);
}

/* ---- the play list ---------------------------------------------------------------------- */

static void settings_path(const char *theme, char *out, size_t n)
{
    char td[2048], parent[2048];
    ez2_themes_dir(theme, td, sizeof td);
    parent_of(td, parent, sizeof parent);
    snprintf(out, n, "%s/settings.ini", parent);
}

/* what the game reads (ez2/portcfg.c): the last Themes line, cut at ';',
 * split on ',' and ';' */
int ez2_theme_playlist(const char *theme, char (*out)[256], int max)
{
    char p[2200], line[1024], val[1024] = "";
    FILE *f;
    int n = 0;
    settings_path(theme, p, sizeof p);
    if (!(f = fopen(p, "rb")))
        return 0;
    while (fgets(line, sizeof line, f)) {
        char *c = strchr(line, ';'), *a = line, *eq, *k;
        if (c) *c = 0;
        while (*a && isspace((unsigned char)*a)) a++;
        if (!(eq = strchr(a, '=')))
            continue;
        *eq = 0;
        k = a;
        {
            char *e = k + strlen(k);
            while (e > k && isspace((unsigned char)e[-1])) *--e = 0;
        }
        if (!strcasecmp(k, "Themes"))
            snprintf(val, sizeof val, "%s", eq + 1);
    }
    fclose(f);
    {
        char *save = 0, *t;
        for (t = strtok_r(val, ",;\r\n", &save); t && n < max; t = strtok_r(0, ",;\r\n", &save)) {
            char *e;
            while (*t && isspace((unsigned char)*t)) t++;
            e = t + strlen(t);
            while (e > t && isspace((unsigned char)e[-1])) *--e = 0;
            if (*t)
                snprintf(out[n++], sizeof *out, "%s", t);
        }
    }
    return n;
}

int ez2_theme_set_playlist(const char *theme, const char *const *folders, int n, char *err, size_t errn)
{
    char p[2200], tmp[2300], line[2048], *text = 0;
    size_t len = 0, o = 0, cap = 0;
    int i, done = 0, ok;
    FILE *f;
    char setting[2048];

    for (i = 0; i < n; i++)
        if (!folders[i][0] || strchr(folders[i], ',') || strchr(folders[i], ';') || strchr(folders[i], '/') ||
            strchr(folders[i], '\\')) {
            snprintf(err, errn, "'%s' cannot be named in a play list", folders[i]);
            return 0;
        }
    o = (size_t)snprintf(setting, sizeof setting, "Themes      = ");
    for (i = 0; i < n; i++)
        o += (size_t)snprintf(setting + o, sizeof setting - o, "%s%s", i ? "," : "", folders[i]);
    settings_path(theme, p, sizeof p);
    /* every other line kept; the first Themes line replaced, a later one
     * (which the game would read instead) dropped */
    o = 0;
    if ((f = fopen(p, "rb")) != 0) {
        while (fgets(line, sizeof line, f)) {
            const char *a = line;
            char k[64];
            size_t kl = 0, l;
            while (*a && isspace((unsigned char)*a)) a++;
            while (a[kl] && (isalnum((unsigned char)a[kl]) || a[kl] == '_') && kl + 1 < sizeof k) kl++;
            snprintf(k, sizeof k, "%.*s", (int)kl, a);
            a += kl;
            while (*a == ' ' || *a == '\t') a++;
            if (!strcasecmp(k, "Themes") && *a == '=') {
                if (done)
                    continue;
                snprintf(line, sizeof line, "%s\n", setting);
                done = 1;
            }
            l = strlen(line);
            if (o + l + 1 > cap) {
                cap = (o + l + 1) * 2;
                text = (char *)realloc(text, cap);
            }
            memcpy(text + o, line, l);
            o += l;
        }
        fclose(f);
    }
    if (!done) {
        size_t l = strlen(setting);
        if (o + l + 3 > cap) {
            cap = o + l + 3;
            text = (char *)realloc(text, cap);
        }
        if (o && text[o - 1] != '\n')
            text[o++] = '\n';
        memcpy(text + o, setting, l);
        o += l;
        text[o++] = '\n';
    }
    len = o;
    ez2_vfs_makedirs(p);
    snprintf(tmp, sizeof tmp, "%s.tmp", p);
    f = fopen(tmp, "wb");
    ok = f && fwrite(text ? text : "", 1, len, f) == len;
    if (f)
        ok = fclose(f) == 0 && ok;
    if (ok) {
        remove(p);
        ok = rename(tmp, p) == 0;
    }
    free(text);
    if (!ok)
        snprintf(err, errn, "cannot write %s", p);
    return ok;
}

/* ---- the list ------------------------------------------------------------------------- */

static int cmp_ci(const void *a, const void *b) { return strcasecmp(*(char *const *)a, *(char *const *)b); }

int ez2_themes_list(const char *theme, ez2_theme_row **out)
{
    char td[2048], playing[64][256], cur[2048];
    int np = ez2_theme_playlist(theme, playing, 64), n = 0, i, k, any = 0;
    char **names = 0;
    int nn = 0;
    DIR *d;
    struct dirent *e;

    ez2_themes_dir(theme, td, sizeof td);
    snprintf(cur, sizeof cur, "%s", theme);
    strip_slashes(cur);
    *out = 0;
    if ((d = opendir(td)) != 0) {
        while ((e = readdir(d)) != 0) {
            char p[2200];
            if (e->d_name[0] == '.')
                continue;
            snprintf(p, sizeof p, "%s/%s", td, e->d_name);
            if (!is_dir(p))
                continue;
            names = (char **)realloc(names, (size_t)(nn + 1) * sizeof *names);
            names[nn] = (char *)malloc(strlen(e->d_name) + 1);
            strcpy(names[nn++], e->d_name);
        }
        closedir(d);
    }
    qsort(names, (size_t)nn, sizeof *names, cmp_ci);
    *out = (ez2_theme_row *)calloc((size_t)nn + 1, sizeof **out);
    for (i = 0; i < nn; i++) {
        ez2_theme_row *r = &(*out)[n++];
        snprintf(r->dir, sizeof r->dir, "%s/%s", td, names[i]);
        snprintf(r->folder, sizeof r->folder, "%s", names[i]);
        ez2_theme_read_card(r->dir, &r->card);
        r->current = !strcmp(r->dir, cur);
        any |= r->current;
        for (k = 0; k < np; k++)
            if (!strcmp(playing[k], names[i]))
                r->playing = k + 1;
        free(names[i]);
    }
    free(names);
    if (!any) {
        memmove(&(*out)[1], &(*out)[0], (size_t)n * sizeof **out);
        memset(&(*out)[0], 0, sizeof **out);
        snprintf((*out)[0].dir, sizeof (*out)[0].dir, "%s", cur);
        snprintf((*out)[0].folder, sizeof (*out)[0].folder, "%s", base_name(cur));
        ez2_theme_read_card(cur, &(*out)[0].card);
        (*out)[0].current = 1;
        n++;
    }
    return n;
}

/* ---- what it changes: themes.py counterpart / diff -------------------------------------- */

static void counterpart(const char *root, const char *screens_dir, const char *rel,
                        char *kind, size_t kn, char *stands, size_t sn, int *has)
{
    char low[1024], first[256];
    size_t i;
    const char *slash;
    *has = 0;
    snprintf(low, sizeof low, "%s", rel);
    for (i = 0; low[i]; i++) low[i] = (char)tolower((unsigned char)low[i]);
    slash = strchr(low, '/');
    snprintf(first, sizeof first, "%.*s", slash ? (int)(slash - low) : (int)strlen(low), low);
    if (!strcmp(first, "screens") && ends_ci(low, ".ini")) {
        char p[2200];
        snprintf(kind, kn, "manifest");
        snprintf(p, sizeof p, "%s/%s", screens_dir, base_name(rel));
        if (is_file(p)) {
            snprintf(stands, sn, "screens/%s", base_name(rel));
            *has = 1;
        }
        return;
    }
    if (!strcmp(low, "text/manifest.ini") || (!strcmp(first, "text") && !strcmp(base_name(low), "manifest.ini"))) {
        snprintf(kind, kn, "text styles");
        snprintf(stands, sn, "text/manifest.ini");
        *has = 1;
        return;
    }
    if (!strcmp(first, "text") && (ends_ci(low, ".ttf") || ends_ci(low, ".otf") || ends_ci(low, ".ttc"))) {
        snprintf(kind, kn, "font");
        snprintf(stands, sn, "(a face text/manifest.ini may name)");
        *has = 1;
        return;
    }
    /* EZ2SKIN scenes (SCENE-RENDERER.md): a project a screen's
     * [scene.background] names, and the files a scene brings with it in
     * the theme's scenes/ folder - the theme's own, standing for nothing
     * of the game's, and not orphans */
    if (ends_ci(low, ".ez2.json") || ends_ci(low, ".ez2pack")) {
        snprintf(kind, kn, "ez2skin scene");
        snprintf(stands, sn, "(a screen's [scene.background] may name)");
        *has = 1;
        return;
    }
    if (!strcmp(first, "scenes") && !is_backup(low)) {
        snprintf(kind, kn, "ez2skin asset");
        snprintf(stands, sn, "(a scene's own file)");
        *has = 1;
        return;
    }
    if (!strcmp(low, "theme.ini") || !strcmp(low, "mod.ini")) {
        snprintf(kind, kn, "card");
        snprintf(stands, sn, "-");
        *has = 1;
        return;
    }
    if (is_backup(low)) {
        snprintf(kind, kn, "backup");
        snprintf(stands, sn, "%.*s", (int)(strrchr(rel, '.') - rel), rel);   /* rel[:rel.rfind(".bak")] */
        *has = 1;
        return;
    }
    {
        char base[1024], ext[32] = "", cands[4][1100], g[2200];
        const char *dot = strrchr(rel, '.');
        int nc = 0, c;
        if (dot && dot > base_name(rel) && !strchr(dot, '/')) {
            snprintf(base, sizeof base, "%.*s", (int)(dot - rel), rel);
            snprintf(ext, sizeof ext, "%s", dot);
            for (i = 0; ext[i]; i++) ext[i] = (char)tolower((unsigned char)ext[i]);
        } else {
            snprintf(base, sizeof base, "%s", rel);
        }
        if (!strcmp(ext, ".json")) {
            snprintf(cands[nc++], sizeof cands[0], "%s", base);
        } else {
            static const struct { const char *e, *alt[2]; } sp[] = {
                { ".dds", { ".abm", ".bmp" } }, { ".abm", { ".bmp", 0 } }, { ".bmp", { ".abm", 0 } },
                { ".mp4", { ".spv", 0 } }, { ".wav", { ".ssf", 0 } }, { ".ssf", { ".wav", 0 } } };
            snprintf(cands[nc++], sizeof cands[0], "%s", rel);
            for (i = 0; i < sizeof sp / sizeof *sp; i++)
                if (!strcmp(ext, sp[i].e)) {
                    int a;
                    for (a = 0; a < 2 && sp[i].alt[a]; a++)
                        snprintf(cands[nc++], sizeof cands[0], "%s%s", base, sp[i].alt[a]);
                }
        }
        for (c = 0; c < nc; c++) {
            if (ez2_asset_resolve(root, cands[c], g, sizeof g) && strlen(g) > strlen(root)) {
                const char *cd = strrchr(cands[c], '.');
                char e[32] = "";
                const char *k = "file";
                if (cd && cd > base_name(cands[c])) {
                    snprintf(e, sizeof e, "%s", cd);
                    for (i = 0; e[i]; i++) e[i] = (char)tolower((unsigned char)e[i]);
                }
                if (!strcmp(e, ".str")) k = "clip";
                else if (!strcmp(e, ".scr")) k = "scene";
                else if (!strcmp(e, ".abm") || !strcmp(e, ".bmp")) k = "texture";
                else if (!strcmp(e, ".spv")) k = "movie";
                else if (!strcmp(e, ".ssf") || !strcmp(e, ".wav")) k = "sound";
                snprintf(kind, kn, "%s%s", k, !strcmp(ext, ".json") ? " (edited)" : !strcmp(ext, ".dds") ? " (2x)" : "");
                {
                    size_t rl = strlen(root);
                    while (rl && (root[rl - 1] == '/' || root[rl - 1] == '\\')) rl--;
                    snprintf(stands, sn, "%s", g + rl + 1);
                }
                *has = 1;
                return;
            }
        }
    }
    snprintf(kind, kn, "orphan");
}

typedef struct { ez2_theme_file *f; int n; long long total; int orphans; } diff_t;

static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static void walk(diff_t *d, const char *theme, const char *rel, const char *root, const char *screens_dir)
{
    char dir[2200];
    DIR *dd;
    struct dirent *e;
    char **files = 0, **dirs = 0;
    int nf = 0, ndir = 0, i;
    snprintf(dir, sizeof dir, "%s%s%s", theme, rel[0] ? "/" : "", rel);
    if (!(dd = opendir(dir)))
        return;
    while ((e = readdir(dd)) != 0) {
        char p[2400];
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        if (is_dir(p)) {
            dirs = (char **)realloc(dirs, (size_t)(ndir + 1) * sizeof *dirs);
            dirs[ndir] = (char *)malloc(strlen(e->d_name) + 1);
            strcpy(dirs[ndir++], e->d_name);
        } else {
            files = (char **)realloc(files, (size_t)(nf + 1) * sizeof *files);
            files[nf] = (char *)malloc(strlen(e->d_name) + 1);
            strcpy(files[nf++], e->d_name);
        }
    }
    closedir(dd);
    qsort(files, (size_t)nf, sizeof *files, cmp_str);
    qsort(dirs, (size_t)ndir, sizeof *dirs, cmp_str);
    for (i = 0; i < nf; i++) {
        char p[2400];
        struct stat st;
        ez2_theme_file *f;
        if (ends_ci(files[i], ".tmp") && !strcmp(files[i] + strlen(files[i]) - 4, ".tmp")) {
            free(files[i]);
            continue;
        }
        d->f = (ez2_theme_file *)realloc(d->f, (size_t)(d->n + 1) * sizeof *d->f);
        f = &d->f[d->n++];
        memset(f, 0, sizeof *f);
        snprintf(f->path, sizeof f->path, "%s%s%s", rel, rel[0] ? "/" : "", files[i]);
        snprintf(p, sizeof p, "%s/%s", dir, files[i]);
        if (stat(p, &st) == 0)
            f->size = (long long)st.st_size;
        d->total += f->size;
        counterpart(root, screens_dir, f->path, f->kind, sizeof f->kind, f->stands_for, sizeof f->stands_for,
                    &f->has_for);
        d->orphans += !strcmp(f->kind, "orphan");
        free(files[i]);
    }
    for (i = 0; i < ndir; i++) {
        char r[2200];
        snprintf(r, sizeof r, "%s%s%s", rel, rel[0] ? "/" : "", dirs[i]);
        walk(d, theme, r, root, screens_dir);
        free(dirs[i]);
    }
    free(files);
    free(dirs);
}

int ez2_theme_diff(const char *theme, const char *root, const char *screens_dir,
                   ez2_theme_file **out, long long *total, int *orphans)
{
    diff_t d;
    memset(&d, 0, sizeof d);
    walk(&d, theme, "", root, screens_dir);
    *out = d.f;
    if (total) *total = d.total;
    if (orphans) *orphans = d.orphans;
    return d.n;
}

int ez2_theme_remove(const char *theme, const char *rel, char *err, size_t errn)
{
    char p[2200], d[2200], top[2200];
    int b;
    snprintf(p, sizeof p, "%s/%s", theme, rel);
    if (!safe_rel(rel) || !is_file(p) || !strcasecmp(rel, "theme.ini") || !strcasecmp(rel, "mod.ini")) {
        snprintf(err, errn, "not a removable theme file: %s", rel);
        return 0;
    }
    remove(p);
    for (b = 1; b <= 3; b++) {
        char k[2300];
        snprintf(k, sizeof k, "%s.bak%d", p, b);
        remove(k);
    }
    /* the folders it leaves empty */
    snprintf(top, sizeof top, "%s", theme);
    strip_slashes(top);
    parent_of(p, d, sizeof d);
    while (strcmp(d, top) && strlen(d) > strlen(top) && is_dir(d)) {
        DIR *dd = opendir(d);
        struct dirent *e;
        int empty = 1;
        while (dd && (e = readdir(dd)) != 0)
            if (strcmp(e->d_name, ".") && strcmp(e->d_name, ".."))
                empty = 0;
        if (dd) closedir(dd);
        if (!empty)
            break;
        rm_tree(d);
        {
            char up[2200];
            parent_of(d, up, sizeof up);
            snprintf(d, sizeof d, "%s", up);
        }
    }
    return 1;
}

int ez2_theme_restore(const char *theme, const char *rel, char *err, size_t errn)
{
    char src[2200], dst[2200];
    size_t n = 0;
    unsigned char *data;
    FILE *f;
    int ok;
    snprintf(src, sizeof src, "%s/%s", theme, rel);
    if (!safe_rel(rel) || !is_file(src) || !is_backup(rel)) {
        snprintf(err, errn, "not a backup of this theme: %s", rel);
        return 0;
    }
    snprintf(dst, sizeof dst, "%.*s", (int)(strrchr(src, '.') - src), src);
    /* READ IT FIRST: the rotation shifts bak1 -> bak2 -> bak3 under it */
    if (!(data = ez2_file_read(src, &n))) {
        snprintf(err, errn, "cannot read %s", rel);
        return 0;
    }
    ez2_vfs_makedirs(dst);
    ez2_io_rotate_backups(dst);                     /* the current one is kept too */
    f = fopen(dst, "wb");
    ok = f && fwrite(data, 1, n, f) == n;
    if (f)
        ok = fclose(f) == 0 && ok;
    free(data);
    if (!ok)
        snprintf(err, errn, "cannot write %s", dst);
    return ok;
}

/* ---- packages ----------------------------------------------------------------------------- */

static int zip_tree(ez2_zip_w *z, const char *top, const char *dir, const char *rel)
{
    char p[2200];
    DIR *d;
    struct dirent *e;
    int n = 0;
    snprintf(p, sizeof p, "%s%s%s", dir, rel[0] ? "/" : "", rel);
    if (!(d = opendir(p)))
        return 0;
    while ((e = readdir(d)) != 0) {
        char full[2400], r[2200], name[2400];
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        snprintf(r, sizeof r, "%s%s%s", rel, rel[0] ? "/" : "", e->d_name);
        snprintf(full, sizeof full, "%s/%s", dir, r);
        if (is_dir(full)) {
            n += zip_tree(z, top, dir, r);
            continue;
        }
        /* the editor's own scratch: a backup is not part of the theme */
        if (!strcmp(e->d_name + (strlen(e->d_name) > 4 ? strlen(e->d_name) - 4 : 0), ".tmp") || is_backup(e->d_name))
            continue;
        snprintf(name, sizeof name, "%s/%s", top, r);
        n += ez2_zip_add_file(z, name, full);
    }
    closedir(d);
    return n;
}

int ez2_theme_export(const char *theme, const char *zip, char *msg, size_t n)
{
    char t[2048];
    ez2_zip_w *z = ez2_zip_create(zip);
    int files;
    if (!z) {
        snprintf(msg, n, "cannot write %s", zip);
        return 0;
    }
    snprintf(t, sizeof t, "%s", theme);
    strip_slashes(t);
    files = zip_tree(z, base_name(t), t, "");
    if (!ez2_zip_close(z)) {
        snprintf(msg, n, "cannot write %s", zip);
        return 0;
    }
    snprintf(msg, n, "%d files exported to %s", files, zip);
    return 1;
}

typedef struct {
    char **names;
    int n;
    char card[256];
    char *card_text;
    /* pass two */
    const char *prefix, *dest;
    int count, bad;
    char err[600];
} imp_t;

static int imp_names(const char *name, const unsigned char *data, size_t n, void *ctx)
{
    imp_t *t = (imp_t *)ctx;
    const char *leaf = base_name(name);
    if (!strncmp(name, "__MACOSX", 8))
        return 1;
    t->names = (char **)realloc(t->names, (size_t)(t->n + 1) * sizeof *t->names);
    t->names[t->n] = (char *)malloc(strlen(name) + 1);
    strcpy(t->names[t->n++], name);
    if (!t->card[0] && (!strcasecmp(leaf, "theme.ini") || !strcasecmp(leaf, "mod.ini"))) {
        snprintf(t->card, sizeof t->card, "%s", name);
        t->card_text = (char *)malloc(n + 1);
        memcpy(t->card_text, data, n);
        t->card_text[n] = 0;
    }
    return 1;
}

static int imp_write(const char *name, const unsigned char *data, size_t n, void *ctx)
{
    imp_t *t = (imp_t *)ctx;
    size_t pl = strlen(t->prefix);
    char p[2400];
    FILE *f;
    if (!strncmp(name, "__MACOSX", 8) || strncmp(name, t->prefix, pl) || !name[pl])
        return 1;
    if (!safe_rel(name + pl)) {
        snprintf(t->err, sizeof t->err, "refused: %s points outside the theme folder", name);
        t->bad = 1;
        return 0;
    }
    snprintf(p, sizeof p, "%s/%s", t->dest, name + pl);
    ez2_vfs_makedirs(p);
    if (!(f = fopen(p, "wb"))) {
        snprintf(t->err, sizeof t->err, "cannot write %s", p);
        t->bad = 1;
        return 0;
    }
    fwrite(data, 1, n, f);
    fclose(f);
    t->count++;
    return 1;
}

int ez2_theme_import(const char *theme, const char *zip, int replace, char *out_dir, size_t on,
                     char *msg, size_t n)
{
    imp_t t;
    char err[600], prefix[1024], folder[256], td[2048], dest[2400], tmp[2500], cur[2048];
    int i;

    memset(&t, 0, sizeof t);
    if (ez2_zip_each(zip, imp_names, &t, err, sizeof err) < 0) {
        snprintf(msg, n, "%s", err);
        return 0;
    }
    if (!t.card[0]) {
        snprintf(msg, n, "no theme.ini in the zip - is it a theme?");
        goto fail;
    }
    snprintf(prefix, sizeof prefix, "%.*s", (int)(base_name(t.card) - t.card), t.card);
    /* the zip's own top folder, else the card's name, else the zip's */
    {
        char p2[1024], name[256] = "";
        size_t l;
        snprintf(p2, sizeof p2, "%s", prefix);
        l = strlen(p2);
        while (l && p2[l - 1] == '/') p2[--l] = 0;
        if (p2[0]) {
            snprintf(name, sizeof name, "%s", base_name(p2));
        } else {
            char path[2400], *line, *save = 0, *sec = 0;
            snprintf(path, sizeof path, "%s", "");
            for (line = strtok_r(t.card_text, "\r\n", &save); line; line = strtok_r(0, "\r\n", &save)) {
                char *c = strchr(line, ';'), *a = line;
                if (c) *c = 0;
                while (*a && isspace((unsigned char)*a)) a++;
                if (*a == '[') {
                    sec = a;
                    continue;
                }
                if (sec && (!strncasecmp(sec, "[theme]", 7) || !strncasecmp(sec, "[mod]", 5)) &&
                    !strncmp(a, "Name", 4)) {
                    char *eq = strchr(a, '='), *e;
                    if (eq && (a[4] == '=' || isspace((unsigned char)a[4]))) {
                        eq++;
                        while (*eq && isspace((unsigned char)*eq)) eq++;
                        e = eq + strlen(eq);
                        while (e > eq && isspace((unsigned char)e[-1])) *--e = 0;
                        snprintf(name, sizeof name, "%s", eq);
                    }
                }
            }
            if (!name[0]) {
                const char *zb = base_name(zip), *dot = strrchr(zb, '.');
                snprintf(name, sizeof name, "%.*s", dot ? (int)(dot - zb) : (int)strlen(zb), zb);
            }
        }
        sanitize(name, folder, sizeof folder);
        if (!folder[0])
            snprintf(folder, sizeof folder, "imported");
    }
    ez2_themes_dir(theme, td, sizeof td);
    {
        /* one folder per name in ANY case: Windows would merge the two */
        DIR *d = opendir(td);
        struct dirent *e;
        while (d && (e = readdir(d)) != 0)
            if (!strcasecmp(e->d_name, folder))
                snprintf(folder, sizeof folder, "%s", e->d_name);
        if (d) closedir(d);
    }
    snprintf(dest, sizeof dest, "%s/%s", td, folder);
    snprintf(cur, sizeof cur, "%s", theme);
    strip_slashes(cur);
    if (!strcmp(dest, cur) && replace) {
        snprintf(msg, n, "that is the theme being edited - switch to another before replacing it");
        goto fail;
    }
    if (is_dir(dest) && !replace) {
        snprintf(msg, n, "a theme folder '%s' already exists - import again with replace", folder);
        goto fail;
    }
    snprintf(tmp, sizeof tmp, "%s.importing", dest);
    rm_tree(tmp);
    make_dir(tmp);
    t.prefix = prefix;
    t.dest = tmp;
    if (ez2_zip_each(zip, imp_write, &t, err, sizeof err) < 0 || t.bad) {
        snprintf(msg, n, "%s", t.bad ? t.err : err);
        rm_tree(tmp);
        goto fail;
    }
    if (is_dir(dest))
        rm_tree(dest);
    if (rename(tmp, dest) != 0) {
        snprintf(msg, n, "cannot move the theme into %s", dest);
        rm_tree(tmp);
        goto fail;
    }
    snprintf(out_dir, on, "%s", dest);
    snprintf(msg, n, "%d files imported into %s", t.count, dest);
    for (i = 0; i < t.n; i++) free(t.names[i]);
    free(t.names);
    free(t.card_text);
    return 1;
fail:
    for (i = 0; i < t.n; i++) free(t.names[i]);
    free(t.names);
    free(t.card_text);
    return 0;
}

/* ---- making, naming ------------------------------------------------------------------------------ */

int ez2_theme_new(const char *theme, const char *name, const char *root, const char *exe,
                  char *out_dir, size_t on, char *err, size_t errn)
{
    char folder[256], td[2048], d[2400];
    ez2_theme_card c;
    int gv;
    const char *user = getenv("USER");
    if (!user) user = getenv("USERNAME");
    sanitize(name, folder, sizeof folder);
    if (!folder[0]) {
        snprintf(err, errn, "a theme needs a name");
        return 0;
    }
    ez2_themes_dir(theme, td, sizeof td);
    snprintf(d, sizeof d, "%s/%s", td, folder);
    if (is_dir(d) || is_file(d)) {
        snprintf(err, errn, "%s already exists", d);
        return 0;
    }
    make_dir(d);
    memset(&c, 0, sizeof c);
    snprintf(c.name, sizeof c.name, "%s", folder);
    snprintf(c.version, sizeof c.version, "0.1");
    snprintf(c.author, sizeof c.author, "%s", user ? user : "");
    gv = ez2_theme_data_version(root, exe);
    if (gv)
        snprintf(c.game_version, sizeof c.game_version, "%d", gv);
    if (!ez2_theme_write_card(d, &c)) {
        snprintf(err, errn, "cannot write %s/theme.ini", d);
        return 0;
    }
    snprintf(out_dir, on, "%s", d);
    return 1;
}

int ez2_theme_rename(const char *dir, const char *name, char *out_dir, size_t on, char *err, size_t errn)
{
    char folder[256], parent[2048], d[2400], old[2048], list[64][256];
    const char *ptr[64];
    int np, i;
    DIR *dd;
    struct dirent *e;

    snprintf(old, sizeof old, "%s", dir);
    strip_slashes(old);
    sanitize(name, folder, sizeof folder);
    if (!folder[0]) {
        snprintf(err, errn, "a theme needs a name");
        return 0;
    }
    parent_of(old, parent, sizeof parent);
    snprintf(d, sizeof d, "%s/%s", parent, folder);
    if (!strcmp(d, old)) {
        snprintf(out_dir, on, "%s", d);
        return 1;
    }
    if ((dd = opendir(parent)) != 0) {
        while ((e = readdir(dd)) != 0)
            if (!strcasecmp(e->d_name, folder) && strcasecmp(e->d_name, base_name(old))) {
                closedir(dd);
                snprintf(err, errn, "a theme folder '%s' already exists", e->d_name);
                return 0;
            }
        closedir(dd);
    }
    np = ez2_theme_playlist(old, list, 64);
    if (rename(old, d) != 0) {
        snprintf(err, errn, "cannot rename %s", old);
        return 0;
    }
    /* the play list follows the folder */
    for (i = 0; i < np; i++) {
        if (!strcmp(list[i], base_name(old)))
            snprintf(list[i], sizeof list[i], "%s", folder);
        ptr[i] = list[i];
    }
    if (np)
        ez2_theme_set_playlist(d, ptr, np, err, errn);
    snprintf(out_dir, on, "%s", d);
    return 1;
}

/* Which game and which theme the editor works on. See project.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE. */
#include "project.h"

#include "../../../ez2/cfgdir.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#ifdef _WIN32
#include <direct.h>
#define make_dir(p) _mkdir(p)
#else
#define make_dir(p) mkdir((p), 0755)
#endif

static int is_dir(const char *p)
{
    struct stat st;
    return p && p[0] && stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static void trim(char *s)
{
    size_t n = strlen(s);
    char *a = s;

    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = 0;
    while (*a == ' ' || *a == '\t')
        a++;
    if (a != s)
        memmove(s, a, strlen(a) + 1);
}

/* KEY=VALUE from ~/.config/ez2port.conf - a shell file ez2port.sh (and the
 * retired clipedit.sh) source, so a value may be quoted and a line may say `export`. */
static int conf_value(const char *key, char *out, size_t n)
{
    char path[1024], line[1200];
    const char *xdg = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
    FILE *f;
    int found = 0;

    if (xdg && xdg[0])
        snprintf(path, sizeof path, "%s/ez2port.conf", xdg);
    else if (home && home[0])
        snprintf(path, sizeof path, "%s/.config/ez2port.conf", home);
    else
        return 0;
    f = fopen(path, "r");
    if (!f)
        return 0;
    while (fgets(line, sizeof line, f)) {
        char *p = line, *eq;
        size_t kl = strlen(key), vl;

        trim(p);
        if (strncmp(p, "export ", 7) == 0)
            p += 7;
        if (p[0] == '#' || strncmp(p, key, kl) != 0 || p[kl] != '=')
            continue;
        eq = p + kl + 1;
        vl = strlen(eq);
        if (vl >= 2 && (eq[0] == '"' || eq[0] == '\'') && eq[vl - 1] == eq[0]) {
            eq[vl - 1] = 0;
            eq++;
        }
        snprintf(out, n, "%s", eq);
        found = out[0] != 0;            /* the last assignment wins, as in the shell */
    }
    fclose(f);
    return found;
}

/* the first name on settings.ini's `Themes =` line */
static int settings_first_theme(char *out, size_t n)
{
    char path[1024], line[512];
    FILE *f;

    if (!ez2_cfgfile("settings.ini", path, sizeof path) || !(f = fopen(path, "r")))
        return 0;
    while (fgets(line, sizeof line, f)) {
        char *p = line, *e;

        trim(p);
        if (strncmp(p, "Themes", 6) != 0)
            continue;
        p += 6;
        while (*p == ' ' || *p == '\t') p++;
        if (*p != '=')
            continue;
        p++;
        while (*p == ' ' || *p == '\t') p++;
        e = p + strcspn(p, ";,");
        *e = 0;
        trim(p);
        snprintf(out, n, "%s", p);
        fclose(f);
        return out[0] != 0;
    }
    fclose(f);
    return 0;
}

typedef struct { char name[128]; time_t mtime; } theme_ent;

static int by_newest(const void *a, const void *b)
{
    const theme_ent *x = (const theme_ent *)a, *y = (const theme_ent *)b;
    return x->mtime < y->mtime ? 1 : x->mtime > y->mtime ? -1 : strcmp(x->name, y->name);
}

static int scan_themes(theme_ent *ents, int max)
{
    char dir[1024];
    const char *cfg = ez2_cfgdir();
    DIR *d;
    struct dirent *e;
    int n = 0;

    if (!cfg)
        return 0;
    snprintf(dir, sizeof dir, "%s/themes", cfg);
    if (!(d = opendir(dir)))
        return 0;
    while ((e = readdir(d)) && n < max) {
        char p[1400];
        struct stat st;

        if (e->d_name[0] == '.')
            continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        if (stat(p, &st) != 0 || !S_ISDIR(st.st_mode))
            continue;
        snprintf(ents[n].name, sizeof ents[n].name, "%s", e->d_name);
        ents[n].mtime = st.st_mtime;
        n++;
    }
    closedir(d);
    qsort(ents, (size_t)n, sizeof *ents, by_newest);
    return n;
}

int ez2_project_list_themes(char names[][128], int max)
{
    theme_ent ents[256];
    int n = scan_themes(ents, max < 256 ? max : 256), i;

    for (i = 0; i < n; i++)
        snprintf(names[i], 128, "%s", ents[i].name);
    return n;
}

static void from(char *dst, size_t n, const char *why)
{
    snprintf(dst, n, "%s", why);
}

int ez2_project_resolve(ez2_project *p, const char *root_arg, const char *theme_arg)
{
    const char *cfg = ez2_cfgdir();
    char v[1024];

    memset(p, 0, sizeof *p);

    if (root_arg && root_arg[0]) {
        snprintf(p->root, sizeof p->root, "%s", root_arg);
        from(p->root_from, sizeof p->root_from, "--root");
    } else if (getenv("EZ2_ROOT") && getenv("EZ2_ROOT")[0]) {
        snprintf(p->root, sizeof p->root, "%s", getenv("EZ2_ROOT"));
        from(p->root_from, sizeof p->root_from, "EZ2_ROOT");
    } else if (conf_value("EZ2_ROOT", v, sizeof v)) {
        snprintf(p->root, sizeof p->root, "%s", v);
        from(p->root_from, sizeof p->root_from, "ez2port.conf");
    }

    if (theme_arg && theme_arg[0]) {
        snprintf(p->theme, sizeof p->theme, "%s", theme_arg);
        from(p->theme_from, sizeof p->theme_from, "--theme");
    } else if (getenv("EZ2_THEME") && getenv("EZ2_THEME")[0]) {
        snprintf(p->theme, sizeof p->theme, "%s", getenv("EZ2_THEME"));
        from(p->theme_from, sizeof p->theme_from, "EZ2_THEME");
    } else if (conf_value("EZ2_THEME", v, sizeof v)) {
        snprintf(p->theme, sizeof p->theme, "%s", v);
        from(p->theme_from, sizeof p->theme_from, "ez2port.conf");
    }
    if (!p->theme[0] && cfg && settings_first_theme(v, sizeof v) &&
        !strstr(v, "..") && !strchr(v, '/') && !strchr(v, '\\')) {
        char dir[1400];
        snprintf(dir, sizeof dir, "%s/themes/%s", cfg, v);
        if (is_dir(dir)) {
            snprintf(p->theme, sizeof p->theme, "%s", dir);
            from(p->theme_from, sizeof p->theme_from, "settings.ini");
        }
    }
    if (!p->theme[0] && cfg) {
        theme_ent ents[256];
        int n = scan_themes(ents, 256), i;

        for (i = 0; i < n && !p->theme[0]; i++) {
            char sys[1400];
            snprintf(sys, sizeof sys, "%s/themes/%s/system", cfg, ents[i].name);
            if (is_dir(sys)) {
                snprintf(p->theme, sizeof p->theme, "%s/themes/%s", cfg, ents[i].name);
                from(p->theme_from, sizeof p->theme_from, "newest");
            }
        }
    }
    if (!p->theme[0]) {
        snprintf(p->theme, sizeof p->theme, "%s/themes/mine", cfg ? cfg : ".");
        from(p->theme_from, sizeof p->theme_from, "default");
    }

    if (getenv("EZ2_EXE") && getenv("EZ2_EXE")[0])
        snprintf(p->exe, sizeof p->exe, "%s", getenv("EZ2_EXE"));
    else if (conf_value("EZ2_EXE", v, sizeof v))
        snprintf(p->exe, sizeof p->exe, "%s", v);
    else if (p->root[0])
        snprintf(p->exe, sizeof p->exe, "%s/EZ2AC_Unpacked.exe", p->root);
    {
        struct stat st;
        if (p->exe[0] && stat(p->exe, &st) != 0)
            p->exe[0] = 0;
    }
    return is_dir(p->root);
}

const char *ez2_project_theme_name(const ez2_project *p)
{
    const char *s = p->theme, *c;

    for (c = p->theme; *c; c++)
        if ((*c == '/' || *c == '\\') && c[1])
            s = c + 1;
    return s;
}

int ez2_project_ensure_theme(const ez2_project *p)
{
    char card[1400], part[1024];
    size_t i;
    FILE *f;

    if (!p->theme[0])
        return 0;
    /* every missing parent too, as mkdir -p */
    for (i = 1; p->theme[i] && i < sizeof part; i++)
        if (p->theme[i] == '/' || p->theme[i] == '\\') {
            memcpy(part, p->theme, i);
            part[i] = 0;
            if (!is_dir(part))
                make_dir(part);
        }
    if (!is_dir(p->theme) && make_dir(p->theme) != 0 && !is_dir(p->theme))
        return 0;
    snprintf(card, sizeof card, "%s/theme.ini", p->theme);
    if ((f = fopen(card, "r")) != 0) {
        fclose(f);
        return 1;
    }
    if ((f = fopen(card, "w")) != 0) {
        const char *who = getenv("USER");
        if (!who || !who[0]) who = getenv("USERNAME");
        fprintf(f, "[Theme]\nName = %s\nVersion = 0.1\nAuthor = %s\nDescription = edited with ez2edit\n",
                ez2_project_theme_name(p), who ? who : "");
        fclose(f);
    }
    return 1;
}

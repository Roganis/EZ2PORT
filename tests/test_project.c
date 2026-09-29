/* Which game and which theme the editor opens (EZ2EDIT-ROADMAP.md step 0).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * tools/ez2edit/core/project.c carries clipedit.sh's rules into C; this walks
 * them in order in a throwaway home (argv[1]), each case adding the thing
 * that should win next: the default "mine"; the newest theme WITH content (a
 * card-only one that is newer does not count); settings.ini's first
 * `Themes =` name; EZ2_THEME from ez2port.conf (quoted, `export`ed, the last
 * assignment winning, as the shell reads it) and from the environment; and
 * the command line over everything. Then the card ensure_theme writes.
 */
#include "../tools/ez2edit/core/project.h"
#include "../ez2/cfgdir.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <utime.h>

#ifdef _WIN32
#include <direct.h>
#define make_dir(p) _mkdir(p)
#define remove_dir(p) _rmdir(p)
static void set_env(const char *k, const char *v) { _putenv_s(k, v ? v : ""); }
#else
#include <unistd.h>
#define make_dir(p) mkdir((p), 0755)
#define remove_dir(p) rmdir(p)
static void set_env(const char *k, const char *v)
{
    if (v) setenv(k, v, 1); else unsetenv(k);
}
#endif

static int failures;
static char g_home[1024], g_cfg[1100];

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

/* the scratch home emptied first - a case must not see a previous run */
static void wipe(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;

    while (d && (e = readdir(d)) != 0) {
        char p[1400];
        struct stat st;

        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        if (stat(p, &st) == 0 && S_ISDIR(st.st_mode)) {
            wipe(p);
            remove_dir(p);
        } else {
            remove(p);
        }
    }
    if (d)
        closedir(d);
}

static void write_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    if (f) { fputs(text, f); fclose(f); }
}

static void theme_dir(const char *name, int with_content, long age)
{
    char p[1400];
    struct utimbuf t;

    snprintf(p, sizeof p, "%s/themes/%s", g_cfg, name);
    make_dir(p);
    if (with_content) {
        snprintf(p, sizeof p, "%s/themes/%s/system", g_cfg, name);
        make_dir(p);
    }
    snprintf(p, sizeof p, "%s/themes/%s", g_cfg, name);
    t.actime = t.modtime = (time_t)(1700000000L - age);  /* older = larger age */
    utime(p, &t);
}

static int ends_with(const char *s, const char *tail)
{
    size_t a = strlen(s), b = strlen(tail);
    return a >= b && strcmp(s + a - b, tail) == 0;
}

static void expect(const char *root_arg, const char *theme_arg,
                   const char *theme_tail, const char *theme_from, const char *what)
{
    ez2_project p;
    char why[256];

    ez2_project_resolve(&p, root_arg, theme_arg);
    snprintf(why, sizeof why, "%s -> %s (%s)", what, ez2_project_theme_name(&p), p.theme_from);
    check(ends_with(p.theme, theme_tail) && strcmp(p.theme_from, theme_from) == 0, why);
}

int main(int argc, char **argv)
{
    ez2_project p;
    char path[1400], card[2048];
    FILE *f;

    if (argc < 2) {
        printf("usage: test_project SCRATCH_HOME\n");
        return 2;
    }
    snprintf(g_home, sizeof g_home, "%s", argv[1]);
    make_dir(g_home);
    wipe(g_home);
    snprintf(g_cfg, sizeof g_cfg, "%s/ez2port", g_home);
    make_dir(g_cfg);
    snprintf(path, sizeof path, "%s/themes", g_cfg);
    make_dir(path);
    /* a clean start: nothing in the environment either */
    set_env("XDG_CONFIG_HOME", g_home);     /* where ez2port.conf is read */
    set_env("EZ2_ROOT", 0);
    set_env("EZ2_THEME", 0);
    ez2_cfgdir_set(g_cfg);

    expect(0, 0, "/themes/mine", "default", "nothing at all: the default");

    theme_dir("older", 1, 100);
    theme_dir("cardonly", 0, 10);            /* newer, but no content */
    expect(0, 0, "/themes/older", "newest", "the newest theme with content");
    theme_dir("newer", 1, 50);
    expect(0, 0, "/themes/newer", "newest", "a newer one with content wins");

    snprintf(path, sizeof path, "%s/settings.ini", g_cfg);
    write_file(path, "[Port]\nThemes = older ; newer\n");
    expect(0, 0, "/themes/older", "settings.ini", "settings.ini's first Themes name");

    snprintf(path, sizeof path, "%s/ez2port.conf", g_home);
    write_file(path, "# a shell file\nEZ2_THEME=/nope\nexport EZ2_THEME=\"/x/conf theme\"\n"
                     "EZ2_ROOT='/x/conf root'\n");
    expect(0, 0, "/x/conf theme", "ez2port.conf", "ez2port.conf, quoted, the last line winning");
    set_env("EZ2_THEME", "/x/env theme");
    expect(0, 0, "/x/env theme", "EZ2_THEME", "the environment over the conf");
    expect(0, "/x/arg", "/x/arg", "--theme", "--theme over everything");

    ez2_project_resolve(&p, 0, 0);
    check(strcmp(p.root, "/x/conf root") == 0 && strcmp(p.root_from, "ez2port.conf") == 0,
          "the root from ez2port.conf");
    check(ez2_project_resolve(&p, 0, 0) == 0, "a root that is not there is reported");
    set_env("EZ2_ROOT", g_home);
    check(ez2_project_resolve(&p, 0, 0) == 1 && strcmp(p.root_from, "EZ2_ROOT") == 0,
          "the environment's root, which exists");
    check(ez2_project_resolve(&p, g_cfg, 0) == 1 && strcmp(p.root_from, "--root") == 0,
          "--root over everything");

    {
        char names[16][128];
        int n = ez2_project_list_themes(names, 16);
        check(n == 3 && strcmp(names[0], "cardonly") == 0 && strcmp(names[2], "older") == 0,
              "the theme list, newest first");
    }

    snprintf(path, sizeof path, "%s/made/deep/fresh", g_home);
    ez2_project_resolve(&p, 0, path);
    check(ez2_project_ensure_theme(&p), "ensure_theme makes the folder and its parents");
    snprintf(card, sizeof card, "%s/theme.ini", path);
    f = fopen(card, "r");
    if (f) {
        size_t n = fread(card, 1, sizeof card - 1, f);
        card[n] = 0;
        fclose(f);
    } else {
        card[0] = 0;
    }
    check(strstr(card, "[Theme]") && strstr(card, "Name = fresh"), "and writes its card");

    printf(failures ? "\nFAILED (%d)\n" : "\nPASSED\n", failures);
    return failures ? 1 : 0;
}

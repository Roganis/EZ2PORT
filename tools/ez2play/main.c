/* ez2play/main.c - the command line and the session loop.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 */
#include "ez2play.h"
#include "../../platform/common/ezupdate.h"
#include "../../platform/common/ezoracle.h"
#include "../../ez2/flowspec.h"
#include "../../ez2/soundpack.h"
#ifdef _WIN32
#include <windows.h>
#include <io.h>
#endif



/* WHAT THE THEME LIST IS BUILT FROM, kept for a second build: the test
 * menu's THEME row changes the play list while the game runs and calls
 * themes_register again (ez2play.h). The command line's --theme folders and
 * --only-themes are one-run overrides and stay in force across that. */
static const char *g_theme_arg[EZ2_THEME_MAX];
static int         g_ntheme_arg;
static int         g_only_themes;
static int         g_theme_game_version;
static char        g_theme_hd[1024];

/* Register one theme folder after reading its card (ez2/theme.h): a card
 * naming a GameVersion other than the data's is refused - the pack was built
 * against different files and would overlay the wrong art. */
static void theme_register(const char *dir, int game_version)
{
    ez2_theme_info info;

    ez2_theme_read_info(dir, &info);
    if (info.game_version > 0 && game_version > 0 && info.game_version != game_version) {
        printf("theme: %s refused - built for game version %d, this data is %d (%s)\n",
               info.name, info.game_version, game_version, dir);
        return;
    }
    if (ez2_theme_add(dir))
        printf("theme: %s%s%s%s%s (%s)\n", info.name,
               info.version[0] ? " v" : "", info.version,
               info.author[0] ? " by " : "", info.author, dir);
}


/* THE THEME LIST, built (ez2/theme.h, MODDING.md section 5): the --theme
 * folders first, then settings.ini's `Themes = a,b` (unless --only-themes),
 * each a folder under the config directory's themes/, then the HD pack,
 * last. Called once at start-up and again by the test menu's THEME row, so
 * a switch is the same list a fresh start would build. Never in faithful
 * mode (decision 2), where the list stays empty. */
void themes_register(void)
{
    char probe[1024];
    int k;

    ez2_theme_clear();
    if (ez2_faithful())
        return;
    for (k = 0; k < g_ntheme_arg; k++)
        theme_register(g_theme_arg[k], g_theme_game_version);
    /* --only-themes: the --theme folders and nothing from settings.ini -
     * the editor's picture of ONE theme over the game (EZ2EDIT-ROADMAP.md
     * 7a/7b), and of the game alone with no --theme at all */
    if (g_cfg.themes[0] && ez2_cfgdir() && !g_only_themes) {
        char list[256], *name, *save = 0;

        snprintf(list, sizeof list, "%s", g_cfg.themes);
        for (name = strtok_r(list, ";,", &save); name;
             name = strtok_r(0, ";,", &save)) {
            char dir[2048];

            while (*name == ' ') name++;
            if (!*name || strstr(name, "..") || strchr(name, '/') || strchr(name, '\\'))
                continue;
            snprintf(dir, sizeof dir, "%s/themes/%s", ez2_cfgdir(), name);
            if (ez2_vfs_subdirs(dir, probe, sizeof probe, 1) > 0 ||
                ez2_vfs_children_ext(dir, "", probe, sizeof probe, 1) > 0) {
                theme_register(dir, g_theme_game_version);
            } else {
                printf("theme: %s is not there (%s)\n", name, dir);
            }
        }
    }
    if (g_theme_hd[0]) {
        ezHdPackSet(g_theme_hd);
        printf("hd pack: %s (the last theme)\n", g_theme_hd);
    }
}

/* --start: one screen alone (see main). Returns the process exit code:
 * 0 when the window closed or a shot ended the run, 2 for a name nothing
 * runs. A screen whose runner returns (its own end, a START) runs again, so
 * a layout under edit stays on the display. */
/* A stage's score into its chart's five, under the entered name. */
static void rank_write(const char *root, const PendingName *p, const char *name)
{
    ez2_ranking t;
    int at = ez2_ranking_submit(root, p->mode, p->key, p->tier, name, p->score, &t);

    if (at == EZ2_RANKING_NOT_SAVED)
        fprintf(stderr, "ranking: the score on %s could not be saved\n", p->key);
    else if (at >= 0)
    {
        rank_grade_put(p->mode, p->key, p->tier, p->score, p->grade, &t);
        ranking_print(&t, at, p->key);
    }
    else
        printf("ranking: %s has as good a score on %s already\n", name, p->key);
}

static int run_start_screen(const char *root, const char *exe, const char *name,
                            const char *mode, int frame_limit, const char *shot,
                            int auto_play, int fast)
{
    for (;;) {
        int ok;

        if (strcmp(name, "warning") == 0)
            ok = run_warning(root, frame_limit, shot);
        else if (strcmp(name, "warningshort") == 0)
            ok = run_warning_short(root, frame_limit, shot);
        else if (strcmp(name, "title") == 0)
            ok = run_title(root, exe, shot, auto_play, fast) != 0;
        else if (strcmp(name, "mode") == 0 || strcmp(name, "modeselect") == 0) {
            char buf[24];

            ok = run_mode_select(root, buf, sizeof buf, shot, auto_play);
        } else if (strcmp(name, "modeintro") == 0)
            ok = run_mode_intro(root, mode, frame_limit, shot);
        else if (strcmp(name, "gameover") == 0)
            ok = run_game_over(root, mode, frame_limit, shot);
        else if (strcmp(name, "ending") == 0)
            ok = run_ending(root, mode, frame_limit, shot);
        else if (strcmp(name, "test") == 0 || strcmp(name, "testmenu") == 0) {
            ok = visit_test_menu(root, exe, frame_limit, shot);
        } else if (strcmp(name, "totalresult") == 0) {
            /* a Radio course's total, as a session would end it: the mode's
             * first course, four cleared stages at falling rates */
            ez2_stageini courses;
            StageRec st[4];
            long total = 0;
            int i;

            memset(&courses, 0, sizeof courses);
            if (ez2_stageini_load(root, mode, exe, &courses) != EZ2_STAGEINI_OK ||
                courses.count <= 0) {
                fprintf(stderr, "ez2play: --start totalresult needs a Radio --mode\n");
                return 2;
            }
            memset(st, 0, sizeof st);
            for (i = 0; i < 4 && i < courses.courses[0].stage_count; i++) {
                st[i].rate10 = 985 - 45 * i;
                st[i].score = 1800000L - 120000L * i;
                st[i].max_combo = 900 - 100 * i;
                st[i].grade = ez2_score_rank(st[i].rate10 / 10.0f);
                st[i].allcombo = i == 0;
                snprintf(st[i].stem, sizeof st[i].stem, "%s", courses.courses[0].stage[i]);
                total += st[i].score;
            }
            ok = run_total_result(root, mode, courses.courses[0].key,
                                  courses.courses[0].level, st, i, total,
                                  frame_limit, shot);
            ez2_stageini_free(&courses);
        } else if (strcmp(name, "name") == 0 || strcmp(name, "ranking") == 0) {
            char nm[EZ2_RANK_NAME + 1] = "ROGA";
            ez2_stageini courses;
            const char *channel = 0;

            /* a Radio mode's is its first course's board */
            memset(&courses, 0, sizeof courses);
            if (radio_family(ez2_mode_from_name(mode)) &&
                ez2_stageini_load(root, mode, exe, &courses) == EZ2_STAGEINI_OK &&
                courses.count > 0)
                channel = courses.courses[0].key;
            ok = run_name_entry(root, mode, channel, -1, nm, sizeof nm, 500000L, frame_limit,
                                shot);
            ez2_stageini_free(&courses);
        } else {
            char file[96];
            int mrc;

            snprintf(file, sizeof file, "%s.ini", name);
            mrc = run_screen_spec(root, mode, file, frame_limit, shot);
            if (mrc < 0) {
                fprintf(stderr, "ez2play: --start %s: no such screen (and no "
                                "screens/%s)\n", name, file);
                return 2;
            }
            ok = mrc != 0;
        }
        /* a bounded run (--frames) is one round; a closed window ends it */
        if (!ok || ezPlatformQuitRequested() || frame_limit >= 0 || auto_play)
            return 0;
    }
}

int ez2play_main(int argc, char **argv)
{
#ifdef EZ2_HAVE_VIDEO
    ez2_sound_set_decoder(ez2_audio_decode_mem);    /* OGG, before any thread plays one */
#endif
    /* the port's own Roboto Bold sits in fonts/ beside the executable (the
     * build copies it there) or in the source tree's third_party/ */
    if (argc > 0 && argv[0]) {
        char exe_dir[1024];
        char *slash;

        snprintf(exe_dir, sizeof exe_dir, "%s", argv[0]);
        slash = strrchr(exe_dir, '/');
#ifdef _WIN32
        { char *bs = strrchr(exe_dir, '\\'); if (bs && (!slash || bs > slash)) slash = bs; }
#endif
        if (slash) { *slash = 0; ez2_ttf_set_dir(exe_dir); }
        else ez2_ttf_set_dir(".");
        snprintf(g_exe_dir, sizeof g_exe_dir, "%s", slash ? exe_dir : ".");
    }
    const char *exe = 0, *chart_path = 0, *root = 0, *shot = 0;
    const char *audio_excl = 0, *audio_device = 0;
    int audio_backend = -1;
    int auto_play = 0, frame_limit = -1, fast = 0, save = 0;
    int round_arg = 0;                  /* --round: a bare chart's stage */
    const char *player = "EZ2AC_FN";
    /* --speed IS THE DIAL NOW, not a pixel rate. The field scrolls in chart
     * ticks (ez2/scroll.h), so pixels-per-millisecond was never a thing the
     * game had; what it has is a percent. A value under 50 is read as a
     * multiplier (2.5 -> 250%) because that is how a player says it, and 50
     * is the dial's own floor so the two cannot be confused. */
    int speed_pct = -1;
    /* PLAYER TWO'S SET, as the command line leaves it: UNSET wherever they
     * said nothing, which is what makes "2P chose nothing" different from "2P
     * chose the default" - ez2/playeropts.h. play_chart resolves it against
     * 1P's before reading either. */
    ez2_player_opts p2opts;
    const char *p2_order_arg = 0, *p2_chart = 0;
    int p2_tier = -1;           /* 2P's own difficulty, -1 as 1P's */
    const char *song_arg = 0, *mode_arg = 0, *tier_arg = 0, *keys_path = 0;
    const char *songs_arg = 0, *import_arg = 0, *hd_arg = 0;
    const char *text_arg = 0, *lang_arg = 0;
    const char *start_arg = 0;
    const char *export_arg = 0, *out_arg = 0;
    char root_here[1024];
    int  exe_found = 0;          /* discovered here, not named with --exe */
    char log_default[sizeof root_here + 32];
    const char *log_path = 0, *plugin_cmd = 0;
    int fake_card = 0;
    char picked[1024];
    ez2_songdb db;
    /* -1 = ask the operator's EZ2AC.ini (UseBackground), which is what the
     * game does; --bga and --no-bga override it either way. */
    int select_mode = 0, have_db = 0, want_bga = -1, speed_index = -1;
    int test_menu = 0;
    int players = 1, black = 0, note_style = 0, list_audio = 0;
    int fader = 0, panel = 0, assist = 0, bg_row = 0;   /* the select's g_37dcec8 / g_37dcee4 */
    /* -1 = "not named on the command line", so the settings file's value
     * stands. Every one of these has a row on the test menu's PORT SETTINGS
     * page; the flags are for a one-off run. */
    int wide = -1, bga_mode = -1, ui_mode = -1, fullscreen = -1;
    int scenes = -1;                  /* --scenes on|off: settings.ini's Scenes */
    int pick_channel = 0;
    const char *order_arg = 0;
    int order_opt = EZ2_OPT_NONE, order_seed_set = 0;
    unsigned order_seed = 0;
    const char *course_arg = 0, *seed_arg = 0;
    ez2_stageini courses;
    const ez2_course *course = 0;
    int have_courses = 0;
    int i, rc = 0;

    /* The editor calls this again and again in one process, and the last
     * call's --theme strings are gone with it. */
    g_ntheme_arg = 0;
    g_only_themes = 0;

    /* Line-buffered even into a file or a pipe: the theme editor reads a
     * launched game's log while it runs ("manifest: ... reloaded"). */
    setvbuf(stdout, 0, _IOLBF, 4096);   /* a size: the Windows CRT refuses 0 */

    /* BEFORE THE ARGUMENTS ARE READ, because --p2-* writes into it. */
    ez2_player_opts_unset(&p2opts);

    /* --list-points: the flow file's points, one a line, and nothing else
     * (ez2/flowspec.h) - what EZ2SKIN's spine is checked against. */
    for (i = 1; i < argc; i++)
        if (strcmp(argv[i], "--list-points") == 0) {
            static char pts[4096];

            ez2_flow_points_print(pts, sizeof pts);
            fputs(pts, stdout);
            return 0;
        }

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--exe") == 0 && i + 1 < argc)        exe = argv[++i];
        else if (strcmp(argv[i], "--song") == 0 && i + 1 < argc) song_arg = argv[++i];
        else if (strcmp(argv[i], "--mode") == 0 && i + 1 < argc) mode_arg = argv[++i];
        else if (strcmp(argv[i], "--songs") == 0 && i + 1 < argc) songs_arg = argv[++i];
        else if (strcmp(argv[i], "--import") == 0 && i + 1 < argc) import_arg = argv[++i];
        else if (strcmp(argv[i], "--hd") == 0 && i + 1 < argc)     hd_arg = argv[++i];
        else if (strcmp(argv[i], "--only-themes") == 0)            g_only_themes = 1;
        else if (strcmp(argv[i], "--theme") == 0 && i + 1 < argc) {
            if (g_ntheme_arg < EZ2_THEME_MAX)
                g_theme_arg[g_ntheme_arg++] = argv[++i];
            else
                i++;
        }
        else if (strcmp(argv[i], "--text") == 0 && i + 1 < argc)   text_arg = argv[++i];
        else if (strcmp(argv[i], "--lang") == 0 && i + 1 < argc)   lang_arg = argv[++i];
        else if (strcmp(argv[i], "--tier") == 0 && i + 1 < argc) tier_arg = argv[++i];
        else if (strcmp(argv[i], "--root") == 0 && i + 1 < argc)  root = argv[++i];
        else if (strcmp(argv[i], "--speed") == 0 && i + 1 < argc) {
            double v = atof(argv[++i]);
            speed_pct = (int)(v < 50.0 ? v * 100.0 + 0.5 : v + 0.5);
        }
        else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) frame_limit = atoi(argv[++i]);
        else if (strcmp(argv[i], "--round") == 0 && i + 1 < argc)  round_arg = atoi(argv[++i]);
        else if (strcmp(argv[i], "--shot") == 0 && i + 1 < argc)  shot = argv[++i];
        else if (strcmp(argv[i], "--shot-skip") == 0 && i + 1 < argc)
            g_shot_skip = atoi(argv[++i]);
        else if (strcmp(argv[i], "--screen") == 0 && i + 1 < argc)
            g_screen_want = argv[++i];
        else if (strcmp(argv[i], "--start") == 0 && i + 1 < argc)
            start_arg = argv[++i], select_mode = 1;   /* no chart needed */
        else if (strcmp(argv[i], "--export-skin") == 0 && i + 1 < argc)
            export_arg = argv[++i], select_mode = 1;   /* no chart needed */
        else if (strcmp(argv[i], "--out") == 0 && i + 1 < argc)
            out_arg = argv[++i];
        else if (strcmp(argv[i], "--shot-exit") == 0)
            g_shot_exit = 1;
        else if (strcmp(argv[i], "--shot-draws") == 0 && i + 1 < argc)
            g_shot_draws = argv[++i];
        else if (strcmp(argv[i], "--audio-devices") == 0)
            list_audio = 1;
        else if (strcmp(argv[i], "--audio-backend") == 0 && i + 1 < argc) {
            const char *m = argv[++i];
            audio_backend = strcmp(m, "asio") == 0      ? EZ2_AUDIO_ASIO
                          : strcmp(m, "exclusive") == 0 ? EZ2_AUDIO_EXCLUSIVE
                          : strcmp(m, "shared") == 0    ? EZ2_AUDIO_SHARED
                                                        : -1;
            if (audio_backend < 0) {
                fprintf(stderr, "ez2play: --audio-backend takes shared, "
                                "exclusive or asio, not '%s'\n", m);
                return 2;
            }
        }
        else if (strcmp(argv[i], "--audio-device") == 0 && i + 1 < argc)
            audio_device = argv[++i];
        else if (strcmp(argv[i], "--audio-exclusive") == 0)
            audio_excl = (i + 1 < argc && argv[i + 1][0] != '-')
                             ? argv[++i] : EZ_EXCL_DEFAULT;
        else if (strcmp(argv[i], "--title-probe") == 0)
            g_title_probe = select_mode = auto_play = 1;
        else if (strcmp(argv[i], "--auto") == 0)                  auto_play = 1;
        else if (strcmp(argv[i], "--fast") == 0) {
            fast = g_pace_fast = 1;
            ez2_bga_movies_exact(1);
        }
        else if (strcmp(argv[i], "--bga-out") == 0 && i + 1 < argc) g_bga_out = argv[++i];
        else if (strcmp(argv[i], "--ffmpeg") == 0 && i + 1 < argc)  g_bga_ffmpeg = argv[++i];
        else if (strcmp(argv[i], "--bga-fps") == 0 && i + 1 < argc) g_bga_out_fps = atoi(argv[++i]);
        else if (strcmp(argv[i], "--bga-full") == 0)              g_bga_full = 1;
        else if (strcmp(argv[i], "--bga-encode") == 0 && i + 1 < argc) g_bga_encode = argv[++i];
        else if (strcmp(argv[i], "--save") == 0)                  save = 1;
        else if (strcmp(argv[i], "--select") == 0)                select_mode = 1;
        else if (strcmp(argv[i], "--course") == 0 && i + 1 < argc) course_arg = argv[++i];
        else if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc)   seed_arg = argv[++i];
        else if (strcmp(argv[i], "--bga") == 0)                   want_bga = 1;
        else if (strcmp(argv[i], "--no-bga") == 0)                want_bga = 0;
        else if (strcmp(argv[i], "--test") == 0)                  test_menu = 1;
        else if (strcmp(argv[i], "--speed-index") == 0 && i + 1 < argc)
            speed_index = atoi(argv[++i]);
        else if (strcmp(argv[i], "--order") == 0 && i + 1 < argc)
            order_arg = argv[++i];
        else if (strcmp(argv[i], "--fader") == 0 && i + 1 < argc)
            fader = atoi(argv[++i]);
        else if (strcmp(argv[i], "--panel") == 0 && i + 1 < argc)
            panel = atoi(argv[++i]);
        else if (strcmp(argv[i], "--panel-skin") == 0 && i + 1 < argc) {
            /* the song select's panel style, 1.. (a bare song has no select) */
            int n = atoi(argv[++i]);

            g_mix_style = n > 1 ? n - 1 : 0;
        }
        else if (strcmp(argv[i], "--assist") == 0 && i + 1 < argc)
            assist = atoi(argv[++i]);
        else if (strcmp(argv[i], "--background") == 0 && i + 1 < argc)
            bg_row = atoi(argv[++i]);
        else if (strcmp(argv[i], "--order-seed") == 0 && i + 1 < argc) {
            order_seed = (unsigned)strtoul(argv[++i], 0, 0);
            order_seed_set = 1;
        }
        else if (strcmp(argv[i], "--keys") == 0 && i + 1 < argc)  keys_path = argv[++i];
        else if (strcmp(argv[i], "--log") == 0 && i + 1 < argc)   log_path = argv[++i];
        else if (strcmp(argv[i], "--fake-card") == 0)             fake_card = 1;
        else if (strcmp(argv[i], "--plugin") == 0 && i + 1 < argc) plugin_cmd = argv[++i];
        else if (strcmp(argv[i], "--p2-note-style") == 0 && i + 1 < argc)
            p2opts.note_style = atoi(argv[++i]);
        else if (strcmp(argv[i], "--p2-order") == 0 && i + 1 < argc)
            p2_order_arg = argv[++i];
        else if (strcmp(argv[i], "--p2-chart") == 0 && i + 1 < argc)
            p2_chart = argv[++i];
        else if (strcmp(argv[i], "--p2-tier") == 0 && i + 1 < argc) {
            char low[8];
            size_t c;

            snprintf(low, sizeof low, "%s", argv[++i]);
            for (c = 0; low[c]; c++)
                low[c] = (char)tolower((unsigned char)low[c]);
            p2_tier = ez2_songdb_tier_from_name(low);
        }
        else if (strcmp(argv[i], "--p2-panel-skin") == 0 && i + 1 < argc) {
            int n = atoi(argv[++i]);

            g_mix_style2 = n > 1 ? n - 1 : 0;
        }
        else if (strcmp(argv[i], "--p2-black") == 0)
            p2opts.black = 1;
        else if (strcmp(argv[i], "--p2-fader") == 0 && i + 1 < argc)
            p2opts.fader = atoi(argv[++i]);
        else if (strcmp(argv[i], "--p2-panel") == 0 && i + 1 < argc)
            p2opts.panel = atoi(argv[++i]);
        else if (strcmp(argv[i], "--p2-speed") == 0 && i + 1 < argc) {
            p2opts.speed_pct = atoi(argv[++i]);
            if (p2opts.speed_pct < 50 || p2opts.speed_pct > 999) {
                fprintf(stderr, "ez2play: --p2-speed takes a percent from 50 "
                                "to 999, not '%s'\n", argv[i]);
                return 2;
            }
        }
        else if (strcmp(argv[i], "--players") == 0 && i + 1 < argc)
            players = atoi(argv[++i]);
        else if (strcmp(argv[i], "--wide") == 0 && i + 1 < argc) {
            wide = atoi(argv[++i]);
            if (wide < 0 || wide > 2) {
                fprintf(stderr, "ez2play: --wide takes 0 (640x480), "
                                "1 (854x480) or 2 (1440x1080 window), "
                                "not '%s'\n", argv[i]);
                return 2;
            }
        }
        else if (strcmp(argv[i], "--scenes") == 0 && i + 1 < argc) {
            const char *v = argv[++i];
            scenes = strcmp(v, "on") == 0 ? 1 : strcmp(v, "off") == 0 ? 0 : -2;
            if (scenes == -2) {
                fprintf(stderr, "ez2play: --scenes takes on or off, not '%s'\n", v);
                return 2;
            }
        }
        else if (strcmp(argv[i], "--fullscreen") == 0)             fullscreen = 1;
        else if (strcmp(argv[i], "--windowed") == 0)               fullscreen = 0;
        else if (strcmp(argv[i], "--ui-mode") == 0 && i + 1 < argc) {
            const char *m = argv[++i];
            ui_mode = strcmp(m, "cover") == 0  ? EZ2_UI_COVER :
                      strcmp(m, "center") == 0 ? EZ2_UI_CENTER :
                                                 EZ2_UI_BG;
        }
        else if (strcmp(argv[i], "--bga-mode") == 0 && i + 1 < argc) {
            const char *m = argv[++i];
            bga_mode = strcmp(m, "native") == 0   ? EZ2_BGA_NATIVE :
                       strcmp(m, "backdrop") == 0 ? EZ2_BGA_BACKDROP :
                                                    EZ2_BGA_COVER;
        }
        else if (strcmp(argv[i], "--black") == 0)                 black = 1;
        else if (strcmp(argv[i], "--note-style") == 0 && i + 1 < argc)
            note_style = atoi(argv[++i]);
        else if (strcmp(argv[i], "--name") == 0 && i + 1 < argc) { player = argv[++i]; save = 1; }
        else if (!chart_path)                                     chart_path = argv[i];
    }
    if (!exe)        exe        = getenv("EZ2_EXE");
    if (!chart_path) chart_path = getenv("EZ2_CHART");
    if (!root)       root       = getenv("EZ2_ROOT");
    /* AND IF NOBODY SAID, LOOK WHERE WE ARE STANDING. The drop-in case is the
     * exe copied into the data folder and run with no arguments at all, which
     * is how it will be started on a cabinet - see ../WINDOWS.md. It probes
     * for `sound` and `system` beside the executable rather than assuming, so
     * running out of a build tree still behaves exactly as before. */
    if (!root && ezAssetRootHere(root_here, (int)sizeof root_here))
        root = root_here;
    if (!exe && root) {
        exe = find_game_exe(root);
        exe_found = exe != 0;
    }
    g_game_exe = exe;
    screen_spec_set_root(root);         /* the manifest hot reload's resolves */
    /* AND THE SETTINGS GO WITH THE FOLDER. Only when the port really is
     * running from a data folder - `root_here` is set by the probe above and
     * by nothing else, so `--root` pointing at a data tree does NOT move a
     * developer's settings out of ~/.config. ez2/cfgdir.h argues the case;
     * the short version is that the game's own EZ2AC.ini lives in the data
     * folder, and a cabinet copied to a second cabinet should arrive with its
     * bindings. */
    if (root && root == root_here) {
        char cfgdir[sizeof root_here + 16];

        /* AND NO ARGUMENTS MEANS THE ARCADE. Dropped into a data folder and
         * started bare, the port is the cabinet's game: title, mode select,
         * session, and back - the loop `--select` without `--mode` runs.
         * Without this the first cabinet start printed the usage text and
         * no window (the owner, 2026-09-05, from the cab). A chart, a mode
         * or --test named on the line still wins. */
        if (!chart_path && !mode_arg && !test_menu) {
            select_mode = 1;
            /* AND THE ARCADE WRITES ITS RANKINGS. `save` was a developer's
             * opt-in (--save / --name), so a stage that placed never went
             * to the name entry on the cabinet: "the name entry scene
             * never appears" (the owner, 2026-09-05). The game's own
             * sessions always write. */
            save = 1;
        }

        snprintf(cfgdir, sizeof cfgdir, "%s/ez2port", root_here);
        ez2_cfgdir_set(cfgdir);

        /* AND A LOG, but only here: running from a data folder is the cabinet
         * case, where nobody is watching a console. A developer's run out of a
         * build tree writes nothing it was not asked to write - `--log` is how
         * they ask. The three lines below then go to both. */
        if (!log_path) {
            snprintf(log_default, sizeof log_default, "%s/ez2play.log",
                     cfgdir);
            log_path = log_default;      /* function scope, not this block's */
        }
        if (log_path[0]) {
            ez2_vfs_makedirs(log_path);
            ezLogOpen(log_path);
        }
#ifdef _WIN32
        /* AND NO CONSOLE WINDOW (PERF-REVIEW.md S4). The exe is a console
         * program, so started from the data folder Windows opens a window for
         * it alone - and every printf is a synchronous write into it, and a
         * click in it (QuickEdit) holds the game until a key is pressed. When
         * the window is ours alone it is let go; the log above has the lines
         * that matter. Run from a terminal, the terminal keeps its output. */
        {
            DWORD pids[2];

            if (GetConsoleProcessList(pids, 2) == 1) {
                /* The three streams go nowhere from here, and are pointed there
                 * first: left at the closed console, they are numbers that may
                 * be another file's by the time something is printed, or a
                 * program started (the card reader's) is handed them. */
                static const DWORD std[3] = { STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE };
                FILE *f[3] = { stdin, stdout, stderr };
                DWORD mode;
                int k;

                for (k = 0; k < 3; k++)
                    if (GetConsoleMode(GetStdHandle(std[k]), &mode) &&
                        freopen("NUL", k ? "w" : "r", f[k]))
                        SetStdHandle(std[k], (HANDLE)_get_osfhandle(_fileno(f[k])));
                FreeConsole();
            }
        }
        /* AND AHEAD OF THE MACHINE'S OWN WORK (PERF-REVIEW.md S8): an
         * update, the indexer or a scan taking a core at the wrong moment is
         * a dropped frame. Above normal, not high - the audio thread has its
         * own MMCSS class - and EZ2_PRIORITY=normal keeps the old one. */
        {
            const char *pr = getenv("EZ2_PRIORITY");

            if (!(pr && strcmp(pr, "normal") == 0)) {
                SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
                SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
            }
        }
#endif
        ezLogf("root: %s%s\n", root,
               root == root_here ? " (the folder this executable is in)" : "");
        if (exe)
            ezLogf("exe:  %s%s\n", exe,
                   exe_found ? " (found in the folder)" : "");
        ezLogf("cfg:  %s\n", cfgdir);
    } else if (log_path && log_path[0]) {
        ez2_vfs_makedirs(log_path);
        ezLogOpen(log_path);
    }
    if (!keys_path)  keys_path  = getenv("EZ2_KEYS");
    /* Set-but-EMPTY is unset - `EZ2_WIDE= ez2play` must not read as Wide=0
     * and silently override a Wide=1 settings file. An out-of-range value is
     * ignored with a word, not persisted or blanked onto the menu row. */
    if (wide < 0 && getenv("EZ2_WIDE") && getenv("EZ2_WIDE")[0]) {
        wide = atoi(getenv("EZ2_WIDE"));
        if (wide < 0 || wide > 2) {
            fprintf(stderr, "ez2play: EZ2_WIDE '%s' ignored - Wide is 0, 1 "
                            "or 2\n", getenv("EZ2_WIDE"));
            wide = -1;
        }
    }

    if (order_arg) {
        order_opt = ez2_order_option_parse(order_arg);
        if (order_opt < 0) {
            fprintf(stderr, "ez2play: unknown note order '%s' - one of "
                            "RANDOM SRANDOM PS FR MRANDOM HRANDOM MIRROR "
                            "MIRROR_A KEY SP, or OFF\n", order_arg);
            return 2;
        }
    }
    if (p2_order_arg) {
        p2opts.order = ez2_order_option_parse(p2_order_arg);
        if (p2opts.order < 0) {
            fprintf(stderr, "ez2play: unknown note order '%s' for --p2-order "
                            "- one of RANDOM SRANDOM PS FR MRANDOM HRANDOM "
                            "MIRROR MIRROR_A KEY SP, or OFF\n", p2_order_arg);
            return 2;
        }
    }

    /* WHICH CARD IS WHICH, before anything is opened - no window, no audio
     * device, so it answers on a machine that cannot run the game. `hw:0,0`
     * is card zero and card zero is whatever enumerated first, which is why
     * this is worth having rather than a documented guess.
     *
     * AND IT HAS TO STAY ABOVE THE KEY-TABLE CHECK. "Answers on a machine
     * that cannot run the game" includes a machine with no usable EZ2AC
     * executable, which is exactly the machine somebody is setting up when
     * they need this list. Putting the key check first - which is right for
     * every other path, see the block below - broke that, and nothing caught
     * it: no test names --audio-devices, because what it prints is a fact
     * about the machine. */
    if (list_audio) {
        EzAudioDevice dev[EZ2_MAX_AUDIODEV];
        int n, q;

        /* The settings file is not read until later - this runs before the
         * usage check so it needs no `--exe` - so read it here to say which
         * device is already chosen. Marking the current one is most of the
         * value: the list alone does not tell you whether you already picked. */
        ez2_portcfg_defaults(&g_cfg);
        if (ez2_portcfg_path(g_cfg_path, sizeof g_cfg_path))
            ez2_portcfg_load(g_cfg_path, &g_cfg);

        /* EVERY BACKEND'S LIST, not just the selected one. A person running
         * this is deciding WHICH backend to use, so showing only the devices
         * for the one already chosen answers the wrong question - and on
         * Windows the two lists are completely different things (endpoints
         * versus drivers) that happen to share a row on the settings page. */
        int shown = 0;

        for (q = 0; q < 2; q++) {
            int backend = q == 0 ? EZ2_AUDIO_EXCLUSIVE : EZ2_AUDIO_ASIO;
            int m = ezAudioDevicesFor(backend, dev, EZ2_MAX_AUDIODEV), k;

            if (m == 0)
                continue;
            printf("%s%s:\n\n", shown ? "\n" : "",
                   backend == EZ2_AUDIO_ASIO ? "ASIO drivers"
                                             : "playback devices");
            for (k = 0; k < m; k++)
                printf("  %-10s %s%s\n", dev[k].id, dev[k].name,
                       g_cfg.audio == backend &&
                       strcmp(dev[k].id, g_cfg.audio_device) == 0
                           ? "   <- settings.ini names this one" : "");
            shown++;
        }
        n = shown;

        if (n == 0) {
            printf("no %ss found, and no ASIO driver either\n",
                   EZ_DEVICE_WORD);
            return 1;
        }
        if (g_cfg.audio_device[0] == 0)
            printf("\nsettings.ini names no device, so each backend would "
                   "choose for itself.\n");
        /* No device is suggested by name here on purpose: which one is right
         * is a fact about the cabinet's wiring, and picking one out of the
         * list for the reader would be the same guess the default already
         * makes wrongly. */
        printf("\nPick a path and a device with:\n"
               "  ez2play --audio-backend shared|exclusive|asio "
               "[--audio-device <id above>]\n"
               "or on the TEST MENU's PORT SETTINGS page, AUDIO and "
               "AUDIO DEVICE.\n");
        return 0;
    }

    /* THE KEY TABLES, CHECKED HERE RATHER THAN DEEP IN THE RUN. `load_keys`
     * has always done this and always said the right thing, but it was called
     * after the song table had already been opened - and the song table is
     * ENCRYPTED with the same tables, so a wrong `--exe` failed first as
     *
     *     ez2play: no song table for mode 'StreetMix' under <folder>
     *
     * which blames the mode, or the folder, or the game's data - anything but
     * the one thing that was actually wrong. Checked before the first thing
     * that depends on it, the message names the executable instead. (Pointing
     * --exe at 2EZConfig.exe is how this was found; on the drop-in path
     * find_game_exe never picks a wrong one, but a person naming it can.) */
    if (exe && !load_keys(exe))
        return 2;

    /* NAME A SONG INSTEAD OF A PATH, which is what select does. The table
     * gives the chart folder and the tiers the mode offers; see
     * ez2/songdb.h. A chart path still works and still wins. */
    /* THE PORT'S SETTINGS, before the window exists - AND BEFORE THE HD PACK
     * AND THE NATIVE TEXT BELOW, which read g_cfg. This block sat after them
     * from the day the text landed (2026-09-04), so `Language = fr` in the
     * file was read into g_cfg only after the strings had been chosen: the
     * game came up in Korean on every boot, and only --lang, EZ2_LANG or the
     * TEST MENU row (which reloads) ever translated it. The row also wrote a
     * one-run --lang into g_cfg.language before g_cfg_saved was taken, so the
     * flag leaked into the file. Both fixed by the order.
     *
     * The file is the port's own (~/.config/ez2port/settings.ini) and the
     * game's EZ2AC.ini is not read for any of this - see ../ez2/portcfg.h.
     * A flag beats the file, so a one-off run needs no edit and an edit
     * needs no flag. Everything defaults to what the port did before any of
     * it existed: 640x480, shared audio. */
    ez2_portcfg_defaults(&g_cfg);
    /* THE CABINET'S OWN DEFAULT: started from a data folder, the port is the
     * arcade's game, and there exclusive fullscreen (a display mode of the
     * window's size, not the composited desktop) with HardSync "solved the
     * framerate completely" (the owner, 2026-10-03). A developer's run keeps
     * a window; a Fullscreen line in settings.ini wins either way. On a
     * wide screen - somebody's PC, not a cabinet - it is the desktop's own
     * mode instead, decided when the window opens (ezPlatformInit). */
    if (root && root == root_here)
        g_cfg.fullscreen = EZ_FULLSCREEN_AUTO;
    if (ez2_portcfg_path(g_cfg_path, sizeof g_cfg_path))
        ez2_portcfg_load(g_cfg_path, &g_cfg);
    /* The file's own values, BEFORE the flags land on g_cfg - this copy is
     * what the settings page writes back, so a one-run flag never leaks into
     * the file. */
    g_cfg_saved = g_cfg;
    if (wide >= 0)
        g_cfg.wide = wide;
    if (bga_mode >= 0)
        g_cfg.bga_mode = bga_mode;
    if (ui_mode >= 0)
        g_cfg.ui_mode = ui_mode;
    if (fullscreen >= 0)
        g_cfg.fullscreen = fullscreen;
    if (scenes >= 0)
        g_cfg.scenes = scenes;
    if (audio_excl) {
        g_cfg.audio = EZ2_AUDIO_EXCLUSIVE;
        if (audio_excl[0])
            snprintf(g_cfg.audio_device, sizeof g_cfg.audio_device, "%s",
                     audio_excl);
    }
    if (audio_backend >= 0) {
        g_cfg.audio = audio_backend;
        /* --audio-backend on its own does NOT clear a device the settings
         * file names: switching path and keeping the card is the common
         * case. --audio-device is how you change that. */
    }
    if (audio_device)
        snprintf(g_cfg.audio_device, sizeof g_cfg.audio_device, "%s",
                 audio_device);

    /* WHICH BUILD THIS IS - the first line of every log, and the number the
     * title's version digits show (cmake/version.cmake). */
    if (EZ2PORT_BUILD > 0)
        printf("ez2play build %d (%s%s)\n", EZ2PORT_BUILD, EZ2PORT_GIT, EZ2PORT_DIRTY);
    /* THE SCENE TRACER (ez2/scenetrace.h, MODDING.md 2.3): EZ2_TRACE_SCENES=
     * <file> records what every screen opens, draws, plays and receives. */
    ez2_scenetrace_clock(ezTimeMsF);
    ez2_bga_movies_ahead(!fast && !g_bga_out);
    if (getenv("EZ2_TRACE_SCENES") && ez2_scenetrace_open(getenv("EZ2_TRACE_SCENES")))
        printf("scene trace: %s\n", getenv("EZ2_TRACE_SCENES"));
    /* THEMES (ez2/theme.h, MODDING.md section 5): --theme DIR, repeatable,
     * first wins; then `Themes = a,b` from settings.ini (commas:
     * ez2/portcfg.c cuts a line at its first ';' as a comment, so `a;b`
     * plays `a` alone), each a folder under the config directory's
     * themes/ (beside songs/); then THE HD PACK, last
     * - --hd DIR, else `hd/` beside the executable when it exists
     * (UPSCALING.md route C; tools/hdpack.py builds one). A theme only ever
     * overlays the game tree, and never in faithful mode (decision 2), where
     * nothing is registered at all. themes_register builds the list; what it
     * is built from is kept, for the test menu's THEME row to build again. */
    if (root)
        ez2_theme_set_root(root);
    if (!ez2_faithful()) {
        char hd[1024], probe[1024];
        int game_version = 0;

        /* THE DATA'S OWN VERSION NUMBER, for the cards' GameVersion gate:
         * what the title reads (system\title\common\version.ini,
         * GameVersion, through the game's profile loader). */
        if (root && ez2_vfs_resolve(root, "system\\title\\common\\version.ini",
                                    probe, sizeof probe))
            game_version = ez2_ini_int_at(probe, exe, "GameVersion", 0);

        g_theme_game_version = game_version;
        if (hd_arg)
            snprintf(hd, sizeof hd, "%s", hd_arg);
        else
            snprintf(hd, sizeof hd, "%s/hd", g_exe_dir[0] ? g_exe_dir : ".");
        if (hd_arg || ez2_vfs_subdirs(hd, probe, sizeof probe, 1) > 0)
            snprintf(g_theme_hd, sizeof g_theme_hd, "%s", hd);
        themes_register();
        /* THE INSPECTOR (platform/common/ezinspect.h): F12 on any screen,
         * or EZ2_INSPECT=1 from the start. A port tool, so never under
         * faithful mode. On a cabinet (run from a data folder) it watches
         * files only while its overlay is up: nobody edits there, and a
         * watch is stat()s on the game thread (PERF-REVIEW.md P2). */
        {
            const char *ins = getenv("EZ2_INSPECT");
            int asked = ins && ins[0] != '0';

            ezInspectEnable(root == root_here && !asked ? EZ_INSPECT_OVERLAY
                                                        : EZ_INSPECT_WATCH);
            if (asked)
                ezInspectToggle();
        }
    }
    /* NATIVE TEXT: --text DIR, else `text/` beside the executable (TEXT.md,
     * ez2/textspec.h) - the plain-text plates the port renders itself, at
     * the window's scale. `--text none` turns it off. --lang, EZ2_LANG or
     * Language= in settings.ini picks the strings file. */
    {
        const char *env_lang = getenv("EZ2_LANG");
        const char *lang = lang_arg ? lang_arg
                         : (env_lang && env_lang[0]) ? env_lang : g_cfg.language;
        int n = 0;

        if (text_arg)
            snprintf(g_text_dir, sizeof g_text_dir, "%s", text_arg);
        else
            snprintf(g_text_dir, sizeof g_text_dir, "%s/text", g_exe_dir[0] ? g_exe_dir : ".");
        /* a one-run override shows on the test menu's LANGUAGE row as what is
         * in force; g_cfg_saved keeps the file's own value */
        if (lang != g_cfg.language)
            snprintf(g_cfg.language, sizeof g_cfg.language, "%s", lang);
        if ((!text_arg || strcmp(text_arg, "none") != 0) && !ez2_faithful())
            n = text_manifest_load(lang);
        if (n)
            printf("native text: %d plates from %s%s%s\n", n, g_text_dir,
                   lang && lang[0] ? ", language " : "", lang && lang[0] ? lang : "");
    }
    /* USER SONGS: --songs DIR, else the config directory's `songs/` when it
     * exists (usersongs.h; the packages tools/bmson2ez.py writes). */
    {
        char songs_dir[2048];

        if (songs_arg)
            snprintf(songs_dir, sizeof songs_dir, "%s", songs_arg);
        else if (ez2_cfgdir())
            snprintf(songs_dir, sizeof songs_dir, "%s/songs", ez2_cfgdir());
        else
            songs_dir[0] = 0;
        /* No user songs in faithful mode: the CUSTOM bank is the port's
         * own, and with it the wheel's first tab read CUSTOM where the
         * original's reads OTH (tools/oracle, 2026-09-08). */
        if (songs_dir[0] && !ez2_faithful()) {
            char probe[2048];
            if (songs_arg || import_arg ||
                ez2_vfs_subdirs(songs_dir, probe, sizeof probe, 1) > 0) {
                ez2_usersongs_set_root(songs_dir);
                printf("user songs: %s\n", songs_dir);
            }
        }
        /* A bmson folder dropped into that root converts itself on the next
         * start (bmson.h); --import FOLDER converts one now and exits. */
        g_import_root = root;
        if (root) {
            ez2_usersongs_set_importer(import_bmson);
            ez2_usersongs_set_progress(import_progress, 0);
        }
        if (ez2_usersongs_root() && ez2_cfgdir()) {
            char index[2048];

            snprintf(index, sizeof index, "%s/songs.cache", ez2_cfgdir());
            ez2_usersongs_set_index(index);
        }
        if (!import_arg)
            ez2_usersongs_scan();       /* read while the rest starts up */
        if (import_arg) {
            char key[16];
            int n;

            if (!ez2_usersongs_root()) {
                fprintf(stderr, "ez2play: --import needs a --songs folder to write into\n");
                return 2;
            }
            n = import_bmson(import_arg, ez2_usersongs_root(), key, sizeof key);
            printf("import: %s\n", n ? "done" : "nothing converted");
            return n ? 0 : 1;
        }
    }

    if (!chart_path && song_arg && root && mode_arg) {
        ez2_songdb db;

        if (ez2_songdb_open_for_mode(root, mode_arg, exe, &db) == EZ2_SONGDB_OK) {
            order_by_allsong(root, mode_arg, exe, &db);
            const ez2_song_entry *e = ez2_songdb_find(&db, song_arg);
            ez2_song_chart ch[EZ2_SONGDB_STEPS];
            int k, want = ez2_songdb_tier_from_name(tier_arg), m;

            if (e && (k = ez2_songdb_charts(root, e, mode_arg, 1, ch,
                                            EZ2_SONGDB_STEPS)) > 0) {
                for (m = 0; m < k; m++)
                    if (want < 0 || ch[m].tier == want) {
                        snprintf(picked, sizeof picked, "%s", ch[m].path);
                        chart_path = picked;
                        break;
                    }
            }
            if (!chart_path)
                fprintf(stderr, "ez2play: no %s chart for '%s'%s%s\n", mode_arg,
                        song_arg, tier_arg ? " at tier " : "",
                        tier_arg ? tier_arg : "");
            ez2_songdb_free(&db);
        } else if (ez2_stage_chart(root, mode_arg, song_arg, 1, picked, sizeof picked)) {
            /* A RADIO MODE HAS NO SONG TABLE - its songs come in courses -
             * but a stage's name still names its chart: one stage of a
             * course played alone (EZ2SKIN's song video for a Radio run,
             * whose recording names the stage as its {song}). */
            chart_path = picked;
        } else {
            fprintf(stderr, "ez2play: no song table for mode '%s' under %s\n",
                    mode_arg, root);
        }
    }

    /* --select browses a mode's table instead of naming one chart, so the
     * "no chart" check below must not fire for it. WITHOUT --mode it is the
     * ARCADE LOOP: title, mode select, session, and back - the tables load
     * per chosen mode inside the loop. */
    if (select_mode) {
        if (!exe || !root) {
            if (getenv("EZ2_SKIP_IF_ABSENT")) {
                fputs("SKIP: --select needs --exe and --root\n", stdout);
                return 77;
            }
            fputs("ez2play: --select needs --exe and --root\n", stderr);
            return 2;
        }
        if (!mode_arg) {
            chart_path = "";
            goto tables_done;
        }
        if (ez2_songdb_open_for_mode(root, mode_arg, exe, &db) != 0) {
            /* THE RADIO MODES HAVE NO SONG TABLE BECAUSE THEY OFFER COURSES.
             * Refusing here is what made the only four-stage modes in the
             * game unplayable while ez2judge could already score them. */
            if (ez2_stageini_load(root, mode_arg, exe, &courses) ==
                EZ2_STAGEINI_OK && courses.count > 0) {
                have_courses = 1;
                /* --course names one outright; otherwise the channel select
                 * runs (under --auto it settles on the first after a beat,
                 * which keeps the scripted path deterministic AND on the
                 * screen). */
                if (course_arg) {
                    course = ez2_stageini_find(&courses, course_arg);
                } else {
                    /* No --course: the CHANNEL SELECT will pick once the
                     * renderer is up (this branch runs before
                     * ezPlatformInit; a screen here has nothing to draw
                     * with). The first course stands in until then. */
                    course = &courses.courses[0];
                    pick_channel = 1;
                }
                if (!course) {
                    fprintf(stderr, "ez2play: %s has no course '%s'\n",
                            mode_arg, course_arg);
                    ez2_stageini_free(&courses);
                    return 1;
                }
            } else {
                if (getenv("EZ2_SKIP_IF_ABSENT")) {
                    fputs("SKIP: no song table for that mode\n", stdout);
                    return 77;
                }
                fprintf(stderr, "ez2play: no song table for mode '%s' under "
                                "%s\n", mode_arg, root);
                return 1;
            }
        } else {
            order_by_allsong(root, mode_arg, exe, &db);
            have_db = 1;
        }
        chart_path = "";           /* the select screen supplies it per stage */
    }
tables_done:

    /* --test needs neither: it is the operator menu, and on the cabinet the
     * TEST button works with no credit and no song. */
    if (!test_menu && (!exe || !chart_path)) {
        /* Exit 77 is ctest's skip code: the game is not in this repository, so
         * a machine without it must not fail the suite. */
        if (getenv("EZ2_SKIP_IF_ABSENT")) {
            fputs("SKIP: EZ2_EXE / EZ2_CHART are not set\n", stdout);
            return 77;
        }
        fputs("usage: ez2play --exe UNPACKED.exe CHART.ez [--root ASSETS] "
              "[--auto] [--fast] [--speed N] [--frames N] [--shot PATH]\n"
              "       ez2play --exe UNPACKED.exe --root ASSETS --mode MODE "
              "--song KEY [--tier nm|hd|shd|ex]\n"
              "       ez2play --exe UNPACKED.exe --root ASSETS --mode MODE "
              "--select\n"
              "  --select runs the whole session: song select, play, result, "
              "repeat\n"
              "  --save / --name NNNNNNNN writes the result into the chart's "
              "top five\n"
              "  --keys FILE rebinds the keyboard; see port/ez2/keyconf.h\n"
              "  --plugin CMD  run CMD and write one JSON line per finished\n"
              "                stage to its stdin. See port/PLUGINS.md and\n"
              "                port/plugins/ez2rank.py. EZ2_PLUGIN also works.\n"
              "  --fake-card  F9 is a tap on the card reader, to try one without\n"
              "               (a real one: CardReader in settings.ini)\n"
              "  --log FILE  a copy of what it says, on disk. Automatic when\n"
              "              run from a data folder - nobody watches a console\n"
              "              on a cabinet - and off otherwise.\n"
              "  --bga / --no-bga override the operator ini's UseBackground\n"
              "  --list-points  print the flow file's points (screens/flow.ini)\n"
              "              and what may be done at each, and exit\n"
              "  --round N   a bare chart plays as the credit's stage N+1 (0 =\n"
              "              stage 1): what a dead gauge does depends on it\n"
              "  --test        opens the operator test menu (or press TEST, F1)\n"
              "  --update [check | install | back]   as the first argument: the UPDATES\n"
              "                page without a window\n"
              "  --audio-devices  list every playback device and ASIO "
              "driver, and exit\n"
              "  --audio-backend shared|exclusive|asio\n"
              "                shared    the system mixer, like anything else\n"
              "                exclusive the card outright - no mixer, no "
              "resampler\n"
              "                asio      an ASIO driver (Windows only)\n"
              "                the last two hold the device: nothing else can "
              "play, and\n"
              "                each falls back to shared rather than refusing "
              "to start\n"
              "  --audio-device DEV  which one - an id from --audio-devices, "
              "or part of\n"
              "                its name. Empty lets the backend choose\n"
              "  --audio-exclusive [DEV]  the old spelling of "
              "--audio-backend exclusive\n"
              "  --screen NAME the shot is for that screen, not the first one "
              "to reach\n"
              "                its shot point: title mode select result "
              "ranking name\n"
              "                channel course clip test\n"
              "  --start NAME  run that screen alone, round after round, until the "
              "window\n"
              "                closes: warning warningshort title mode modeintro "
              "gameover\n"
              "                ending test name, or any screens/NAME.ini "
              "(--mode picks the mode)\n"
              "  --shot-exit   quit as soon as the --shot is written\n"
              "  --shot-draws FILE  with the shot, the frame's textured quads as "
              "JSON lines\n"
              "                (texture, clip, corners) - the theme editor's hit "
              "boxes\n"
              "  --bga-out OUT.mp4 --ffmpeg PATH [--bga-fps N]  the stage's background, as\n"
              "                the classic screen lays it out, at half size and N (15)\n"
              "                frames a second of song time, piped into ffmpeg - EZ2SKIN's\n"
              "                preview of a recorded play's own video\n"
              "  --bga-full    ...at the canvas's own size instead of half\n"
              "  --bga-encode ARGS  ...with these ffmpeg arguments after the input\n"
              "                instead of the preview's x264\n"
              "  --speed N     the dial: a percent (50..999) or a multiplier under 50\n"
              "  --p2-speed N / --p2-note-style N / --p2-order OPT / "
              "--p2-black /\n"
              "  --p2-fader N / --p2-panel N / --p2-panel-skin N\n"
              "  --p2-chart FILE.ez / --p2-tier nm|hd|shd|ex (with --select)\n"
              "                player two's OWN set, in a two-player "
              "credit. Anything\n"
              "                not named here follows 1P, so a credit "
              "that names none\n"
              "                of them plays exactly as it did before "
              "they existed.\n"
              "  --speed-index 0..20 is CV2Mix's own rung (1x, 1.5x, 2x, quarters to 6x, 10x, 99x)\n"
              "  --order OPT sets the note order: RANDOM SRANDOM PS FR "
              "MRANDOM HRANDOM MIRROR MIRROR_A KEY SP\n"
              "  --order-seed N fixes the shuffle so a run repeats\n"
              "  --fader N     1 FADE OUT, 2 FADE IN, 3 BLINK (the select's "
              "fader row)\n"
              "  --panel N     1 REVERSE, 2 4D, 3 5D (the select's panel row)\n"
              "  --panel-skin N  the panel's look, 1 onwards (the select's own cycle)\n"
              "  --assist N    1 the turntable, 2 the pedal, 3 both, played for you\n"
              "  --background N  1 the Black panel, 2 that and no background "
              "(the select's BGA row)\n"
              "  the four below live in ~/.config/ez2port/settings.ini and "
              "on the TEST MENU's\n"
              "  PORT SETTINGS page; a flag here overrides the file for one "
              "run\n"
              "  --wide N      0 = 640x480, 1 = 854x480 16:9 anchored, "
              "2 = 4:3 in a 1440x1080 window\n"
              "  --fullscreen / --windowed\n"
              "  --scenes on|off  a theme's scenes behind its screens "
              "(SCENE-RENDERER.md; Scenes= in settings.ini)\n"
              "  --text DIR    the native-text manifest (default text/ beside the "
              "executable; none = off)\n"
              "  --lang XX     text/strings.XX.ini for its words (Language= in "
              "settings.ini)\n"
              "  --bga-mode M  cover | native | backdrop - what the PLAY "
              "background does with the width\n"
              "  --ui-mode M   bg | center | cover - what every OTHER screen "
              "does with it\n"
              "  (ez2judge --list prints a mode's songs)\n",
              stderr);
        return 2;
    }

    /* --- the platform outlives the chart ---------------------------------
     *
     * It used to be opened AFTER the chart parsed, which read better for a
     * one-shot tool and is wrong for a session: the select screen has to be
     * drawn before there is a chart to open at all. */
    if (!load_keys(exe))
        return 1;

    layout_apply();
    if (g_layout.gutter)
        printf("layout: Wide = %d, canvas %dx%d, window %dx%d, bga %s, ui %s\n",
               g_cfg.wide, g_layout.canvas_w, g_layout.canvas_h,
               g_layout.window_w, g_layout.window_h,
               ez2_portcfg_bga_name(g_cfg.bga_mode),
               ez2_portcfg_ui_name(g_cfg.ui_mode));

    if (!ezPlatformInit(g_layout.window_w, g_layout.window_h,
                        g_cfg.fullscreen)) {
        if (getenv("EZ2_SKIP_IF_ABSENT")) {
            fputs("SKIP: no platform (no display?)\n", stdout);
            return 77;
        }
        ezLogErrf("ez2play: platform init failed\n");
        return 1;
    }
    if (g_cfg_saved.fullscreen == EZ_FULLSCREEN_AUTO)
        g_cfg_saved.fullscreen = ezFullscreenAuto();
    if (g_cfg.fullscreen == EZ_FULLSCREEN_AUTO)
        g_cfg.fullscreen = ezFullscreenAuto();
    if (g_shot_draws)
        ezDrawListEnable(1);
    if (root)
        ezSetAssetRoot(root);
    /* the song list's titles made on a thread of their own (platform.h). Not
     * where a run counts frames and looks at one: there what a frame shows
     * may not hang on a thread. EZ2_PREFETCH=0|1 says it outright. */
    {
        const char *e = getenv("EZ2_PREFETCH");

        int on = e && e[0] ? e[0] != '0'
                           : frame_limit < 0 && !fast && !shot && !ez2_oracle_on();

        ezTexturePrefetchOn(on);
        warm_on(on);
        ahead_on(on);
    }
    g_window_up = 1;                  /* a conversion from here on draws */

    /* THE CABINET'S LAMPS. Nothing bound and no board is the normal case on a
     * PC and is not an error - the model still runs, so the channels are right
     * whether or not anything is listening. `ez2lights --list` is what finds a
     * board; scene/lights.h and ez2/lampcfg.h are the reasoning. */
    {
        int lamps = ez2_lights_open(0);

        if (lamps > 0)
            printf("lights: %d lamp%s on %d device%s\n",
                   lamps, lamps == 1 ? "" : "s",
                   ez2_lights_devices(),
                   ez2_lights_devices() == 1 ? "" : "s");
    }
    /* Before the device is opened, or it has no effect - which is also why
     * the settings page says this one takes the next launch. An EMPTY device
     * is fine now and means "let the backend choose": ALSA takes hw:0,0,
     * WASAPI the default endpoint, ASIO the first driver registered. It used
     * to be substituted here, which put a `hw:0,0` into the Windows path
     * where it means nothing. `--audio-devices` prints what this machine
     * actually has, for every backend it has one for. */
    /* Started before the first stage can finish and after the settings are
     * known, so `--plugin` and a future settings key land in the same place.
     * Failure here is not failure: ezPluginStart says so and returns 0. */
    if (!plugin_cmd)
        plugin_cmd = getenv("EZ2_PLUGIN");
    if (plugin_cmd && plugin_cmd[0])
        ezPluginStart(plugin_cmd);
    /* THE CARD READER'S WIRE is a second program, the one that came with this
     * one (tools/ez2reader.c). */
    {
        int reader = strcmp(g_cfg.card_reader, "off") != 0 && !ez2_faithful() &&
                     !export_arg;

        if (reader) {
            char dir[1024], prog[1100];
            const char *args[6];
            char fw[1100], keep[1024];
            FILE *have;
            char want[sizeof g_cfg.card_reader], *second;

            if (!ezExeDir(dir, sizeof dir))
                snprintf(dir, sizeof dir, ".");
#ifdef _WIN32
            snprintf(prog, sizeof prog, "%s/ez2reader.exe", dir);
#else
            snprintf(prog, sizeof prog, "%s/ez2reader", dir);
#endif
            /* ONE A READER, two at most: `auto` looks for both, and a list
             * names both (`COM3, COM4`). Which side each is on it says
             * itself (cards.c). */
            snprintf(want, sizeof want, "%s", g_cfg.card_reader);
            second = strchr(want, ',');
            if (second) {
                *second++ = 0;
                second += strspn(second, " ");
            } else if (strcmp(want, "auto") == 0) {
                second = want;
            }
            want[strcspn(want, " ")] = 0;
            args[0] = prog;
            args[1] = want;
            args[2] = "-";
            /* the reader's own program, when it came along: a reader with an
             * older one is given it */
            snprintf(fw, sizeof fw, "%s/reader60.bin", dir);
            args[3] = 0;
            have = fopen(fw, "rb");
            if (have)
                fclose(have);
            if (have && ez2_portcfg_path(keep, sizeof keep) && strpbrk(keep, "/\\")) {
                char *end = keep + strlen(keep);

                while (*end != '/' && *end != '\\')
                    end--;
                *end = 0;
                args[3] = fw;
                args[4] = keep;
                args[5] = 0;
            }
            reader = ezPluginStartArgs(args);
            if (reader && second && second[0]) {
                args[1] = second;
                if (second == want)
                    args[2] = "quiet";
                (void)ezPluginStartArgs(args);
            }
        }
        if (reader || fake_card || (plugin_cmd && plugin_cmd[0]) || g_cfg.phones)
            cards_open(root, fake_card, reader || (plugin_cmd && plugin_cmd[0]));
    }
    if (!export_arg)
        phones_open(root, exe);
    if (ezPluginRunning()) {
        char line[512];

        char ver[64];
        snprintf(ver, sizeof ver, "ez2play build %d%s%s%s", EZ2PORT_BUILD,
                 EZ2PORT_GIT[0] ? " " : "", EZ2PORT_GIT, EZ2PORT_DIRTY);
        if (ez2_plugin_msg_hello(line, sizeof line, ver))
            ezPluginSend(line);
    }

    /* A release asks whether a newer one is out - when somebody is here to
     * read the answer: not in a scripted run, nor a screen run alone. */
    if (g_cfg.update_check && !ez2_faithful() && !auto_play && !start_arg &&
        !export_arg && !test_menu && frame_limit < 0)
        ezUpdateCheck();

    ezAudioBackend(g_cfg.audio, g_cfg.audio_device);
    ezp_volume_apply();
    ezAudioToneSteep(g_cfg.tone_steep);
    master_apply(1);
    ezPerfOverlay(ez2_faithful() ? 0 : g_cfg.perf_overlay);
    ezSetVsync(g_cfg.vsync);
    ezSetHardSync(g_cfg.hard_sync);
    ezInputDebounce(g_cfg.debounce);
    ezInputReleaseDebounce(g_cfg.release_debounce);
    ezAudioInit();
    if (g_cfg.audio != EZ2_AUDIO_SHARED) {
        int live = ezAudioActiveBackend();

        /* WHAT ACTUALLY HAPPENED, not what was asked for. Every backend falls
         * back to shared rather than refusing to start, so the two differ
         * exactly when something went wrong - and that is the moment a line
         * saying so is worth having. */
        ezLogf("audio: %s\n",
               live == EZ2_AUDIO_ASIO
                   ? "ASIO - the driver's own buffer, no mixer in the path"
               : live == EZ2_AUDIO_EXCLUSIVE
                   ? "EXCLUSIVE - the card is ours, no system mixer in the path"
                   : "shared - the open failed, see the log above");
    }

    /* WHICH KEYS. The seam's channels are what the mode's .gds routes to lanes;
     * which physical key raises a channel is a preference, and this is where a
     * player states it. See ez2/keyconf.h for why the two are separate. */
    {
        /* Static so the test menu's INPUT page can show which physical key
         * each channel ended up on - the one thing a remap page has to be
         * able to answer. */
        static ez2_keyconf kc;
        int ch, bad = 0, rc, keys_arg;

        ez2_keyconf_defaults(&kc);
        g_keyconf = &kc;
        /* WHERE A REMAP LIVES. --keys names the file; without one the port's
         * own config path is both loaded and saved to, so a rebind made in
         * the test menu survives the next launch. Absent is not an error -
         * the built-in defaults stand. */
        keys_arg = keys_path != 0;
        if (keys_path)
            snprintf(g_keys_path, sizeof g_keys_path, "%s", keys_path);
        else if (keys_default_path(g_keys_path, sizeof g_keys_path))
            keys_path = g_keys_path;
        if (keys_path) {
            rc = ez2_keyconf_load(keys_path, &kc, &bad);
            /* A MISSING FILE IS ONLY NEWS WHEN IT WAS ASKED FOR. The default
             * path does not exist until the test menu's rebind page writes
             * one, so complaining about it would be a warning on every
             * ordinary launch. An explicit --keys still reports. */
            if (rc < 0 && keys_path == g_keys_path && !keys_arg)
                ;                                    /* the ordinary case */
            else if (rc == EZ2_KEYCONF_ABSENT)
                fprintf(stderr, "ez2play: no key config at %s - using the "
                                "defaults\n", keys_path);
            else if (rc < 0)
                fprintf(stderr, "ez2play: %s could not be read\n", keys_path);
            else if (bad)
                fprintf(stderr, "ez2play: %s line %d names no channel\n",
                        keys_path, bad);
        }
        for (ch = 0; ch < EZ2_KEY_CHANNELS; ch++) {
            const char *ptrs[EZ2_KEY_ALTS];
            int a, got;

            for (a = 0; a < kc.count[ch]; a++)
                ptrs[a] = kc.names[ch][a];
            for (a = 0; a < kc.count[ch]; a++)
                if (!ezControlNameValid(ptrs[a]))
                    fprintf(stderr, "ez2play: %s: no key is called \"%s\"\n",
                            ez2_keyconf_channel_name(ch), ptrs[a]);
            got = ezBindControls(ch, ptrs, kc.count[ch]);
            if (got == 0 && kc.count[ch] > 0)
                fprintf(stderr, "ez2play: %s is now unbound\n",
                        ez2_keyconf_channel_name(ch));
        }
        /* THE TWO TURNTABLES. Devices have to be open before a binding can
         * name one, and hot-plug re-resolves after this, so a controller
         * plugged in later still lands. */
        ezPadRescan();
        for (ch = 0; ch < EZ2_KEY_ANALOGS; ch++) {
            if (!kc.analog[ch][0])
                continue;
            if (!ezBindAnalog(ch, kc.analog[ch]))
                fprintf(stderr, "ez2play: %s: \"%s\" is not a turntable "
                                "binding\n",
                        ez2_keyconf_analog_name(ch), kc.analog[ch]);
        }
        {
            EzPadDevice pads[8];
            int np = ezPadDevices(pads, 8);

            if (np > 0) {
                int q;

                printf("pads: %d device%s\n", np, np == 1 ? "" : "s");
                for (q = 0; q < np; q++)
                    printf("  %s  %s  (%d buttons, %d axes, %d hats)\n",
                           pads[q].key, pads[q].name, pads[q].buttons,
                           pads[q].axes, pads[q].hats);
            }
        }
    }

    /* The real font if the game tree has it, the 3x5 fallback otherwise. Both
     * screens below assume 16px glyphs when it is there, which is why the
     * scale drops to 1. */
    if (root && ez2_font_load(root, &g_font)) {
        g_font_ok = 1;
        ezSetTextFont(font_decode, &g_font);
    }

    /* --test goes straight to the operator menu, which is what the TEST
     * button does from anywhere on the cabinet. It needs no game data - but
     * it does need the platform up and the font chosen, so it sits here
     * rather than beside the argument parsing. */
    /* THE CREDIT COUNTER, before any screen reads it. `need` is the
     * operator's CreditCoins (Obj40C180's reader @0x418c90 path, read at
     * src/obj40c180.cpp:274; 0 = free play). `have` starts from the
     * bookkeeping file's "Coins" (readBookkeeping @0x415070,
     * .\EZ2DJ1st\bookkeeping.ini) when there is one; the shipped tree
     * carries none, so it starts at zero and the first coin or SERVICE
     * pulse is what makes START live - the cabinet's own rule. The test
     * menu's GAME OPTION page (ez2/portcfg.h's CreditCoins) is over the
     * operator ini when it has been set there - applied HERE, before the
     * latch below, which must see the price the game will really ask. */
    ez2_credit_init(&g_credit,
                    g_cfg.coins >= 0
                        ? g_cfg.coins
                        : ez2_operator_ini_int(root, exe, "CreditCoins", 0),
                    read_bookkeeping_coins(root));
    /* SEED THE FREE-PLAY LATCH. A cabinet's counter has been pulsed at
     * least once in its life and its bookkeeping file remembers it, so on
     * the cabinet START simply works at need == 0. A PC tree has no such
     * file, and the owner found START dead until SERVICE (F2) was pressed
     * once (2026-09-03). So with no bookkeeping and free play configured
     * the latch starts closed, as it is on any machine that has ever seen a
     * coin; a coin-mode operator keeps the real rule. */
    ez2_credit_seed_free_play(&g_credit);
    {
        char vpath[2048];

        if (ez2_vfs_resolve(root, "system\\title\\common\\version.ini",
                            vpath, sizeof vpath))
            g_game_version = ez2_ini_int_at(vpath, exe, "GameVersion", 0);
        if (EZ2PORT_BUILD > 0 && !ez2_faithful())   /* the result's ver.str shows the build too */
            g_game_version = EZ2PORT_BUILD;
    }
    g_adv_sound = ez2_operator_ini_int(root, exe, "AdvSound", 1);
    /* The test menu's GAME OPTION page, as the port keeps it (ez2/portcfg.h):
     * over the operator ini when it has been set there (its CreditCoins:
     * at the counter, above). */
    if (g_cfg.adv_sound >= 0)
        g_adv_sound = g_cfg.adv_sound;

    /* EZ2_NAME_DEMO=<score> runs the name entry on its own for the --mode
     * given, with that session score - the screen is otherwise only
     * reachable through a played stage, which a headless check cannot type
     * through (this is how the ranking column behind the frame was
     * verified, 2026-09-03). */
    if (getenv("EZ2_NAME_DEMO") && root) {
        char nm[EZ2_RANK_NAME + 1] = "ROGA";

        run_name_entry(root, mode_arg ? mode_arg : "5KeyMix", 0, -1, nm, sizeof nm,
                       atol(getenv("EZ2_NAME_DEMO")), frame_limit, shot);
        printf("name entry: %s\n", nm);
        ezUpdateClose();
        ezPlatformShutdown();
        return 0;
    }
    /* --start SCREEN: that one screen on its own, round after round, until
     * the window closes - the theme editor's "launch here" (ez2edit's
     * Screen panel, EZ2EDIT-ROADMAP.md 7), so an author sees a manifest edit land
     * without playing up to the screen. --screen/--shot/--shot-exit still
     * apply, so a headless shot of any of these is one command. */
    /* --export-skin SCREEN --out DIR: the classic screen as the pieces an
     * EZ2SKIN project is built from (skinexport.c, SKIN-EDITOR-ROADMAP.md C) */
    if (export_arg) {
        rc = skin_export(root, mode_arg ? mode_arg : "5KeyMix", export_arg,
                         out_arg ? out_arg : "classic-skin");
        ezUpdateClose();
        ezPlatformShutdown();
        ezLogClose();
        return rc;
    }
    if (start_arg) {
        rc = run_start_screen(root, exe, start_arg, mode_arg ? mode_arg : "5KeyMix",
                              frame_limit, shot, auto_play, fast);
        ezUpdateClose();
        ezPlatformShutdown();
        ezLogClose();
        return rc;
    }
    if (test_menu) {
        visit_test_menu(root, exe, frame_limit, shot);
        credit_plate_free();
        timefont_free();
        ezUpdateClose();
        ezPlatformShutdown();
        ezLogClose();
        return 0;
    }

    {
        PlayOpts o;
        PlayResult res;
            int played = 0;

        o.exe = exe; o.root = root; o.chart_path = chart_path;
        o.shot = shot; o.player = player; o.rank_key = 0; o.bga = want_bga;
        o.bga_off = bg_row == 2;
        o.auto_play = auto_play; o.fast = fast; o.save = save;
        o.frame_limit = frame_limit;
        o.table_level = 0;
        o.catch_skin = o.catch_player = -1;
        o.catch_turn = 0;
        o.players = players;
        o.p2_chart_path = p2_chart;
        o.p2_name = 0;
        o.mode_name = mode_arg;
        o.round = round_arg;

        /* PLAYER ONE'S SET IS THE COMMAND LINE'S, on top of the defaults -
         * which are a transcription of what the port did before any of this
         * existed, so an option nobody named plays exactly as it always has.
         * Player two's is whatever --p2-* said and UNSET everywhere else. */
        ez2_player_opts_defaults(&o.opts[0]);
        o.opts[0].speed_pct      = speed_pct;
        o.opts[0].speed_index    = speed_index;
        o.opts[0].order          = order_opt;
        o.opts[0].order_seed     = order_seed;
        o.opts[0].order_seed_set = order_seed_set;
        o.opts[0].note_style     = note_style;
        o.opts[0].black          = black || (!select_mode && bg_row > 0);
        o.opts[0].fader          = fader;
        o.opts[0].panel          = panel;
        o.opts[0].auto_assist    = assist;
        o.opts[1] = p2opts;

        if (!select_mode) {
            reset_chart_state();
            g_screen = "play"; trace_screen();
            rc = play_chart(&o, &res);
        } else {
          /* THE ARCADE LOOP. With --mode the old contract holds: one session
           * in that mode. Without it, the flow is the cabinet's own - title,
           * mode select, session, and back to the title - with the chosen
           * mode's tables loaded per round. */
          int warned = 0;

          scene_warm_theme();
          ezPlatformRestartEnable(!mode_arg);
          for (;;) {
            const char *smode = mode_arg;
            char mode_buf[24];
            int to_menu = 0;
            SelectOpts panel_opts;   /* what the credit's option layer holds */

            /* EVERY ROUND STARTS CLEAN, however the last one ended. And here
             * the operator's quick restart (ezPlatformRestartEnable) has
             * arrived: until it is taken every screen hears a stop, and the
             * `restarting` tests below turn that into a new title round. */
            if (!mode_arg) {
                if (have_db) {
                    cards_rank(0, 0, 0);
                    ez2_songdb_free(&db);
                }
                if (have_courses)
                    ez2_stageini_free(&courses);
                have_db = have_courses = 0;
                course = 0;
                switch (ezPlatformRestartTake()) {
                case EZ_RESTART_TITLE:
                    puts("arcade: restarted to the title");
                    break;
                case EZ_RESTART_TESTMENU:
                    puts("arcade: to the test menu");
                    to_menu = 1;
                    break;
                }
            }

            /* EVERY CREDIT'S LAYER starts at the command line's options -
             * not at o.opts, which still holds the last credit's here - on
             * the channel select in the radio modes, else the song select. */
            memset(&panel_opts, 0, sizeof panel_opts);
            panel_opts.order      = order_opt;
            panel_opts.note_style = note_style;
            panel_opts.fader      = fader;
            panel_opts.panel      = panel;
            panel_opts.auto_assist = assist;
            panel_opts.bga        = bg_row >= 0 && bg_row < 3 ? bg_row : 0;
            panel_opts.p2         = p2opts;
            panel_opts.p2_bga     = -1;

            cards_credit(mode_arg != 0);        /* the last credit's card is out */
            if (to_menu)
                visit_test_menu(root, exe, auto_play ? 60 : frame_limit, shot);
            if (!mode_arg) {
                int titled;

                /* NO START YET: the attract volume, from the boot warning
                 * on (AttractVolume; the title sets it again each round). */
                ezp_attract(1);
                /* Once per process, before the first title: runGame's
                 * `if (m_f18 == 1)` round (ez2acapp.cpp:163). */
                if (!warned) {
                    warned = 1;
                    ezLogf("load: started in %.0f ms\n", ezTimeMsF());
                    /* A THEME MAY SKIP A SCREEN (flow.c, MODDING.md 5.2 R1):
                     * here and at every skippable point below, the screen
                     * does not run and what it would decide comes from the
                     * skip. Faithful mode never skips. */
                    if (!flow_skip(0, 0, "warning") &&
                        !run_warning(root, auto_play ? 60 : frame_limit, shot)) {
                        if (ezPlatformRestarting())
                            continue;
                        break;
                    }
                }
                g_p2_join = 0;   /* each credit starts one-player; the title seats a second */
                g_seat = 0;
                ezInputSeat(0);
                ezInputSolo(EZ_SOLO_OFF);   /* the title takes either START */
                /* AND EVERY CREDIT STARTS FROM THE DEFAULT OPTIONS. The
                 * select seeds its panel from o.opts and the stage writes
                 * the panel's choices back (main.c, both directions), which
                 * is right WITHIN a credit - the original keeps the option
                 * words across its three stages - but the block was seeded
                 * once per process, so the next credit inherited the last
                 * player's skin, note style and order ("between credits
                 * settings are saved even though they should reset", the
                 * owner, cabinet 2026-09-12). The title's ctor @0x44e9b0
                 * zeroes the option globals; this is that. */
                ez2_player_opts_defaults(&o.opts[0]);
                o.opts[0].speed_pct      = speed_pct;
                o.opts[0].speed_index    = speed_index;
                o.opts[0].order          = order_opt;
                o.opts[0].order_seed     = order_seed;
                o.opts[0].order_seed_set = order_seed_set;
                o.opts[0].note_style     = note_style;
                o.opts[0].black          = black;
                o.opts[0].fader          = fader;
                o.opts[0].panel          = panel;
                o.opts[0].auto_assist    = assist;
                o.opts[1] = p2opts;
                titled = run_title(root, exe, shot, auto_play, fast);
                cards_credit(titled == 1);
                ezInputSeat(g_seat);     /* the credit's side, for every screen after the title */
                /* AND THE OTHER SIDE IS NOBODY'S (ezInputSolo): from here a
                 * lone player's credit hears only their own panel - save
                 * the other START, which the mode select takes as a join. */
                ezInputSolo(g_p2_join ? EZ_SOLO_OFF : EZ_SOLO_JOIN);

                if (g_title_probe) {
                    rc = 0;
                    break;
                }
                if (!titled) {
                    if (ezPlatformRestarting())
                        continue;
                    break;
                }
                if (titled == 2) {
                    /* runGame's `code == 2`: the test screen, then a new
                     * title round. */
                    visit_test_menu(root, exe, auto_play ? 60 : frame_limit,
                                    shot);
                    continue;
                }
                if (titled == 3) {
                    /* `code == 3`: WarningShort, then a new title round. */
                    if (!flow_skip(0, 0, "warningshort") &&
                        !run_warning_short(root, auto_play ? 60 : frame_limit,
                                           shot)) {
                        if (ezPlatformRestarting())
                            continue;
                        break;
                    }
                }
                if (titled == 4 || (titled == 3 && demo_wait_frames() && !g_credit.have)) {
                    /* a minute and nobody: a song, and back to the title */
                    int out = run_demo(root, exe, want_bga, shot);

                    if (out == DEMO_P1_START || out == DEMO_P2_START)
                        g_title_start = out;
                    else if (out == DEMO_TEST && !ezPlatformRestarting())
                        visit_test_menu(root, exe, auto_play ? 60 : frame_limit, shot);
                }
                if (titled == 3 || titled == 4)
                    continue;
                g_credit.total_play += 1;    /* g_totalPlay++ (runGame) */
                ez2_usersongs_scan();        /* a song put in since the last */
                /* THE FLOW FILE'S INSERTS (flow.c): a custom screen after
                 * the title / before the mode select, with the credit new. */
                flow_new_credit();
                if (!flow_run(root, 0, 0, 1, "title", auto_play ? 60 : frame_limit, shot) ||
                    !flow_run(root, 0, 0, 0, "mode", auto_play ? 60 : frame_limit, shot)) {
                    if (ezPlatformRestarting())
                        continue;
                    break;
                }
                {
                    /* A SKIPPED MODE SELECT plays the skip's `mode` - unless
                     * the title seated two and that mode is one player's:
                     * then the screen runs, as nothing else can choose. */
                    const ez2_flow_insert *sk = flow_skip(0, 0, "mode");
                    ez2_mode sm = sk ? ez2_mode_from_name(sk->mode) : EZ2_MODE_UNKNOWN;

                    if (sk && g_p2_join && !mode_seats_two(sm)) {
                        printf("flow: %s is one player's - the mode select runs\n",
                               sk->mode);
                        sk = 0;
                    }
                    if (sk)
                        snprintf(mode_buf, sizeof mode_buf, "%s", ez2_mode_name(sm));
                    else if (mode_lead_allow(!transition_paced()),
                             !run_mode_select(root, mode_buf, sizeof mode_buf, shot,
                                              auto_play)) {
                        if (ezPlatformRestarting())
                            continue;
                        break;
                    }
                }
                smode = mode_buf;
                /* past the mode select nobody joins: a lone player's
                 * credit silences the whole of the other bank - unless the
                 * mode is played on both, when its menus are too */
                ezInputSolo(g_p2_join || menu_wide(smode) ? EZ_SOLO_OFF : EZ_SOLO_ALL);
                if (!flow_run(root, smode, 0, 1, "mode", auto_play ? 60 : frame_limit, shot)) {
                    if (ezPlatformRestarting())
                        continue;
                    break;
                }

                g_select_asked = ezTimeMsF();
                if (ez2_songdb_open_for_mode(root, smode, exe, &db) ==
                    EZ2_SONGDB_OK) {
                    double first = 0, all = 0;     /* as they are with no folder of added songs */
                    int fresh = 0, folders;

                    order_by_allsong(root, smode, exe, &db);
                    folders = ez2_usersongs_scan_times(&first, &all, &fresh);
                    ezLogf("load: %s, %d songs listed in %.0f ms; %d song folders looked at "
                           "in %.0f ms (all %.0f), %d read\n", smode, db.count,
                           ezTimeMsF() - g_select_asked, folders, first, all, fresh);
                    have_db = 1;
                } else if (ez2_stageini_load(root, smode, exe, &courses) ==
                               EZ2_STAGEINI_OK && courses.count > 0) {
                    /* A radio mode: the CHANNEL SELECT picks the course -
                     * the game's own step between the mode wheel and the
                     * stages. Backing out returns to the title. */
                    have_courses = 1;
                    course = 0;
                    cards_apply_opts(smode, &panel_opts);
                    if (!run_channel_select(root, smode, &courses, &course, &panel_opts,
                                            frame_limit, shot, auto_play) ||
                        !course)
                        continue;
                } else {
                    printf("(%s has no song table or courses here - back to "
                           "the title)\n", smode);
                    continue;
                }
            }

            {
            /* SELECT -> PLAY -> RESULT -> SELECT. The session loop.
             *
             * It does NOT imply --save. A cabinet writes the file on every
             * stage, but a tool that edits the player's game tree because
             * they looked at a menu is not the same thing - and it would make
             * the session's own smoke test leave records behind. */
            SelectState st;
            ez2_song_chart pick, pick2;     /* 2P's own, "" for 1P's */

            /* The deferred channel pick from the --mode path - the renderer
             * exists now. */
            if (pick_channel && have_courses) {
                const ez2_course *chosen = 0;

                g_p2_join = players >= 2;
                cards_apply_opts(smode, &panel_opts);
                if (run_channel_select(root, smode, &courses, &chosen, &panel_opts,
                                       frame_limit, shot, auto_play) && chosen)
                    course = chosen;
                pick_channel = 0;
            }
            /* The category-seeded PAGE the select browses; `db` stays the
             * full table it reseeds from. With --song the page falls back
             * to the whole table so the preselect always finds its song;
             * interactively it opens on category 0, the game's own start. */
            ez2_songdb page;

            memset(&st, 0, sizeof st);
            memset(&page, 0, sizeof page);
            st.charts_for = -1;
            st.rank_for = -1;
            st.songrank_for = -1;
            st.verbadge_for = -1;
            select_tabs_open(&st, &db, smode);
            /* THE TWO SETS THE SCREEN FILLS IN. 1P's is the command line's;
             * 2P's is UNSET wherever --p2-* said nothing, which is what makes
             * a credit where nobody opens the 2P panel behave exactly as it
             * did before the panel existed. */
            st.opts[0] = o.opts[0];
            st.opts[1] = o.opts[1];
            /* AND THE PANEL'S COUNTERS START WHERE THE OPTIONS DO, or where
             * the channel select left them: the select hands them back when
             * the stage begins, so a counter left at the memset's zero threw
             * its flag (`--note-style`, `--fader`) away. */
            select_opts_set(&st, &panel_opts);
            st.tier2 = p2_tier;
            st.fits_for = -1;
            st.bar_y = -1.0f;       /* the cursor bar snaps on first draw */
            st.sw_for = -1;         /* no disc latched yet */
            /* AND NEITHER IS THE BIG DISC. These two say WHICH cursor and
             * tier the loaded disc art belongs to, and the loader skips its
             * work when they already agree with the cursor - so left at the
             * memset's zero, with the cursor at zero too, the FIRST song
             * never loaded its art at all. The port drew the 64-pixel
             * discsmall thumb blown up to 176 instead, and only a cursor
             * move fixed it. Measured on play5k_hits: the original loads
             * `system\disc\<key>.bmp` on the select's first frame and the
             * port loaded it on none. */
            st.bigdisc_for = -1;
            st.bigdisc_tier = -1;
            for (i = 0; i < SELECT_CACHE; i++)
                st.rowtex[i].idx = -1;
            if (have_db)
                /* EZ2_SELECT_CAT=<0-based bank> opens the wheel on that
             * category - a screenshot hook, like EZ2_PANEL_DEMO. */
            {
                const char *sc = getenv("EZ2_SELECT_CAT");
                /* A MODE WITH NO CATEGORY PAGER TAKES THE WHOLE TABLE,
                 * IN ALLSONG ORDER. The ctor @0x435390 seeds the page from a
                 * category only for the modes that HAVE the strip -
                 * `if (f78 != 6 && f78 != 7 && f78 != 8 && f78 != 9 &&
                 * f78 != 0xc)` (../../src/songselectctor.cpp:894) - and the
                 * pager @0x4445c0 carries the same test, so CV2Mix never
                 * calls m435070 at all and its wheel is the entry table the
                 * ctor built from `stage.ini`'s ALLSONG.
                 *
                 * Opening it on the ALL bank instead put the wheel in the
                 * bank's own order, which for CV2 is not 1..99: measured on
                 * playcv2_hits, the original's first row is key "1" (7top,
                 * level 1) where the port's was key "92" (11ambit). The
                 * level column gives it away - CV2's "level" is the song
                 * NUMBER, so the original's wheel reads 1, 2, 3... down the
                 * screen. Passing -1 is seed_page's whole-table path. */
                int open_cat = song_arg ? -1
                             : (ez2_mode_from_name(smode) == EZ2_MODE_CV2 ? -1 : 0);

                if (sc && sc[0] && atoi(sc) >= 0 && select_tab_there(&st, atoi(sc))) {
                    open_cat = atoi(sc);
                    st.cat = open_cat;
                    st.strip_scroll = ez2_tabs_at(&st.tabs, open_cat);
                }
                seed_page(&db, smode, open_cat, &page);
                /* A CARD OPENS IT WHERE ITS PLAYER LEFT: on the last song of
                 * their last credit in this mode, in the category it was picked
                 * in, or in this one when it is no longer there (the owner,
                 * 2026-12-26). The original opens on the first song. */
                if (!song_arg && !(sc && sc[0])) {
                    int cat = 0, tries, at = -1;
                    const char *last = cards_last_song(smode, &cat);

                    if (!select_tab_there(&st, cat))        /* a level or a letter, in the short strip */
                        cat = EZ2_SONGDB_CAT_ALL;
                    for (tries = 0; last && at < 0 && tries < 2; tries++) {
                        int c = tries || open_cat < 0 ? open_cat : cat;

                        seed_page(&db, smode, c, &page);
                        for (i = 0; i < page.count && at < 0; i++)
                            if (strcmp(page.entries[i].key, last) == 0)
                                at = i;
                        if (at >= 0 && c >= 0) {
                            st.cat = c;
                            st.strip_scroll = ez2_tabs_at(&st.tabs, c);
                        }
                    }
                    if (at >= 0)
                        st.cursor = at;
                }
                /* the list starts now, behind the mode's intro */
                select_prefetch(&st, &page, &db, root, smode);
            }
            /* --song starts the cursor there AND plays it straight away, which
             * is what makes the whole chain runnable with nobody at the
             * keyboard. --tier picks which of its charts. */
            for (i = 0; song_arg && i < page.count; i++)
                if (strcmp(page.entries[i].key, song_arg) == 0) {
                    st.cursor = i;
                    break;
                }
            if (tier_arg && ez2_songdb_tier_from_name(tier_arg) >= 0)
                st.tier = ez2_songdb_tier_from_name(tier_arg);
            /* --frames bounds EACH STAGE here, not the session. Forcing -1
             * made a session unbounded, which is fine for a person and makes
             * it untestable: three full charts in real time is no smoke test.
             * The select screen keeps its own limit so it auto-advances. */
            o.shot = 0;

            /* THE FLOW IS ez2/session.c, NOT A LOOP WRITTEN HERE. It is the
             * mode runner @0x417670 as a state machine, so this drives it
             * rather than re-deciding when a session ends: three stages, a
             * retry that is replayed rather than spent, and game over on a
             * failed gauge from the threshold round on. The screens it asks
             * for that the port does not have yet are announced and skipped -
             * saying so beats pretending the step did not exist. */
            ez2_session sess;
            ez2_session_rules rules;
            char order[8][EZ2_STAGE_NAME];
            int  order_idx[8];
            /* The teardown @0x42e360 accumulates every stage's score into
             * the course summary; this is that number for the screens. */
            long session_score = 0;
            float carry_gauge = -1.0f;
            StageRec stage_rec[4];
            int stage_n = 0;
            int last_auto = 0, last_failed = 0;
            /* Placements waiting for the name-entry screen's name. */
            PendingName pending[8];
            int npending = 0;
            /* THE NAME ENTERED THIS CREDIT, carried stage to stage - the
             * original's g_savedName @0x4a8e8c / the player node's name
             * under its entered flag: a second placing stage opens its
             * entry with this name filled in (ranking.c). Empty until the
             * first entry confirms; the default `player` is only the name
             * a --save without any entry writes under. */
            char credit_name[EZ2_RANK_NAME + 1] = "";
            char credit_name2[EZ2_RANK_NAME + 1] = "";      /* 2P's */
            /* The PASSIVE screens (result, ranking, intro, outro, game
             * over) hold for a person and only briefly for --auto - an
             * unattended session should not sit through five timeouts a
             * stage. Their screenshots still fire, at the capped frame -
             * 180, past the result readouts' fade-in (result_1p.str's digit
             * cells are alpha 0 until frame 76..106 and the rank until 120)
             * and past tick 170, where a CV2 all-combo pays its bonus into
             * the score (result.c) - so an --auto shot of the result shows
             * the numbers, and an --auto CV2 run exercises the payment. */
            /* EZ2_AUTO_SITS=1: --auto waits as a person would (the tests) */
            int passive_limit = auto_play && !getenv("EZ2_AUTO_SITS")
                ? ((frame_limit >= 0 && frame_limit < 180) ? frame_limit : 180)
                : frame_limit;
            /* a picture asked of a later frame: the screen stays until then */
            if (auto_play && passive_limit == 180 && shot && g_shot_skip >= 170)
                passive_limit = g_shot_skip + 10;

            ez2_session_rules_default(&rules);
            {
                ez2_mode rm = ez2_mode_from_name(smode);

                rules.rank_at_end_only =
                    rm >= EZ2_MODE_5RADIO && rm <= EZ2_MODE_14RADIO;
                rules.cv2 = rm == EZ2_MODE_CV2;
                /* runMainGame's modes: the test menu ends the credit */
                rules.test_releases = rm != EZ2_MODE_CV2 &&
                                      rm != EZ2_MODE_CATCH &&
                                      rm != EZ2_MODE_SCRATCH;
                /* runRadioMix @0x416d60 has no round test at all: a code 3,
                 * or a code 2 with the fail flag up, is runGameOver at ANY
                 * stage (moderunner.cpp:1102-1109). */
                if (rules.rank_at_end_only)
                    rules.game_over_round = 0;
                /* AND A STAGE 2 OR 3 FAILED IS THE END OF THE CREDIT. The
                 * runners' test reads `g_elemCount >= 2` (@0x417702), which
                 * the port took as a 0-based round - stage 3 - and so let a
                 * death on stage 2 go on to stage 3. The cabinet's original
                 * ends the credit there: "there should be an instant fail on
                 * song 2 and 3 of a credit" (the owner, 2026-10-02, and
                 * 2026-09-12 before it - NEEDS-OWNER N). A stage 1 death
                 * still plays on, as measured.
                 *
                 * EXCEPT EZ2CATCH, which keeps the original's rule (the
                 * owner, 2026-10-03): runEz2Catch @0x4160e0 ends the credit
                 * on a stage 2 death only when stage 1 also died
                 * (g_1b2efb4, which the session latches as
                 * first_stage_death and which lowers this to 1); otherwise
                 * the credit goes on to stage 3 and only a stage 3 death is
                 * the game over (@0x41615a, `cmp ecx,2`). */
                else if (rm == EZ2_MODE_CATCH)
                    rules.game_over_round = 2;
                else
                    rules.game_over_round = 1;
            }
            /* HOW MANY STAGES COMES FROM THE MODE, not from a constant. The
             * Radio modes' descriptors say MaxBaseStage=4 where every other
             * one says 3, so a hardcoded three plays three stages of a
             * four-stage course and stops. */
            {
                ez2_gds gsd;
                if (ez2_gds_load_for_mode(root, smode, &gsd) == EZ2_GDS_OK &&
                    gsd.max_base_stage > 0)
                    rules.rounds = gsd.max_base_stage;
            }
            /* A COURSE'S LIST IS NOT ALWAYS ITS RUNNING ORDER. 233 of the
             * library's 239 list exactly MaxBaseStage entries; six list
             * between 51 and 90, and those are POOLS the game draws from with
             * rand() % n (InGame::pickDistinct @0x433cf0). Draw distinct
             * entries here for the same reason, rather than playing the first
             * four of ninety every time. */
            if (have_courses) {
                ez2_rng rng = EZ2_RNG_INIT;
                int k;

                /* The game reseeds `srand(time(0))` on every pickDistinct
                 * @0x433cf0, so a pool gives a different four each run. A
                 * fixed --seed makes that reproducible for a test without
                 * making it wrong for a player. */
                ez2_rng_seed(&rng, seed_arg ? (unsigned)atoi(seed_arg)
                                            : (unsigned)time(0));
                if (rules.rounds > (int)(sizeof order / sizeof order[0]))
                    rules.rounds = (int)(sizeof order / sizeof order[0]);
                if (course->stage_count < rules.rounds)
                    rules.rounds = course->stage_count;
                for (k = 0; k < rules.rounds; k++) {
                    int pick = k;
                    if (course->stage_count > rules.rounds) {
                        int tries;
                        for (tries = 0; tries < 64; tries++) {
                            int c = ez2_rng_below(&rng, course->stage_count), j;
                            for (j = 0; j < k; j++)
                                if (order_idx[j] == c) break;
                            if (j == k) { pick = c; break; }
                        }
                    }
                    order_idx[k] = pick;
                    snprintf(order[k], sizeof order[k], "%s",
                             course->stage[pick]);
                }
                printf("course %s (%d stages listed, playing %d)\n",
                       course->key, course->stage_count, rules.rounds);
            }

            ez2_session_begin(&sess, &rules);
            carry_gauge = -1.0f;
            stage_n = 0;
            memset(stage_rec, 0, sizeof stage_rec);
            if (mode_arg)
                /* --mode: no title to seat a second side - unless the
                 * command line asks for two players, which is that
                 * credit: both seated, as the ranking board's two
                 * columns and the stage's two fields both read it */
                g_p2_join = players >= 2;

            /* NO INTRO BEFORE THE FIRST SONG SELECT. runModeIntro @0x416020
             * is called only after a result, on g_1b2ea34 (a first-stage
             * death) or a 2P condition (moderunner.cpp:893); what a player
             * sees on the way in is the mode select's own confirm hold
             * (SCREEN-AUDIT.md 2.4, 9.F2). The session's MODE_INTRO step is
             * where it runs. */

            rc = 0;
            for (;;) {
                ez2_session_step step = ez2_session_next(&sess);
                ez2_session_outcome out;

                if (step == EZ2_STEP_DONE)
                    break;
                memset(&out, 0, sizeof out);

                switch (step) {
                case EZ2_STEP_SONG_SELECT:
                    /* THE SELECT IS RE-CREATED PER STAGE in the original, so
                     * its ctor re-reads every ranking file. The port keeps
                     * one SelectState across the session; drop the two
                     * ranking caches so the stage just played shows up on
                     * the panel without scrolling away and back (the owner,
                     * 2026-09-03). */
                    st.rank_for = -1;
                    st.songrank_for = -1;
                    st.verbadge_for = -1;
                    cards_apply(smode, &st);
                    if (have_db)
                        cards_rank(smode, exe, &db);
                    if (have_courses) {
                        /* A course fixes the running order at the channel
                         * select (a POOL course drew its four at session
                         * start, as pickDistinct @0x433cf0 does). From the
                         * second stage on the runner shows the channel's
                         * eyecatch with the stage plate instead of any
                         * select (moderunner.cpp:1093-1099). */
                        int r = ez2_session_stage(&sess) - 1;

                        if (course && r >= 1 && r < rules.rounds &&
                            !flow_skip(smode, r + 1, "eyecatch") &&
                            !run_eyecatch(root, smode, course->key, r + 1,
                                          passive_limit, shot))
                            out.quit = 1;
                        if (r < 0 || r >= rules.rounds ||
                            !ez2_stage_chart(root, smode, order[r], 1,
                                             pick.path, sizeof pick.path)) {
                            fprintf(stderr, "ez2play: no chart for stage '%s'\n",
                                    r >= 0 && r < rules.rounds ? order[r] : "?");
                            out.quit = 1;
                        }
                    } else if (song_arg) {
                        /* the preselected first stage */
                        int k;
                        select_refresh(&st, &page, root, smode, 0);
                        select_tier_tick(&st);
                        select_tier_tick(&st);   /* EX -> HD -> NM settles */
                        pick.path[0] = 0;
                        for (k = 0; k < st.chart_count; k++)
                            if (st.charts[k].tier == st.tier_chart) {
                                pick = st.charts[k];
                                break;
                            }
                        song_arg = 0;
                        if (!pick.path[0])
                            out.quit = 1;
                    } else if (!flow_run(root, smode, ez2_session_stage(&sess), 0,
                                         "select", passive_limit, shot) ||
                               !run_select(&page, &db, root, smode, &st, &pick,
                                           frame_limit, shot, auto_play,
                                           ez2_session_stage(&sess),
                                           ez2_session_rounds(&sess)) ||
                               !flow_run(root, smode, ez2_session_stage(&sess), 1,
                                         "select", passive_limit, shot)) {
                        out.quit = 1;
                    }
                    pick2.path[0] = 0;
                    if (!have_courses && !out.quit && select_two_tiers(smode)) {
                        int k, t2;

                        select_pairs_tick(&st, smode, 1);
                        t2 = select_tier2(&st);
                        for (k = 0; k < st.chart_count; k++)
                            if (t2 != st.tier_chart && st.charts[k].tier == t2)
                                pick2 = st.charts[k];
                    }
                    ahead_stop();
                    break;

                case EZ2_STEP_MAIN_GAME:
                    select_prefetch_stop();
                    /* The next select takes the mode's plate over, and the
                     * result's voice, when songs are picked from one. Said
                     * here: a stage lost has no result on the way. */
                    mode_lead_allow(have_db && !have_courses && passive_limit < 0 &&
                                    !ez2_faithful() && !transition_paced() &&
                                    ez2_mode_from_name(smode) != EZ2_MODE_CV2 &&
                                    ez2_session_stage(&sess) < rules.rounds &&
                                    !screen_has_skin("interlude.ini") &&
                                    !screen_has_skin("modeintro.ini"));
                    printf("stage %d of %d: %s\n", ez2_session_stage(&sess),
                           ez2_session_rounds(&sess), pick.path);
                    o.chart_path = pick.path;
                    o.p2_chart_path = pick2.path[0] ? pick2.path : 0;
                    if (o.p2_chart_path)
                        printf("  2P's own: %s\n", pick2.path);
                    o.opts[0] = st.opts[0];
                    o.opts[1] = st.opts[1];
                    o.opts[0].order = st.order;   /* the in-select choice */
                    o.opts[0].auto_assist = st.opt_auto;
                    /* AND THE NOTE SKIN. st->opt_a4 is g_37dcea4, which FX3
                     * cycles 0..11 on the option panel's first page, and
                     * update2 @0x446540 hands to g_1b2ea30 at stage start
                     * (src/songselectupdate2.cpp:1321). g_1b2ea30 is what
                     * picks which of a Track's twelve ;-separated
                     * NoteAniTexture prefixes loads (loadGdsItem @0x427820:
                     * `if (n >= g_1b2ea30) n = g_1b2ea30;` then walk that
                     * many). The port cycled the counter and read it only
                     * for the option readout, so the note skin never
                     * changed while the PANEL skin - a different option,
                     * on the pedal - did. */
                    o.opts[0].note_style = st.opt_a4 % 12;
                    /* AND THE REST OF WHAT THE PUBLISH READS (ez2/optword.h):
                     * the fader and panel rows, page two. They were cycled
                     * and drawn on the panel and dropped here. */
                    o.opts[0].fader = st.opt_c8;
                    o.opts[0].panel = st.opt_ee4;
                    /* THE BACKGROUND ROW, 0 on / 1 BLACK / 2 off (g_37dced0).
                     * Both of the last two put `_black_` in the panel's file
                     * name (update2 @0x446540:444-457); 2 also drops
                     * g_1b2ef40, which bgload reads. The original has one row
                     * for the machine. 2P's own is the port's: it picks
                     * 2P's panel, which follows 1P's until it is touched, and
                     * the one background is off when either side says so. */
                    o.bga_off = st.opt_bga == 2 ||
                                ((players >= 2 || g_p2_join) && st.p2_bga == 2);
                    if (st.opt_bga > 0 &&
                        ez2_mode_from_name(smode) != EZ2_MODE_CATCH)
                        o.opts[0].black = 1;
                    printf("options: %s, note skin %d, auto %d, fader %d, panel %d, "
                           "panel skin %d, background %d\n",
                           ez2_order_option_name((ez2_order_option)st.order),
                           st.opt_a4, st.opt_auto, st.opt_c8, st.opt_ee4,
                           g_mix_style + 1, st.opt_bga);
                    if (players >= 2 || g_p2_join)
                        printf("options, 2P (-1: as 1P): %d, note skin %d, fader %d, "
                               "panel %d, panel skin %d, background %d\n",
                               st.opts[1].order, st.opts[1].note_style, st.opts[1].fader,
                               st.opts[1].panel, g_mix_style2 < 0 ? -1 : g_mix_style2 + 1,
                               st.p2_bga);
                    if (ez2_mode_from_name(smode) == EZ2_MODE_CATCH) {
                        /* EZ2CATCH'S OWN PAGES (inputEZ2Catch @0x43a150).
                         * Page two's 4D is g_1b2ef60, which the catch
                         * director turns into the same flag 6 the keys
                         * panel's 4D sets (maingame.cpp:409); its reverse
                         * is the paddle's, not the screen's. Its pedal
                         * counter is the BGA, with the cover for its BLACK
                         * (g_catch_overlay) and the same OFF (above). */
                        o.catch_skin   = st.opt_catchskin;
                        o.catch_player = st.opt_catcher;
                        o.catch_turn   = st.opt_turn;
                        o.opts[0].panel = st.opt_c4d ? 2 : 0;
                    }
                    if (ez2_mode_from_name(smode) == EZ2_MODE_CV2) {
                        /* CV2MIX'S FOUR DIALS ARE THE SAME GLOBALS under
                         * other cells: efR is g_37dcecc (the arrangement -
                         * 1 publishes word 3, RANDOM), efSpeed g_37dcef8
                         * (the rung, update2 :1297), efnote g_37dcea4. Only
                         * the dials were ever read back; the stage got the
                         * 5Key page's counters, which CV2 never shows. */
                        o.opts[0].order       = st.cv2_r ? EZ2_OPT_RANDOM
                                                         : EZ2_OPT_NONE;
                        o.opts[0].speed_index = st.cv2_speed;
                        o.opts[0].note_style  = st.cv2_note;
                        o.opts[0].fader = 0;
                        o.opts[0].panel = 0;
                        /* sub-mode 8 has no note skin, 2P's either */
                        if (st.cursor >= 0 && st.cursor < page.count &&
                            page.entries[st.cursor].kind == 8)
                            o.opts[1].note_style = -1;
                    }
                    o.players    = (players >= 2 || g_p2_join) ? 2 : 1;
                    o.round      = ez2_session_stage(&sess) - 1;
                    /* The session's mode, which the play loop's 7-key and
                     * 14-key input rules key on; without it they read the
                     * --mode flag, absent in a session, and every effector
                     * press became a gesture (2026-09-08, tools/oracle). */
                    o.mode_name  = smode;
                    o.rank_key   = have_courses ? order[ez2_session_stage(&sess) - 1]
                                                : page.entries[st.cursor].key;
                    o.defer_rank = 1;
                    cards_boosts(&o.bass, &o.treble);
                    o.gauge_in   = carry_gauge;
                    o.table_level = pick.level;
                    reset_chart_state();
                    if (!flow_run(root, smode, ez2_session_stage(&sess), 0, "play",
                                  passive_limit, shot))
                        out.quit = 1;
                    g_screen = "play"; trace_screen();
                    flow_overlay_begin(root, smode, ez2_session_stage(&sess), "play");
                    played = play_chart(&o, &res) == 0;
                    if (played && res.played) {
                        if (!o.auto_play)
                            phones_result(&res);
                        cards_stage(smode, &st, &res,
                                    have_courses ? 0 : page.entries[st.cursor].key);
                        if (have_db && !have_courses && !o.auto_play)
                            cards_rank_play(smode, exe, &db, page.entries[st.cursor].key,
                                            pick.path, pick2.path, &res);
                        if (!o.auto_play && !res.quit)
                            playlog_result(&res, page.entries && !have_courses ? page.entries[st.cursor].key : o.rank_key);
                    }
                    screen_overlay_end();
                    if (!out.quit &&
                        !flow_run(root, smode, ez2_session_stage(&sess), 1, "play",
                                  passive_limit, shot))
                        out.quit = 1;
                    /* The result's LV plate shows the SONG TABLE's
                     * difficulty - the number the select screen prints -
                     * not the chart .ini's [General] Level. Measured
                     * 2026-09-08 (tools/oracle): the original's 5KeyMix
                     * result read 2 for 11stargazer, where the .ini says 1
                     * and the table says 2. */
                    if (played && pick.level > 0)
                        res.level = res.level2 = pick.level;
                    if (played && pick2.path[0] && res.tier2 != res.id.tier)
                        res.level2 = pick2.level;
                    if (!played && have_courses) {
                        /* A COURSE'S CHART IS FIXED - the running order was
                         * drawn at the channel select - so asking for the
                         * round again loads the same file and fails the same
                         * way, for ever (S3). End the session, as a course
                         * chart that is missing outright already does. The
                         * original has no such case: its charts are shipped
                         * with it. */
                        fprintf(stderr, "ez2play: course chart '%s' could not "
                                "be played - ending the course\n", pick.path);
                        out.quit = 1;
                    } else if (!played) {
                        /* An unreadable chart is not a played stage. Ask for
                         * the round again rather than burning one - the
                         * song select comes back, and another song can be
                         * picked. */
                        out.game_code = EZ2_GAME_RETRY;
                    } else if (res.quit) {
                        out.quit = 1;        /* ESC or the window closed */
                    } else {
                        out.game_code = EZ2_GAME_STAGE_END;
                        /* g_1b2ea28 is m4204b0 @0x4204b0's raise: with
                         * two players on the field only BOTH gauges dead
                         * raise it - one survivor keeps the session going
                         * to both results. */
                        out.failed = ez2_score_game_over(
                            &res.sc, res.duo ? &res.sc2 : 0);
                        last_failed = out.failed;
                        last_auto = res.auto_assist;
                        session_score += res.sc.score;
                        if (stage_n < 4) {
                            StageRec *sr = &stage_rec[stage_n++];
                            /* Player one's own notes: in two-player
                             * total_notes counts both fields. */
                            long n1 = res.duo ? res.t1 : res.total_notes;
                            double rt = ez2_score_rate(&res.sc, n1);

                            sr->score = res.sc.score;
                            sr->rate10 = (int)(rt * 10.0);
                            sr->max_combo = (int)res.sc.max_combo;
                            sr->failed = res.sc.failed;
                            /* g_1b2f070[stage]: the result ctor writes it
                             * for ONE player outside CV2 only (resultctor
                             * .cpp:1188-1213), by ez2_score_all_combo. */
                            {
                                ez2_mode am = ez2_mode_from_name(smode);

                                sr->allcombo = !res.duo && am != EZ2_MODE_CV2 &&
                                    ez2_score_all_combo(&res.sc, n1,
                                        am >= EZ2_MODE_5RADIO &&
                                        am <= EZ2_MODE_14RADIO);
                            }
                            sr->grade = ez2_score_grade(&res.sc, n1);
                            snprintf(sr->stem, sizeof sr->stem, "%s",
                                     res.rank_key);
                        }
                        /* Modes 6..9 carry the gauge (stagesetup.cpp:262). */
                        {
                            ez2_mode gm = ez2_mode_from_name(smode);

                            carry_gauge = (gm >= EZ2_MODE_5RADIO &&
                                           gm <= EZ2_MODE_14RADIO && !res.sc.failed)
                                              ? res.sc.gauge : -1.0f;
                        }
                        /* A placed stage runs the name entry (m456870
                         * @0x456870); whether its name is then WRITTEN is
                         * --save's business, below. */
                        /* NOT AFTER A DEATH. RankingDirector::update2
                         * @0x45bc30 opens with `if (g_1b2ea28 == 1 ||
                         * g_1b2ebdc == 1) f10 = 6` - the game-over latch a
                         * dead gauge raises sends the director straight to
                         * its leave state: no entry, no write - and a
                         * first-stage death blocks the screen at the runner
                         * (`g_1b2ea34 == 0`). The port placed a failed
                         * stage's score and ran the entry ("the DJ name
                         * entry came even after a failed stage and registers
                         * a score", the owner, cabinet 2026-09-12). */
                        /* THE RANKING READS THE STAGE IT RUNS AFTER - and
                         * only that one. m456870 @0x456870 (does it
                         * place?) and m456b20 @0x456b20 (the write) both
                         * take `g_textSlots[g_elemCount]` and the stage
                         * block at g_elemCount, and the radio runners call
                         * the screen once, after the LAST stage
                         * (moderunner.cpp:1124). So a radio course writes
                         * one table, the last song's, and an earlier stage
                         * that placed while the last did not gets no entry.
                         * The port queued every placed stage and wrote up
                         * to four (S1). */
                        npending = 0;
                        if (res.place >= 0 && res.have_table && !res.sc.failed &&
                            npending < (int)(sizeof pending / sizeof pending[0])) {
                            PendingName *p = &pending[npending++];

                            snprintf(p->mode, sizeof p->mode, "%s",
                                     ez2_mode_name(res.id.mode));
                            snprintf(p->key, sizeof p->key, "%s", res.rank_key);
                            p->tier = res.rank_tier;
                            p->place = res.place;
                            p->score = (int)res.sc.score;
                            p->side = 0;
                            p->grade = ez2_score_grade(&res.sc, res.duo ? res.t1 : res.total_notes) + 1;
                        }
                        if (res.duo && res.place2 >= 0 && !res.sc2.failed) {
                            PendingName *p = &pending[npending++];

                            snprintf(p->mode, sizeof p->mode, "%s",
                                     ez2_mode_name(res.id.mode));
                            snprintf(p->key, sizeof p->key, "%s", res.rank_key);
                            p->tier = res.rank_tier2;
                            p->place = res.place2;
                            p->score = (int)res.sc2.score;
                            p->side = 1;
                            p->grade = ez2_score_grade(&res.sc2, res.t2) + 1;
                        }
                    }
                    break;

                case EZ2_STEP_RESULT:
                    /* THE PLUGIN HEARS ABOUT IT HERE, before the screen is
                     * drawn - this is the moment the stage's numbers are
                     * final and still in hand, and it is a stage boundary, so
                     * a write cannot be in anyone's way. ez2/pluginmsg.h
                     * explains why per-stage is the only rate this is allowed
                     * to run at without a queue behind it. */
                    if (ezPluginRunning()) {
                        ez2_plugin_result pr;
                        char line[2048];

                        memset(&pr, 0, sizeof pr);
                        pr.score  = &res.sc;
                        pr.notes  = res.total_notes;
                        pr.mode   = res.id.mode_name;
                        pr.song   = res.id.stem[0] ? res.id.stem : res.id.song;
                        pr.tier   = ez2_tier_name(res.id.tier);
                        pr.player = player ? player : "";
                        pr.level  = res.level;
                        pr.stage  = ez2_session_stage(&sess);
                        pr.rounds = ez2_session_rounds(&sess);
                        pr.cleared = !res.stage_failed;
                        pr.place  = res.place;
                        pr.unix_time = (long)time(0);
                        if (ez2_plugin_msg_result(line, sizeof line, &pr))
                            ezPluginSend(line);
                    }
                    snprintf(res.channel, sizeof res.channel, "%s",
                             course ? course->key : "");
                    /* A closed window is a QUIT, not the result screen asking
                     * for game over. The port has no result screen that can
                     * ask, so nothing sets result_game_over yet - and saying
                     * so is better than borrowing the wrong outcome. */
                    if ((!flow_skip(smode, ez2_session_stage(&sess), "result") &&
                         !run_result(&res, player, root, passive_limit, shot,
                                     ez2_session_stage(&sess),
                                     ez2_session_rounds(&sess))) ||
                        !flow_run(root, smode, ez2_session_stage(&sess), 1, "result",
                                  passive_limit, shot))
                        out.quit = 1;
                    /* The radio runners' second runResult after the fourth
                     * stage, one player only (`countListA() != 2 &&
                     * g_elemCount >= 3`): the TOTAL RESULT. */
                    {
                        ez2_mode tm = ez2_mode_from_name(smode);

                        if (!out.quit && tm >= EZ2_MODE_5RADIO &&
                            tm <= EZ2_MODE_14RADIO && !g_p2_join && course &&
                            ez2_session_stage(&sess) >= 4 &&
                            !flow_skip(smode, ez2_session_stage(&sess), "totalresult") &&
                            !run_total_result(root, smode, course->key,
                                              course->level, stage_rec,
                                              stage_n, session_score,
                                              passive_limit, shot))
                            out.quit = 1;
                    }
                    break;

                case EZ2_STEP_GAME_OVER:
                    puts("GAME OVER");
                    if (!flow_run(root, smode, ez2_session_stage(&sess), 0, "gameover",
                                  passive_limit, shot) ||
                        (!flow_skip(smode, ez2_session_stage(&sess), "gameover") &&
                         !run_game_over(root, smode, passive_limit, shot)))
                        out.quit = 1;
                    break;

                case EZ2_STEP_RANKING: {
                    /* ONE CLASS, TWO FACES. RankingDirector switches on
                     * g_1b2f024: the twelve standard runners set it to 1
                     * around the call (moderunner.cpp:1511), and under it
                     * state 1 goes straight to 3 - NAME ENTRY, on the
                     * VRanking backdrops - so the 99-row scroll is never
                     * shown after a keys stage. The `g_1b2f024 == 0` face
                     * (the course's board, the scroll, then the entry in its
                     * row) is the four radio runners' course-end call
                     * (:1124), which rank_at_end_only has already made the
                     * last stage. SCREEN-AUDIT.md 7.1. */
                    ez2_mode rm = ez2_mode_from_name(smode);
                    int radio = rm >= EZ2_MODE_5RADIO && rm <= EZ2_MODE_14RADIO;
                    /* AND NEITHER FACE RUNS FOR TWO PLAYERS. Every runner
                     * guards the call `if (countListA() < 2 && g_1b2ea34 ==
                     * 0)` (moderunner.cpp:892, :1023, :1517, ...) and then
                     * goes straight to the mode intro on the two-player arm
                     * below it - so a battle stage has no ranking scroll and
                     * no name entry, which is also why its result draws no
                     * PLACE plate. Measured: the original's own two-player
                     * session goes result > modeintro > select. */
                    int alone = !g_p2_join;

                    /* A COURSE PLACES BY ITS TOTAL, on its own board: that
                     * alone decides whether the screen runs (the ctor's
                     * `f109b48 > 0x62` leaves at once), and the last song's
                     * five is written beside it when it placed there too. */
                    int coursed = 0;

                    if (radio && alone && course && !last_auto) {
                        ez2_mode_ranking board;

                        ez2_mode_ranking_load(root, smode, course->key, 0, &board);
                        coursed = ez2_mode_ranking_place(&board, session_score) <
                                  EZ2_MODERANK_SLOTS;
                    }
                    if (radio && !coursed)
                        npending = 0;
                    /* THE NAME ENTRY, when the stage placed: m456870
                     * @0x456870 answers yes on a strict place in the
                     * song's five, which `res.place` already is. Its
                     * duplicate test compares against a mode-wide row the
                     * ctor has not loaded yet (rankingctor.cpp:262 vs
                     * :337), so it never suppresses anything and is not
                     * modelled. TODO: the auto-scratch / auto-pedal gate
                     * (ctor:269, `g_1b2f050`, `g_1b2ef80`, `g_1b2efbc`)
                     * skips the entry AND the write; the port does not carry
                     * that option into the session yet. */
                    if (npending > 0 && last_auto) {
                        /* The ctor's `!(g_1b2f050 == 0 && g_1b2ef80 == 0 &&
                         * g_1b2efbc == 0) -> phase 5`: under any auto assist
                         * there is no entry AND no write (m456b20 is inside
                         * the same test at the fade's end). */
                        npending = 0;
                    }
                    /* THE PORT SAVES BOTH, each on the chart they played. Who
                     * is known by their card, or by the name typed earlier in
                     * the credit, is not asked: two entries a stage would be
                     * a long wait for a two-player credit. */
                    if (!alone && !ez2_faithful() && !out.quit) {
                        const ez2_flow_insert *sk =
                            flow_skip(smode, ez2_session_stage(&sess), "name");
                        char who[EZ2_PLAYERS][EZ2_RANK_NAME + 1] = { "", "" };
                        int k, q;

                        for (k = 0; k < npending && !out.quit; k++) {
                            char *was = pending[k].side ? credit_name2 : credit_name;
                            char *ename = who[pending[k].side];

                            snprintf(ename, sizeof who[0], "%s", was);
                            cards_name(pending[k].side, ename, sizeof who[0]);
                            if (sk && sk->name_rule == EZ2_FLOW_NAME_NONE)
                                ename[0] = 0;
                            else if (!ename[0] && !sk) {
                                if (!run_name_entry(root, smode, 0, pending[k].side, ename,
                                                    sizeof who[0], session_score,
                                                    passive_limit, shot))
                                    out.quit = 1;
                                else if (passive_limit < 0)
                                    cards_named(pending[k].side, ename);
                            }
                            snprintf(was, sizeof credit_name, "%s", ename);
                        }
                        for (q = 0; save && q < npending; q++) {
                            /* the better first: on one chart the other then
                             * finds its place under it */
                            k = npending == 2 && pending[1].score > pending[0].score ? 1 - q : q;
                            if (who[pending[k].side][0])
                                rank_write(root, &pending[k], who[pending[k].side]);
                        }
                    }
                    if (!alone)
                        npending = 0;
                    if ((npending > 0 || coursed) && !out.quit) {
                        char ename[EZ2_RANK_NAME + 1] = "";
                        int k, known;
                        const ez2_flow_insert *sk =
                            flow_skip(smode, ez2_session_stage(&sess), "name");

                        if (!sk && coursed)
                            sk = flow_skip(smode, ez2_session_stage(&sess), "ranking");
                        /* A CARD'S NAME IS THE NAME, and there is nothing to
                         * ask (the owner, 2026-12-26). A new card has none
                         * yet, and gets the one typed here. */
                        cards_name(0, ename, sizeof ename);
                        known = ename[0] != 0;
                        if (!known)
                            snprintf(ename, sizeof ename, "%s", credit_name);
                        if (sk) {
                            /* SKIPPED: `name = last` writes under the name
                             * typed earlier this credit, and with none there
                             * is no write - as `name = none` always. */
                            if (sk->name_rule == EZ2_FLOW_NAME_NONE || !ename[0])
                                npending = coursed = 0;
                        } else if (known && !coursed) {
                            /* no screen */
                        } else if (!run_name_entry(root, smode,
                                                   coursed ? course->key : 0,
                                                   known ? NAME_KNOWN : -1,
                                                   ename, sizeof ename,
                                                   session_score, passive_limit, shot))
                            out.quit = 1;
                        else if (passive_limit < 0 && !known)
                            cards_named(0, ename);     /* somebody was there to type it */
                        snprintf(credit_name, sizeof credit_name, "%s", ename);
                        /* the course's board (m4570a0 @0x4570a0) ... */
                        if (save && coursed &&
                            ez2_mode_ranking_submit(root, smode, course->key, ename,
                                                    session_score) ==
                                EZ2_RANKING_NOT_SAVED)
                            fprintf(stderr, "ranking: the total on %s could not "
                                            "be saved\n", course->key);
                        /* m456b20 @0x456b20, at the fade's end: the song's
                         * ONE write, under the entered name. */
                        for (k = 0; save && k < npending; k++)
                            rank_write(root, &pending[k], ename);
                        npending = 0;
                    }
                    /* States 5/6: the Mode_Intro plate for 420 ticks on
                     * every stage but the last, outside the radio family
                     * and CV2 (`g_elemCount < 2 && g_1b2eb6c == 0`). */
                    /* AND THE PLATE BETWEEN STAGES IS A DIFFERENT SCREEN
                     * FOR EACH. One player gets the RANKING director's own
                     * states 5/6 - 420 ticks inside that director, which is
                     * why it has no screen name of its own. Two players
                     * never enter that director at all, so the runner's
                     * `else if (countListA() >= 2 && g_elemCount <= 1)
                     * runModeIntro()` (moderunner.cpp:901) gives them the
                     * standalone DrawModeIntro instead: its own screen,
                     * 460 ticks. Measured: the original's two-player
                     * session shows `modeintro` for 460 frames where the
                     * port had 364 untraced ones. */
                    if (!out.quit && !radio && rm != EZ2_MODE_CV2 &&
                        ez2_session_stage(&sess) < rules.rounds &&
                        (alone || ez2_mode_duo_intro(rm)) &&
                        !flow_skip(smode, ez2_session_stage(&sess),
                                   alone ? "interlude" : "modeintro") &&
                        !mode_lead_stage(root, smode) &&
                        !(alone
                              ? run_mode_interlude(root, smode, passive_limit,
                                                   shot)
                              : run_mode_intro(root, smode, passive_limit,
                                               shot)))
                        out.quit = 1;
                    break;
                }
                    break;

                case EZ2_STEP_MODE_INTRO:
                    if (!flow_skip(smode, ez2_session_stage(&sess), "modeintro") &&
                        !mode_lead_stage(root, smode) &&
                        !run_mode_intro(root, smode, passive_limit, shot))
                        out.quit = 1;
                    break;

                default:
                    break;
                }
                ez2_session_report(&sess, &out);
            }

            switch (ez2_session_result(&sess)) {
            case EZ2_END_QUIT:        puts("session: left song select");   break;
            case EZ2_END_GAME_OVER:   puts("session: game over");          break;
            case EZ2_END_STAGES_DONE: puts("session: all stages played");  break;
            case EZ2_END_TEST:        puts("session: test menu, seats released"); break;
            default:                  break;
            }
            /* THE ENDING, at every runner's tail (runEnding @0x415db0:
             * moderunner.cpp:918, 1127). A quit is the player already gone;
             * game over had its own screen. (CV2's runner sends a fail that
             * is still up after three rounds to GAME OVER instead - not
             * modelled yet, SCREEN-AUDIT.md 9.F8.) */
            if (ez2_session_result(&sess) == EZ2_END_STAGES_DONE) {
                /* runCv2Mix's tail: `if (g_1b2ea28 != 0) game over` else
                 * the ending; every other runner runs the ending. */
                if (rules.cv2 && last_failed) {
                    flow_run(root, smode, 0, 0, "gameover", passive_limit, shot);
                    if (!flow_skip(smode, 0, "gameover"))
                        run_game_over(root, smode, passive_limit, shot);
                } else {
                    flow_run(root, smode, 0, 0, "ending", passive_limit, shot);
                    if (!flow_skip(smode, 0, "ending"))
                        run_ending(root, smode, passive_limit, shot);
                }
            }
            select_free(&st);
            free(page.entries);
            }

            if (mode_arg)
                break;             /* the fixed-mode contract: one session */
            if (auto_play && !ezPlatformRestarting()) {
                puts("arcade: one credit under --auto");
                break;
            }
          }
        }
    }

    reset_chart_state();
    warm_on(0);
    ahead_on(0);
    ez2_lights_close();
    ezAudioShutdown();
    cards_close();
    ezPluginStop();
    credit_plate_free();
    timefont_free();
    ezUpdateClose();
    ezPlatformShutdown();
    ezLogClose();
    if (have_db)
        ez2_songdb_free(&db);
    if (have_courses)
        ez2_stageini_free(&courses);
    return rc;
}


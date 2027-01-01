/* ez2play/phones.c - what is being played, for the phones in the room.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * THE PORT'S OWN (the owner, 2027-01-01), and off unless settings.ini says
 * `Phones = on`. A second program (tools/ez2phones.c) answers the phones, out of the
 * files; the one thing not in a file is what goes on right now, and it is said from
 * here: each screen as it comes, and a song four times a second. A line is handed to
 * the pipe's own thread and dropped if there is no room (platform/common/ezplugin.c),
 * so nothing a phone does is waited for.
 *
 * A signed-in player is named by their file: ez2phones makes of that what a phone may
 * see (ez2/phoneapi.h). */
#include "ez2play.h"

#include "../../ez2/cfgdir.h"
#include "../../ez2/pluginmsg.h"
#include "../../ez2/usersongs.h"

#include <stdarg.h>

#define SAY_MS 250.0

static struct {
    int    which;                       /* the program's place + 1; 0 = none runs */
    double said, look;
    char   at[16];
} P;

void phones_open(const char *root, const char *exe)
{
    char prog[1100], ui[1100], port[16];
    const char *at = getenv("EZ2_PHONE_TEST_PORT");    /* the tests', next to somebody's own game */
    const char *args[24];
    int n = 0;

    if (!g_cfg.phones || ez2_faithful() || !root || !ez2_cfgdir())
        return;
#ifdef _WIN32
    snprintf(prog, sizeof prog, "%s/ez2phones.exe", g_exe_dir[0] ? g_exe_dir : ".");
#else
    snprintf(prog, sizeof prog, "%s/ez2phones", g_exe_dir[0] ? g_exe_dir : ".");
#endif
    args[n++] = prog;
    args[n++] = "--root";
    args[n++] = root;
    args[n++] = "--exe";
    args[n++] = exe ? exe : "";
    args[n++] = "--config";
    args[n++] = ez2_cfgdir();
    args[n++] = "--songs";
    args[n++] = ez2_usersongs_root() ? ez2_usersongs_root() : "";
    args[n++] = "--text";
    args[n++] = g_text_dir;
    args[n++] = "--lang";
    args[n++] = g_cfg.language;
    args[n++] = "--build";
    snprintf(port, sizeof port, "%d", EZ2PORT_BUILD);
    args[n++] = port;
    snprintf(ui, sizeof ui, "%s/phone", g_exe_dir[0] ? g_exe_dir : ".");
    args[n++] = "--ui";
    args[n++] = ui;
    if (at) {
        args[n++] = "--port";
        args[n++] = at;
    }
    args[n] = 0;
    P.which = ezPluginStartArgs(args);
}

static size_t add(char *line, size_t n, size_t cap, const char *fmt, ...)
{
    va_list v;
    int k;

    if (n >= cap)
        return cap;
    va_start(v, fmt);
    k = vsnprintf(line + n, cap - n, fmt, v);
    va_end(v);
    return k < 0 || (size_t)k >= cap - n ? cap : n + (size_t)k;
}

static size_t side(char *line, size_t n, size_t cap, int p, const PhoneSide *s)
{
    char name[64] = "", id[32], safe[130];

    cards_name(p, name, sizeof name);
    cards_file(p, id, sizeof id);
    safe[0] = 0;
    ez2_plugin_json_escape(safe, sizeof safe, name);
    n = add(line, n, cap, "%s{\"side\":%d,\"id\":\"%s\",\"name\":\"%s\"", p ? "," : "",
            g_p2_join ? p + 1 : g_seat ? 2 : 1, id, safe);
    if (s)
        n = add(line, n, cap,
                ",\"tier\":%d,\"lv\":%d,\"score\":%ld,\"combo\":%ld,\"max\":%ld,\"rate\":%.2f,\"gauge\":%.3f,"
                "\"failed\":%d,\"grade\":%d,\"all\":%d",
                s->tier, s->level, s->sc->score, s->sc->combo, s->sc->max_combo, ez2_score_rate(s->sc, s->notes),
                s->sc->gauge_max > 0.0f ? s->sc->gauge / s->sc->gauge_max : 0.0f, s->failed, s->grade, s->all);
    return add(line, n, cap, "}");
}

static void say(const char *at, const char *mode, const char *song, double pos, int over, const PhoneSide *s, int sides)
{
    char line[2048], safe[160] = "";
    size_t n;
    int p;

    if (song)
        ez2_plugin_json_escape(safe, sizeof safe, song);
    n = add(line, 0, sizeof line, "{\"ev\":\"live\",\"at\":\"%s\"", at);
    if (song)
        n = add(line, n, sizeof line, ",\"mode\":\"%s\",\"song\":\"%s\",\"pos\":%.3f", mode, safe, pos);
    if (over)
        n = add(line, n, sizeof line, ",\"over\":true");
    n = add(line, n, sizeof line, ",\"sides\":[");
    for (p = 0; p < sides; p++)
        n = side(line, n, sizeof line, p, s ? &s[p] : 0);
    n = add(line, n, sizeof line, "]}\n");
    if (n < sizeof line)                /* half a line is none */
        ezPluginSendTo(P.which - 1, line);
}

/* Asked every frame, and it can have ended: another game has the port. */
int phones_on(void)
{
    if (P.which && ezTimeMsF() >= P.look) {
        P.look = ezTimeMsF() + 500.0;
        if (!ezPluginAlive(P.which - 1))
            P.which = 0;
    }
    return P.which != 0;
}

/* What a player set on their phone, `{"ev":"set","id":FILE,"n":N,"Key":V,...}`, that one wants
 * to sign in, `{"ev":"play",...}`, and where the phones find this machine, `{"ev":"at",...}`.
 * From the phones' own program and no other. */
int phones_sets(int from, const char *line)
{
    return P.which && from == P.which - 1 &&
           (strncmp(line, "{\"ev\":\"set\"", 11) == 0 || strncmp(line, "{\"ev\":\"play\"", 12) == 0 ||
            strncmp(line, "{\"ev\":\"at\"", 10) == 0);
}

/* What came of a phone's sign-in: waits, in, out, taken, late, wrong, full, no. */
void phones_seat(const char *id, int side, const char *is)
{
    char line[96];

    snprintf(line, sizeof line, "{\"ev\":\"seat\",\"side\":%d,\"id\":\"%s\",\"is\":\"%s\"}\n", side, id, is);
    if (P.which && id[0])
        ezPluginSendTo(P.which - 1, line);
}

/* The code on the screen, for a phone that has no card; "" = there is none now. `name`: who is in. */
void phones_door(const char *id, int side, const char *name)
{
    char line[128];

    snprintf(line, sizeof line, "{\"ev\":\"door\",\"side\":%d,\"id\":\"%s\",\"name\":\"%s\"}\n", side, id, name);
    if (P.which)
        ezPluginSendTo(P.which - 1, line);
}

/* That a phone's settings are kept, or they would be sent for ever. */

void phones_kept(const char *id, int n)
{
    char line[96];

    snprintf(line, sizeof line, "{\"ev\":\"kept\",\"id\":\"%s\",\"n\":%d}\n", id, n);
    if (P.which)
        ezPluginSendTo(P.which - 1, line);
}

/* A screen came up (trace_screen). The song's own, and its result, say more themselves. */
void phones_screen(const char *screen)
{
    static const char *const kPlaying[] = { "mode", "modeintro", "select", "channel" };
    const char *at = "idle";
    size_t i;

    if (!P.which || strcmp(screen, "play") == 0 || strcmp(screen, "result") == 0 || strcmp(screen, "clip") == 0)
        return;
    for (i = 0; i < sizeof kPlaying / sizeof kPlaying[0]; i++)
        if (strcmp(screen, kPlaying[i]) == 0)
            at = "select";
    if (strcmp(at, P.at) == 0)
        return;
    snprintf(P.at, sizeof P.at, "%s", at);
    say(at, 0, 0, 0.0, 0, 0, at[0] == 's' ? g_p2_join ? 2 : 1 : 0);
}

void phones_play(const char *mode, const char *song, double pos, const PhoneSide s[EZ2_PLAYERS], int duo)
{
    const double now = ezTimeMsF();

    if (!P.which || (strcmp(P.at, "play") == 0 && now - P.said < SAY_MS))
        return;
    P.said = now;
    snprintf(P.at, sizeof P.at, "play");
    say("play", mode, song, pos < 0.0 ? 0.0 : pos > 1.0 ? 1.0 : pos, 0, s, duo ? 2 : 1);
}

void phones_result(const PlayResult *r)
{
    PhoneSide s[EZ2_PLAYERS];

    if (!P.which || r->quit)
        return;
    memset(s, 0, sizeof s);
    s[0].sc = &r->sc;
    s[0].notes = r->t1;
    s[0].tier = (int)r->id.tier;
    s[0].level = r->level;
    s[1].sc = &r->sc2;
    s[1].notes = r->t2;
    s[1].tier = (int)r->tier2;
    s[1].level = r->level2;
    for (int p = 0; p < EZ2_PLAYERS; p++) {
        s[p].failed = s[p].sc->failed || r->stage_failed;
        s[p].grade = ez2_score_grade(s[p].sc, s[p].notes) + 1;
        s[p].all = !s[p].failed && ez2_score_all_combo(s[p].sc, s[p].notes, 0);
    }
    snprintf(P.at, sizeof P.at, "result");
    say("result", r->id.mode_name, r->id.stem[0] ? r->id.stem : r->id.song, 1.0, 1, s, r->duo ? 2 : 1);
}

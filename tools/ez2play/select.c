/* ez2play/select.c - the song select.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 */
#include "ez2play.h"

#include "../../ez2/screenspec.h"

/* THE ART BY ROLE (screens/select.ini, ez2/screenspec.h): every themeable path
 * this file opens goes through SR(), which answers the manifest's path for
 * the role keyed by that literal, or the literal itself. The roles are
 * GENERATED from these literals (tools/screenroles.py), so the manifest is
 * the complete table of what the screen draws; the rules stay here. */
static ez2_screen_spec *g_spec;
#define SR(lit) screen_role_ref(g_spec, (lit))


/* ---- the two screens either side of a chart ------------------------------ */

/* SELECT -> PLAY -> RESULT -> SELECT is the loop this file was missing, and
 * it is what makes the port a session rather than a demo. The pieces were all
 * here already: ez2/songdb.c lists a mode's songs, ez2_songdb_charts resolves
 * an entry to its playable tiers, and ez2/ranking.c writes the result.
 *
 * INPUT USES THE CABINET'S OWN CONTROLS, not arrow keys. Song select on the
 * real machine scrolls with the turntable and picks with START, so the
 * scratch channel moves the cursor (A/Q), KEY1/KEY5 (S/K) change the tier and
 * RETURN plays. Nothing new was added to the seam for this.
 *
 * The list is drawn with the 3x5 HUD font, which has no lower case and no
 * CP949 - so a Korean title renders as blanks. That is Block 4 of the
 * roadmap, not a defect here; the KEY is always ASCII, so the cursor line
 * prints it and something is always readable. */

/* Ten wheel rows: each holds a 256x32 title picture plus disc art, so the
 * row pitch is the title's height with a little air, not a text line's. */
#define SELECT_ROWS   10
#define SELECT_ROW_H  36
#define SELECT_TOP_Y  44

/* --shot writes ONCE per process. A session draws three screens and they
 * would otherwise take turns overwriting the file; first-to-its-budget wins,
 * which is the one the run was aimed at. */
int g_shot_taken;
/* --shot-skip N: let N screens hit their shot point before taking the one
 * screenshot. A session shows several screens back to back and --shot alone
 * always catches the first; this is how a test aims at the third. */
int g_shot_skip;

/* --title-probe: walk the attract screen and REPORT WHAT IT DREW, then stop.
 *
 * The suite could not see this screen at all - play_session and play_course
 * both pass --mode, and that skips run_title - so the three defects it
 * shipped with (an animation frozen on cell 0, bright art flickering black
 * under a colour key the game does not have, and a logo chart nobody opened)
 * were all found by eye. Each of the three is visible in two numbers per
 * frame: whether the charts opened, and what the frame's luminance did.
 *
 * The probe judges itself and prints "title: ok" or "title: FAIL <why>", so
 * the thresholds live here next to their reasons rather than in a regex in
 * CMakeLists.txt. */
int g_title_probe;

/* g_37dcf1c / g_1b2e7c8 - THE PLAY FIELD'S STYLE, 0-based here as the game
 * has it and 1-based in the STYLE_<mode><n>_<player>.pvi filename. The song
 * select's PEDAL cycles it while the option panel is up; the ctor @0x435390
 * publishes it to g_1b2e7c8 for the panel loader, which is what this global
 * stands in for. A mode's count is ez2_mode_style_count. */
int g_mix_style;
int g_mix_style2 = -1;

int mix_style(int side)
{
    return side && g_mix_style2 >= 0 ? g_mix_style2 : g_mix_style;
}

int g_catch_overlay;

/* ---- JUDGEMENT CHANGE (ez2/selectcode.h) --------------------------------- */
int g_judge_change;

void judge_code_open(JudgeCode *j)
{
    memset(j, 0, sizeof *j);
    j->bright = g_judge_change ? 0xff : 0;      /* the ctor's, @0x435390 */
}

void judge_code_free(JudgeCode *j)
{
    if (j->plate) ezTextureFree(j->plate);
    if (j->mask)  ezTextureFree(j->mask);
    if (j->snd) {
        ezSoundStop(j->snd);
        ezSoundFree(j->snd);
    }
    memset(j, 0, sizeof *j);
}

/* A tick of the wheel's phase, with the keys that went down on it. */
void judge_code_tick(JudgeCode *j, const char *root, const EzInputEvent *ev, int nev)
{
    int i;

    ez2_select_code_tick(&j->code, ezInputDown(EZ_IN_PEDAL) ||
                         (g_p2_join && ezInputDown(EZ_IN_P2_PEDAL)));
    for (i = 0; i < nev; i++) {
        int ch = ev[i].channel, code;

        if (!ev[i].down)
            continue;
        if (ch >= EZ_IN_EFFECT1 && ch <= EZ_IN_EFFECT4)
            code = EZ2_CODE_FX1 + (ch - EZ_IN_EFFECT1);
        else if (ch >= EZ_IN_KEY1 && ch <= EZ_IN_KEY5)
            code = 10 + (ch - EZ_IN_KEY1);
        else if (ch >= EZ_IN_P2_KEY1 && ch <= EZ_IN_P2_KEY5)
            code = 18 + (ch - EZ_IN_P2_KEY1);
        else
            continue;
        if (!ez2_select_code_key(&j->code, code))
            continue;
        g_judge_change = !g_judge_change;
        if (!j->snd) {
            char at[2048];

            if (ez2_vfs_resolve(root, SR("system\\ModeSelect\\hiddencmd.ssf"), at, sizeof at))
                j->snd = ezSoundLoad(at);
        }
        if (j->snd) {
            ezSoundStop(j->snd);
            ezSoundPlay(j->snd, 0);
        }
    }
    j->bright += g_judge_change ? 0x37 : -0x37;
    if (j->bright > 0xff) j->bright = 0xff;
    if (j->bright < 0)    j->bright = 0;
}

void judge_code_draw(JudgeCode *j, float x)
{
    const unsigned b = (unsigned)j->bright, col = b << 24 | b << 16 | b << 8 | b;

    if (!b)
        return;
    if (!j->tried) {
        j->tried = 1;
        j->mask = screen_texture_load(g_spec, SR("System\\SongSelect\\Effector\\effector_judgechange_m.bmp"));
        j->plate = screen_texture_load(g_spec, SR("System\\SongSelect\\Effector\\effector_judgechange.bmp"));
    }
    if (j->mask) {
        ezSetBlend(9, 6);
        draw_texture(j->mask, x, 420.0f, 0.0f, 0.0f, col);
    }
    if (j->plate) {
        ezSetBlend(2, 2);
        draw_texture(j->plate, x, 420.0f, 0.0f, 0.0f, col);
    }
    ezSetBlend(5, 6);
}

/* The game's own mode index - the 13-entry table @0x488ce0 that setModeName
 * @0x414e50 searches. The effector panel's asset picks and cell layouts key
 * on this index, not on the port's enum. -1 = not the game's name. */
int game_mode_index(const char *name)
{
    static const char *kModeNames[13] = {
        "5KeyMix",    "RubyMix",    "StreetMix",  "7StreetMix",
        "ClubMix",    "SpaceMix",   "5RadioMix",  "RadioMix",
        "10RadioMix", "14RadioMix", "EZ2CATCH",   "ScratchMix",
        "CV2Mix"
    };
    int i;

    if (name)
        for (i = 0; i < 13; i++)
            if (strcasecmp(name, kModeNames[i]) == 0)
                return i;
    return -1;
}

static const char *fx_digit(char *buf, size_t n, const char *font, int d)
{
    snprintf(buf, n, SR("system\\InGameEffector\\TT\\%s_%d.bmp"), font, d);
    return buf;
}

/* Stamp every cell the two update functions write - called on load and after
 * any effector action, not per frame (set_texture reloads its image). */
void fx_stamp(FxPanel *fx, int song_bpm, int pct, int scroll_bpm)
{
    char p[128];
    int mi = fx->mi;
    int sh = (mi >= 6 && mi <= 9) ? 2 : 0;   /* the radio modes' layouts */

    if (!fx->main)
        return;
    if (fx->cv2) {
        /* The ctor's own three: `chart1.setCell(3, bassOff)`,
         * `setCell(5, trebleOff)` and, behind the CV2 flag,
         * `setCell(7, m_speed[m_speedIndex])` - cells 3/5/7 over the pairs,
         * and m_speed[i] is `Effector_Speed_%02d` at i + 1
         * (../../src/panels.cpp:966 and :657). */
        int ix = fx->speed_index;

        if (ix < 0)  ix = 0;
        if (ix > 20) ix = 20;
        ez2_bga_clip_set_texture(fx->main, 3, 0, fx->bass_on
            ? SR("System\\CV2Mix\\InGameEffector\\effector_bass_on.bmp")
            : SR("System\\CV2Mix\\InGameEffector\\effector_bass_off.bmp"));
        ez2_bga_clip_set_texture(fx->main, 5, 0, fx->treble_on
            ? SR("System\\CV2Mix\\InGameEffector\\effector_treble_on.bmp")
            : SR("System\\CV2Mix\\InGameEffector\\effector_treble_off.bmp"));
        snprintf(p, sizeof p,
                 SR("System\\CV2Mix\\InGameEffector\\Effector_Speed_%02d.bmp"),
                 ix + 1);
        ez2_bga_clip_set_texture(fx->main, 7, 0, p);
        (void)song_bpm; (void)pct; (void)scroll_bpm; (void)sh;
        return;
    }
    /* update @0x41d920: bass at cell 4, treble at 5; the non-space modes
     * add the three percent digits at 6/7/8 out of Speedfont. */
    ez2_bga_clip_set_texture_ref(fx->main, 4, 0, fx->bass_on ? fx->on_plate : fx->off_plate);
    ez2_bga_clip_set_texture_ref(fx->main, 5, 0, fx->treble_on ? fx->on_plate : fx->off_plate);
    if (mi != 5 && mi != 9) {
        ez2_bga_clip_set_texture_ref(fx->main, 6, 0, fx->dig[0][pct % 10]);
        ez2_bga_clip_set_texture_ref(fx->main, 7, 0, fx->dig[0][pct / 10 % 10]);
        ez2_bga_clip_set_texture_ref(fx->main, 8, 0, fx->dig[0][pct / 100 % 10]);
    }
    (void)p;
    /* updateSpeedDigits @0x41d1d0: song bpm (M+W), percent (M+W), scroll
     * bpm (M+G), the radio modes shifted two layers up. */
    if (fx->point) {
        int base = 7 + sh;

        ez2_bga_clip_set_texture_ref(fx->point, base + 0, 0, fx->dig[1][song_bpm / 100 % 10]);
        ez2_bga_clip_set_texture_ref(fx->point, base + 2, 0, fx->dig[1][song_bpm / 10 % 10]);
        ez2_bga_clip_set_texture_ref(fx->point, base + 4, 0, fx->dig[1][song_bpm % 10]);
        ez2_bga_clip_set_texture_ref(fx->point, base + 1, 0, fx->dig[2][song_bpm / 100 % 10]);
        ez2_bga_clip_set_texture_ref(fx->point, base + 3, 0, fx->dig[2][song_bpm / 10 % 10]);
        ez2_bga_clip_set_texture_ref(fx->point, base + 5, 0, fx->dig[2][song_bpm % 10]);
        ez2_bga_clip_set_texture_ref(fx->point, base + 6, 0, fx->dig[1][pct / 100 % 10]);
        ez2_bga_clip_set_texture_ref(fx->point, base + 8, 0, fx->dig[1][pct / 10 % 10]);
        ez2_bga_clip_set_texture_ref(fx->point, base + 10, 0, fx->dig[1][pct % 10]);
        ez2_bga_clip_set_texture_ref(fx->point, base + 7, 0, fx->dig[2][pct / 100 % 10]);
        ez2_bga_clip_set_texture_ref(fx->point, base + 9, 0, fx->dig[2][pct / 10 % 10]);
        ez2_bga_clip_set_texture_ref(fx->point, base + 11, 0, fx->dig[2][pct % 10]);
        ez2_bga_clip_set_texture_ref(fx->point, base + 12, 0, fx->dig[1][scroll_bpm / 1000 % 10]);
        ez2_bga_clip_set_texture_ref(fx->point, base + 14, 0, fx->dig[1][scroll_bpm / 100 % 10]);
        ez2_bga_clip_set_texture_ref(fx->point, base + 16, 0, fx->dig[1][scroll_bpm / 10 % 10]);
        ez2_bga_clip_set_texture_ref(fx->point, base + 18, 0, fx->dig[1][scroll_bpm % 10]);
        ez2_bga_clip_set_texture_ref(fx->point, base + 13, 0, fx->dig[3][scroll_bpm / 1000 % 10]);
        ez2_bga_clip_set_texture_ref(fx->point, base + 15, 0, fx->dig[3][scroll_bpm / 100 % 10]);
        ez2_bga_clip_set_texture_ref(fx->point, base + 17, 0, fx->dig[3][scroll_bpm / 10 % 10]);
        ez2_bga_clip_set_texture_ref(fx->point, base + 19, 0, fx->dig[3][scroll_bpm % 10]);
    }
}

/* The ctor's asset table @0x41dcc0, both halves. */
void fx_load(FxPanel *fx, const char *root, const char *mode_name, int cv2)
{
    int mi = game_mode_index(mode_name);
    const char *main_s, *point_s;
    char full[2048];

    memset(fx, 0, sizeof *fx);
    fx->mi = mi;
    fx->cv2 = cv2;
    fx->speed_index = 1;
    if (!root)
        return;
    if (cv2) {
        /* `changeDir("System\\CV2Mix\\InGameEffector"); loadStr("icon.str")`
         * onto chart1, placed at the panel style's own origin
         * (../../src/panels.cpp:917). Nine layers: the panel's mask and
         * plate around three (q_mask, dial) pairs, and no readout chart -
         * the CV2 field carries no speed digits. */
        if (ez2_vfs_resolve(root, SR("System\\CV2Mix\\InGameEffector\\icon.str"),
                            full, sizeof full))
            fx->main = screen_clip_load(g_spec, full);
        fx->x = (g_mix_style == 3) ? -235.0f : 0.0f;
        fx->y = 0.0f;
        fx->frame = 0;
        return;
    }
    if (mi < 0)                       /* not one of the game's mode names */
        return;
    if (mi == 3 || mi == 7) {
        main_s  = SR("system\\InGameEffector\\TT\\7k_effect.str");
        point_s = mi == 3 ? SR("system\\InGameEffector\\TT\\7k_effect_point.str")
                          : SR("system\\InGameEffector\\TT\\7k_effect_point_c.str");
    } else if (mi == 5 || mi == 9) {
        main_s  = SR("system\\InGameEffector\\TT\\spacemix_effect.str");
        point_s = mi == 5 ? SR("system\\InGameEffector\\TT\\14k_effect_point.str")
                          : SR("system\\InGameEffector\\TT\\14k_effect_point_c.str");
    } else {
        main_s  = SR("system\\InGameEffector\\TT\\normal_effect.str");
        point_s = mi == 4 ? SR("system\\InGameEffector\\TT\\10k_effect_point.str")
                : mi == 8 ? SR("system\\InGameEffector\\TT\\10k_effect_point_c.str")
                : mi == 6 ? SR("system\\InGameEffector\\TT\\normal_effect_point_c.str")
                          : SR("system\\InGameEffector\\TT\\normal_effect_point.str");
    }
    if (ez2_vfs_resolve(root, main_s, full, sizeof full))
        fx->main = screen_clip_load(g_spec, full);
    if (ez2_vfs_resolve(root, point_s, full, sizeof full))
        fx->point = screen_clip_load(g_spec, full);
    /* The digit cache (ez2play.h): forty tiles and the two plates, once. */
    {
        static const char *const kFam[4] = { "Speedfont", "speedfontm",
                                             "speedfontw", "speedfontG" };
        char p[128];
        int f, d;

        for (f = 0; f < 4; f++)
            for (d = 0; d < 10; d++)
                fx->dig[f][d] = screen_texture_load(g_spec, fx_digit(p, sizeof p, kFam[f], d));
        fx->on_plate  = screen_texture_load(g_spec, SR("system\\InGameEffector\\TT\\effect_on.bmp"));
        fx->off_plate = screen_texture_load(g_spec, SR("system\\InGameEffector\\TT\\effect_off.bmp"));
    }
    /* The ctor's per-mode chart origin: RubyMix sits 55 down - BOTH charts -
     * and the 10K panel 239 left, which is chart0's alone. */
    if (mi == 1) {
        fx->x = 0.0f;    fx->y = 55.0f;
        fx->px = 0.0f;   fx->py = 55.0f;
    } else if (mi == 4 || mi == 8) {
        fx->x = -239.0f; fx->y = 0.0f;
    }
    /* The charts start at frame 0, so the panel plays its pop-up once at
     * stage start - the cabinet's own behaviour. */
    fx->frame = 0;
}

void fx_free(FxPanel *fx)
{
    int f, d;

    ez2_bga_clip_free(fx->main);
    ez2_bga_clip_free(fx->point);
    fx->main = fx->point = 0;
    for (f = 0; f < 4; f++)
        for (d = 0; d < 10; d++)
            if (fx->dig[f][d]) { ezTextureFree(fx->dig[f][d]); fx->dig[f][d] = 0; }
    if (fx->on_plate)  { ezTextureFree(fx->on_plate);  fx->on_plate = 0; }
    if (fx->off_plate) { ezTextureFree(fx->off_plate); fx->off_plate = 0; }
}

/* CV2Mix is the exception, gated on g_1b2eb6c @0x43625d, and it differs in
 * BOTH halves: the directory is `system\CV2Mix\SongName\%s.bmp` (@0x4937a8)
 * and the `%s` is a different field of the record.
 *
 * The ordinary path formats the string at record+0x104 - the same one
 * readRanking @0x430cf0 is given, which is what ties the title asset, the disc
 * art and the ranking file to one key. CV2's goes through @0x430f50 first,
 * which reads record+0 and strips a trailing variant tag. That fits what the
 * table holds: CV2 is the one mode whose key is a NUMBER ("92") and whose name
 * field carries the chart ("11ambit-5o1"), so only the name can name an asset.
 * Measured: all 54 CV2 names, stripped, hit one of the 58 shipped assets.
 *
 * @0x430f50 tests for the dash at len-3, then len-4, then len-5, in that
 * order, and truncates at the first hit - so a tag of two, three or four
 * characters comes off and a longer one does not. Reproduced rather than
 * approximated, because "-5o1" and "-tm1" are three and the rule has to keep
 * a real hyphen in a title. */
void strip_variant(char *sw)
{
    size_t n = strlen(sw);
    size_t k;

    for (k = 3; k <= 5; k++)
        if (n >= k && sw[n - k] == '-') {
            sw[n - k] = 0;
            return;
        }
}

/* An added song's title for the loader: its words (ez2_textspec_song), or the
 * picture in its package. 0 for the game's own songs. */
int user_title_art(const char *key, char *out, size_t n)
{
    char rel[160];

    if (!ez2_usersongs_asset(key, "Songname", out, n))
        return 0;
    snprintf(rel, sizeof rel, "system/songname/%s.abm", key);
    if (ez2_textspec_has(rel))
        snprintf(out, n, "%s", rel);
    return 1;
}

/* What the prefetch was last asked for (select_prefetch). */
static struct { const ez2_songdb *full; int cat, count, cursor, tier; } g_prefetch;

/* The plate a user-song package carries for `key`, "" for a shipped song.
 * REMEMBERED: the answer is a look through the packages' folder and a read of
 * song.ini, and the prefetch below asks for the whole list. Forgotten with
 * the select (select_free). */
#define PLATE_MEMO 2048
static struct { char *key, *path; } g_plate[PLATE_MEMO];

static void user_plates_forget(void)
{
    int i;

    for (i = 0; i < PLATE_MEMO; i++) {
        free(g_plate[i].key);
        free(g_plate[i].path);
        g_plate[i].key = g_plate[i].path = 0;
    }
}

static const char *user_plate(const char *key)
{
    char full[2048];
    unsigned h = 2166136261u;
    const char *c;
    int i, k;

    for (c = key; *c; c++)
        h = (h ^ (unsigned char)*c) * 16777619u;
    for (i = 0; i < PLATE_MEMO; i++) {
        k = (int)((h + (unsigned)i) % PLATE_MEMO);
        if (!g_plate[k].key)
            break;
        if (strcmp(g_plate[k].key, key) == 0)
            return g_plate[k].path;
    }
    if (i > PLATE_MEMO / 2) {           /* as good as full: start again */
        user_plates_forget();
        k = (int)(h % PLATE_MEMO);
    }
    if (!user_title_art(key, full, sizeof full))
        full[0] = 0;
    g_plate[k].key = strdup(key);
    g_plate[k].path = strdup(full);
    if (!g_plate[k].key || !g_plate[k].path) {
        free(g_plate[k].key);
        free(g_plate[k].path);
        g_plate[k].key = g_plate[k].path = 0;
        return "";
    }
    return g_plate[k].path;
}

static void select_title_path(const char *mode_name, const ez2_song_entry *e,
                              char *out, size_t n)
{
    /* A user-song package carries its own plate (usersongs.h); the loader
     * takes the literal path. */
    const char *own = user_plate(e->key);

    if (own[0]) {
        snprintf(out, n, "%s", own);
        return;
    }
    if (mode_name && strncmp(mode_name, "CV2", 3) == 0) {
        char stem[160];

        snprintf(stem, sizeof stem, "%s", e->name[0] ? e->name : e->key);
        strip_variant(stem);
        snprintf(out, n, SR("system\\CV2Mix\\SongName\\%s.bmp"), stem);
        return;
    }
    snprintf(out, n, SR("system\\songname\\%s.bmp"), e->key);
}

/* Where the visible window starts: cursor mid-list when the list allows. */
/* THE ORIGINAL'S OPTION PANEL, drawn for ONE player.
 *
 * EffectPanel.str with its four value cells bound to that player's counters.
 * Hoisted out of draw_select so the same panel can serve 2P beside 1P and,
 * later, both of them over the play field - it was inline, which is why the
 * port's first per-player panel was a drawn rectangle instead of this.
 *
 * The layer numbers, the two pages and which counter each cell shows are the
 * original's (input5KeyMix @0x43ff00 switches on g_37dced4); only the fact
 * that the values arrive as arguments is new. `dx` places it: 0 is where the
 * art is authored, which is the right-hand side.
 *
 * SPEED IS NOT A ROW HERE, and that is the original's design rather than an
 * omission - the art has no cell for it. Speed is the effector dial and
 * START + turntable, both of which are already per player. */
static int select_top(const SelectState *st, int count)
{
    int top = st->cursor - SELECT_ROWS / 2;

    if (top > count - SELECT_ROWS) top = count - SELECT_ROWS;
    if (top < 0) top = 0;
    return top;
}

/* CV2's Discsmall is a set of GENERIC level discs (tglv01..) picked by a
 * record field that has not been read, so CV2 rows get no disc rather than
 * a guessed one. The ordinary path is the preload loop's own (@0x48cfd0). */
static int select_disc_path(const char *mode_name, const ez2_song_entry *e,
                            char *out, size_t n)
{
    if (mode_name && strncmp(mode_name, "CV2", 3) == 0)
        return 0;
    snprintf(out, n, SR("system\\discsmall\\%s.bmp"), e->key);
    return 1;
}

/* The slot holding entry `idx`, or NULL. `idx` -1 finds a free slot. */
static SelectRowTex *select_row_find(SelectState *st, int idx)
{
    int i;

    for (i = 0; i < SELECT_CACHE; i++)
        if (st->rowtex[i].idx == idx)
            return &st->rowtex[i];
    return 0;
}

static void select_row_drop(SelectRowTex *r)
{
    if (r->title) ezTextureFree(r->title);
    if (r->disc)  ezTextureFree(r->disc);
    r->title = r->disc = 0;
    r->idx = -1;
}

void select_opts_free2(SelectState *st)
{
    int k;

    if (st->stylepanel2) { ez2_bga_clip_free(st->stylepanel2); st->stylepanel2 = 0; }
    for (k = 0; k < 2; k++)
        if (st->seat_tag[k]) { ezTextureFree(st->seat_tag[k]); st->seat_tag[k] = 0; }
    for (k = 0; k < 3; k++)
        if (st->opt_tag[k]) { ezTextureFree(st->opt_tag[k]); st->opt_tag[k] = 0; }
    for (k = 0; k < 4; k++)
        if (st->hint[k]) { ezTextureFree(st->hint[k]); st->hint[k] = 0; }
    if (st->hint_none) { ezTextureFree(st->hint_none); st->hint_none = 0; }
    st->hint_tried = 0;
    if (st->opt_plate) { ezTextureFree(st->opt_plate); st->opt_plate = 0; }
    st->opt_tag_tried = 0;
}

void select_free(SelectState *st)
{
    int i;

    user_plates_forget();
    g_prefetch.full = 0;
    for (i = 0; i < SELECT_CACHE; i++)
        select_row_drop(&st->rowtex[i]);
    if (st->bigdisc) { ezTextureFree(st->bigdisc); st->bigdisc = 0; }
    if (st->bigdisc_nm) { ezTextureFree(st->bigdisc_nm); st->bigdisc_nm = 0; }
    if (st->discmask)  { ezTextureFree(st->discmask);  st->discmask = 0; }
    if (st->shapemask) { ezTextureFree(st->shapemask); st->shapemask = 0; }
    if (st->scrollcur)   { ezTextureFree(st->scrollcur);   st->scrollcur = 0; }
    if (st->scrollcur_m) { ezTextureFree(st->scrollcur_m); st->scrollcur_m = 0; }
    if (st->railstrip)   { ezTextureFree(st->railstrip);   st->railstrip = 0; }
    {
        int cv;

        if (st->cv2_panel)   { ezTextureFree(st->cv2_panel);   st->cv2_panel = 0; }
        if (st->cv2_panel_m) { ezTextureFree(st->cv2_panel_m); st->cv2_panel_m = 0; }
        for (cv = 0; cv < 10; cv++) {
            if (st->cv2_lv[cv]) { ezTextureFree(st->cv2_lv[cv]); st->cv2_lv[cv] = 0; }
            if (st->cv2_time[cv]) { ezTextureFree(st->cv2_time[cv]); st->cv2_time[cv] = 0; }
            if (st->cv2_time_m[cv]) { ezTextureFree(st->cv2_time_m[cv]); st->cv2_time_m[cv] = 0; }
        }
        if (st->cv2_bar)    { ezTextureFree(st->cv2_bar);    st->cv2_bar = 0; }
        if (st->cv2_cursor) { ezTextureFree(st->cv2_cursor); st->cv2_cursor = 0; }
        if (st->cv2_disc)   { ez2_bga_clip_free(st->cv2_disc); st->cv2_disc = 0; }
        if (st->cv2_fx)     { ez2_bga_clip_free(st->cv2_fx);   st->cv2_fx = 0; }
        st->cv2_disc_for = -1;
        st->cv2_disc_frame = 0;
        st->cv2_tried = 0;
        st->ukey_tried = 0;
        st->ukey_fade = 0;
    }
    if (st->railcursor)  { ez2_bga_clip_free(st->railcursor); st->railcursor = 0; }
    {
        int lv;

        if (st->lvgrad) { ezTextureFree(st->lvgrad); st->lvgrad = 0; }
        if (st->lvtop)  { ezTextureFree(st->lvtop);  st->lvtop = 0; }
        for (lv = 0; lv < 24; lv++)
            if (st->lvbig[lv]) { ezTextureFree(st->lvbig[lv]); st->lvbig[lv] = 0; }
        if (st->lvcursor)  { ez2_bga_clip_free(st->lvcursor);  st->lvcursor = 0; }
        if (st->lvcursor2) { ez2_bga_clip_free(st->lvcursor2); st->lvcursor2 = 0; }
    }
    st->carousel_tried = 0;
    if (st->optpanel)   { ez2_bga_clip_free(st->optpanel);   st->optpanel = 0; }
    if (st->optpanel2)  { ez2_bga_clip_free(st->optpanel2);  st->optpanel2 = 0; }
    if (st->stylepanel) { ez2_bga_clip_free(st->stylepanel); st->stylepanel = 0; }
    select_opts_free2(st);
    st->optpanel_tried = 0;
    st->optpanel_key = -1;
    st->optpanel2_key = -1;
    st->stylepanel_at = 0;
    st->stylepanel_style = -1;
    st->rank_on = 0;
    st->rank_slide = 0.0f;
    st->rank_ramp = 0.0f;
    st->rank_bright = 0;
    st->opt_slide = 0.0f;
    {
        int k;
        for (k = 0; k < 12; k++)
            if (st->bpmglyph[k]) {
                ezTextureFree(st->bpmglyph[k]);
                st->bpmglyph[k] = 0;
            }
        for (k = 0; k < 21; k++) {
            if (st->lv_bar[k])    { ezTextureFree(st->lv_bar[k]);    st->lv_bar[k] = 0; }
            if (st->lv_shadow[k]) { ezTextureFree(st->lv_shadow[k]); st->lv_shadow[k] = 0; }
        }
        if (st->lv23_bar)    { ezTextureFree(st->lv23_bar);    st->lv23_bar = 0; }
        if (st->lv23_shadow) { ezTextureFree(st->lv23_shadow); st->lv23_shadow = 0; }
        for (k = 0; k < EZ2_TAB_CATS; k++)
            if (st->catart[k]) {
                ezTextureFree(st->catart[k]);
                st->catart[k] = 0;
            }
        if (st->verbadge) { ez2_bga_clip_free(st->verbadge); st->verbadge = 0; }
        st->verbadge_for = -1;
        st->verbadge_tried = 0;
        for (k = 0; k < 48; k++)
            if (st->rankglyph[k]) {
                ezTextureFree(st->rankglyph[k]);
                st->rankglyph[k] = 0;
            }
        if (st->rankpanel)   { ezTextureFree(st->rankpanel);   st->rankpanel = 0; }
        if (st->rankpanel_m) { ezTextureFree(st->rankpanel_m); st->rankpanel_m = 0; }
    }
    bpmbar_close();
    scorebar_close();
    st->bpm_tried = 0;
    st->lv_tried = 0;
    st->cat_tried = 0;
    st->rank_tried = 0;
    st->rank_for = -1;
    st->songrank_for = -1;
    ez2_bga_clip_free(st->disccur);
    st->disccur = 0;
    st->disccur_tried = 0;
}

/* A label rendered with the port's TrueType face (ttf.h) into a texture:
 * white-on-black coverage becomes straight alpha under `rgb`, so the strip's
 * tint applies to it as it does to the shipped art. */
static EzTexture *label_texture(const char *text, int w, int h, int x, int baseline,
                                float cap, int align, unsigned rgb, int light,
                                int max_width)
{
    static char font[2][1024];
    static int font_state[2];
    unsigned char *gray, *rgba;
    EzTexture *t = 0;
    int i, k = light ? 1 : 0;

    if (font_state[k] == 0)
        font_state[k] = (light ? ez2_ttf_find_light(font[k], sizeof font[k])
                               : ez2_ttf_find(font[k], sizeof font[k])) ? 1 : -1;
    if (font_state[k] < 0)
        return 0;
    gray = (unsigned char *)calloc((size_t)w * h * 3, 1);
    rgba = (unsigned char *)calloc((size_t)w * h * 4, 1);
    if (gray && rgba && ez2_ttf_render_box(font[k], text, gray, w, h, x, baseline, cap, align, max_width)) {
        /* COVERAGE GOES IN THE COLOUR, as the shipped art carries it: the
         * strip is drawn additively, which ignores alpha, so an antialiased
         * edge with alpha alone adds full brightness and the light face
         * comes out bold. Black stays keyed through the alpha. */
        for (i = 0; i < w * h; i++) {
            unsigned v = gray[i * 3];
            rgba[i * 4 + 0] = (unsigned char)(((rgb >> 16) & 0xff) * v / 255);
            rgba[i * 4 + 1] = (unsigned char)(((rgb >> 8) & 0xff) * v / 255);
            rgba[i * 4 + 2] = (unsigned char)((rgb & 0xff) * v / 255);
            rgba[i * 4 + 3] = (unsigned char)(v ? 255 : 0);
        }
        t = ezTextureFromPixels(rgba, w, h);
    }
    free(gray);
    free(rgba);
    return t;
}

/* The "CUSTOM SONG" version plate for a user song: the Version\version_NN
 * style (128x16, right-aligned ink to x=123, eight-pixel capitals on row 12,
 * the art's cyan), written once per run beside the packages so the badge
 * clip can take it as a texture path like any other. 0 for a shipped song, and
 * for an added one that says which of the games it is from. */
static int custom_version_plate(const char *key, char *out, size_t n)
{
    static int made;                 /* 0 untried, 1 written, -1 cannot */
    static char path[2048];
    char font[1024], dir[2048];

    if (!ez2_usersongs_dir(key, dir, sizeof dir) || ez2_usersongs_version(key) >= 0)
        return 0;
    /* the manifest's own plate first: version_19, rendered at the window's
     * scale like the nineteen before it (text/manifest.ini) */
    if (ez2_textspec_has("system/SongSelect/Version/version_19.abm")) {
        snprintf(out, n, SR("system\\SongSelect\\Version\\version_19.bmp"));
        return 1;
    }
    if (made == 0) {
        unsigned char plate[128 * 16 * 3];
        int i;

        made = -1;
        memset(plate, 0, sizeof plate);
        if (ez2_ttf_find(font, sizeof font) &&
            ez2_ttf_render_at(font, "CUSTOM SONG", plate, 128, 16, 123, 12, 8.0f, 0)) {
            for (i = 0; i < 128 * 16; i++) {
                unsigned v = plate[i * 3];
                plate[i * 3 + 0] = (unsigned char)(70 * v / 255);
                plate[i * 3 + 1] = (unsigned char)(225 * v / 255);
                plate[i * 3 + 2] = (unsigned char)(255 * v / 255);
            }
            snprintf(path, sizeof path, "%s/version_custom.abm", ez2_usersongs_root());
            if (ez2_abm_write(path, plate, 128, 16))
                made = 1;
        }
    }
    if (made < 0)
        return 0;
    snprintf(out, n, "%s", path);
    return 1;
}

static int tier_have(const SelectState *st, int have[4]);

/* The select's copy of an option counter (ez2/selectopts.h's rows). */
int *select_opt_counter(SelectState *st, ez2_optrow row)
{
    switch (row) {
    case EZ2_OPTROW_ORDER:  return &st->order;
    case EZ2_OPTROW_SKIN:   return &st->opt_a4;
    case EZ2_OPTROW_FADER:  return &st->opt_c8;
    case EZ2_OPTROW_PANEL:  return &st->opt_ee4;
    case EZ2_OPTROW_BGA:    return &st->opt_bga;
    case EZ2_OPTROW_AUTO:   return &st->opt_auto;
    case EZ2_OPTROW_SWITCH: return &st->opt_switch;
    case EZ2_OPTROW_DIM:    return &st->opt_dim;
    case EZ2_OPTROW_CATCHER:   return &st->opt_catcher;
    case EZ2_OPTROW_CATCHSKIN: return &st->opt_catchskin;
    case EZ2_OPTROW_TURN:      return &st->opt_turn;
    case EZ2_OPTROW_CATCH4D:   return &st->opt_c4d;
    default:                return 0;
    }
}

void select_opts_get(SelectOpts *o, const SelectState *st)
{
    o->order       = st->order;
    o->note_style  = st->opt_a4;
    o->auto_assist = st->opt_auto;
    o->fader       = st->opt_c8;
    o->panel       = st->opt_ee4;
    o->bga         = st->opt_bga;
    o->p2          = st->opts[1];
    o->p2_bga      = st->p2_bga;
}

void select_opts_set(SelectState *st, const SelectOpts *o)
{
    st->order    = o->order;
    st->opt_a4   = o->note_style > 0 ? o->note_style % 12 : 0;
    st->opt_auto = o->auto_assist;
    st->opt_c8   = o->fader;
    st->opt_ee4  = o->panel;
    st->opt_bga  = o->bga;
    st->opts[1]  = o->p2;
    st->p2_bga   = o->p2_bga;
}

/* 2P's own field for a row, 0 where the row is the credit's. */
static int *p2_field(SelectState *st, ez2_optrow row)
{
    switch (row) {
    case EZ2_OPTROW_ORDER: return &st->opts[1].order;
    case EZ2_OPTROW_SKIN:  return &st->opts[1].note_style;
    case EZ2_OPTROW_FADER: return &st->opts[1].fader;
    case EZ2_OPTROW_PANEL: return &st->opts[1].panel;
    case EZ2_OPTROW_BGA:   return &st->p2_bga;
    default:               return 0;
    }
}

static int p2_value(SelectState *st, ez2_optrow row)
{
    const int *f = p2_field(st, row);

    return f && *f >= 0 ? *f : *select_opt_counter(st, row);
}

static void p2_set(SelectState *st, ez2_optrow row, int v)
{
    *p2_field(st, row) = v;
    if (row == EZ2_OPTROW_BGA)
        st->opts[1].black = v < 0 ? -1 : v > 0;
}

/* The shared layer set it, for both: 2P follows again. (Unset and not a copy: a
 * shuffle the two share must stay one shuffle, ez2/playeropts.h.) */
static void p2_follow(SelectState *st, ez2_optrow row)
{
    if (g_p2_join && p2_field(st, row))
        p2_set(st, row, -1);
}

/* FX`fx` with the layer up: step the counter the mode's handler gives it.
 * 0 when that key has no arm on this page. */
int select_opt_press(SelectState *st, ez2_mode mode, int fx)
{
    ez2_optrow row = ez2_select_fx_row(mode, st->opt_page, fx);
    int *v = select_opt_counter(st, row);

    if (!v)
        return 0;
    *v = ez2_select_opt_next(mode, row, *v);
    p2_follow(st, row);
    return 1;
}

void select_opts_fx1(SelectState *st, int last)
{
    st->opt_page = st->p1_own ? 1 : st->opt_page >= last ? 0 : st->opt_page + 1;
    st->p1_own = 0;
    if (st->opt_page > 0)
        st->p2_opt_page = 0;        /* only one fits */
}

/* What 2P has been following becomes theirs, so that 1P's own can change. */
void select_opts_part(SelectOpts *o)
{
    if (o->p2.order < 0)      o->p2.order = o->order;
    if (o->p2.note_style < 0) o->p2.note_style = o->note_style;
    if (o->p2.fader < 0)      o->p2.fader = o->fader;
    if (o->p2.panel < 0)      o->p2.panel = o->panel;
    if (o->p2_bga < 0) {
        o->p2_bga = o->bga;
        o->p2.black = o->bga > 0;
    }
    if (g_mix_style2 < 0)
        g_mix_style2 = g_mix_style;
}

static void own_skin(SelectState *st, int side, int n, int frames)
{
    if (n <= 0)
        return;
    if (g_mix_style2 < 0)
        g_mix_style2 = g_mix_style;
    if (side) {
        g_mix_style2 = (g_mix_style2 + 1) % n;
        st->stylepanel2_at = frames;
    } else {
        g_mix_style = (g_mix_style + 1) % n;
        st->stylepanel_at = frames;
    }
}

/* 2P's panel is the port's own and has the keys pages' layout in every mode. */
static void own_step(SelectState *st, ez2_mode mode, int side, int page, int fx)
{
    ez2_optrow row = side ? ez2_select_fx_row(mode == EZ2_MODE_RUBY && fx == 4
                                              ? EZ2_MODE_RUBY : EZ2_MODE_5KEY, page, fx)
                          : ez2_select_fx_row(mode, page, fx);
    int *mine = side ? p2_field(st, row) : select_opt_counter(st, row);

    if (!mine)
        return;
    if (p2_field(st, row))
        p2_set(st, row, p2_value(st, row));     /* no longer 1P's */
    *mine = ez2_select_opt_next(mode, row, *mine);
    if (side)
        p2_set(st, row, *mine);
}

/* KEY3 pages the layer as FX1 does, KEY2, KEY4 and KEY5 are FX2, FX3 and FX4, the
 * pedal is the panel skin, KEY1 shuts it. What they use up is taken from `ev`. */
int select_own_keys(SelectState *st, const char *mode_name, EzInputEvent *ev, int nev,
                    int held[EZ2_PLAYERS], int may_open, int frames)
{
    ez2_mode mode = ez2_mode_from_name(mode_name);
    const int last = mode == EZ2_MODE_RUBY ? 1 : 2;
    int i, what = 0;

    if (!g_p2_join || mode == EZ2_MODE_CV2 || mode == EZ2_MODE_CATCH)
        return 0;
    for (i = 0; i < nev; i++) {
        int ch = ev[i].channel, side, key, page;

        if (ch == EZ_IN_START || ch == EZ_IN_P2_START) {
            held[ch == EZ_IN_P2_START] = ev[i].down;
            continue;
        }
        if (!ev[i].down)
            continue;
        if (ch >= EZ_IN_KEY1 && ch <= EZ_IN_KEY5) {
            side = 0;
            key = ch - EZ_IN_KEY1 + 1;
        } else if (ch >= EZ_IN_P2_KEY1 && ch <= EZ_IN_P2_KEY5) {
            side = 1;
            key = ch - EZ_IN_P2_KEY1 + 1;
        } else if (ch == EZ_IN_PEDAL || ch == EZ_IN_P2_PEDAL) {
            side = ch == EZ_IN_P2_PEDAL;
            key = 0;
        } else {
            continue;
        }
        page = side ? st->p2_opt_page : st->p1_own ? st->opt_page : 0;
        /* NOT THE OTHER PLAYER'S PAGE: their white keys shut it, their black
         * ones and their pedal stepped its panel skin, and START + KEY3 put
         * their own in its place. With 1P's up nothing on 2P's bank is left;
         * with 2P's up 1P still picks the song. */
        if (page < 1 && (side ? st->p1_own && st->opt_page > 0
                              : st->p2_opt_page > 0 && key == 3 && held[side])) {
            ev[i].down = 0;
            continue;
        }
        if (page < 1 && !(key == 3 && held[side] && may_open))
            continue;                   /* not a panel key: the screen's */
        if (key == 3 || key == 1) {
            page = key == 1 || page >= last ? 0 : page + 1;
            if (side) {
                st->p2_opt_page = page;
                if (page)
                    st->opt_page = 0;   /* only one fits */
            } else {
                st->p1_own = 1;
                st->opt_page = page;
                if (page)
                    st->p2_opt_page = 0;
            }
            what |= SELECT_OWN_TAB;
        } else if (key == 0) {
            own_skin(st, side, ez2_mode_style_count(mode), frames);
            what |= SELECT_OWN_SKIN;
        } else {
            own_step(st, mode, side, page, key == 5 ? 4 : key == 4 ? 3 : 2);
            what |= SELECT_OWN_STEP;
        }
        ev[i].down = 0;
    }
    return what;
}

/* The effector row's lamps say what the options are: what each key's counter
 * holds on the page shown (ez2_lamps_select_fx), CV2's four dials outright. */
void select_fx_lamps(ez2_mode mode, SelectState *st)
{
    int v[4] = { 0, 0, 0, 0 }, k;

    if (mode == EZ2_MODE_CV2) {
        v[0] = st->cv2_r;
        v[1] = st->cv2_speed;
        v[2] = st->cv2_note;
        v[3] = st->cv2_bp;
        ez2_lights_select_fx(-1, v);
        return;
    }
    for (k = 2; k <= 4 && st->opt_page > 0; k++) {
        const int *c = select_opt_counter(st, ez2_select_fx_row(mode, st->opt_page, k));

        /* EZ2Catch's page one holds the last two lit whatever they say */
        v[k - 1] = mode == EZ2_MODE_CATCH && st->opt_page == 1 && k > 2 ? 1 : c ? *c : 0;
    }
    ez2_lights_select_fx(st->opt_page, v);
}

/* THE TABS (ez2/selecttabs.h). A category's songs are the table's own list of it;
 * a player's are what they searched for on the card reader, or played last, or without
 * a card every song by its level, which the short strip has no other way to. As indices into `full`'s entries. */
static const ez2_songdb *g_by_level;

static int by_level(const void *a, const void *b)
{
    const int x = *(const int *)a, y = *(const int *)b;
    const int l = g_by_level->entries[x].steps[0].level, m = g_by_level->entries[y].steps[0].level;

    return l != m ? (l > m) - (l < m) : x - y;
}

static int cat_songs(const ez2_songdb *full, const char *mode_name, int cat, int *view, int max)
{
    int i, n;

    if (cat < EZ2_TAB_PLAYER)
        return ez2_songdb_category_view(full, cat, view, max);
    n = cards_played(cat - EZ2_TAB_PLAYER, mode_name, full, view, max);
    if (n > 0)
        return n;
    for (i = 0; i < full->count && n < max; i++)
        if (full->entries[i].steps[0].level > 0)
            view[n++] = i;
    g_by_level = full;
    qsort(view, (size_t)n, sizeof *view, by_level);
    return n;
}

static int word_room(const char *word)
{
    return ez2_tab_room(ez2_textspec_bank_width(word));
}

static void tabs_build(SelectState *st)
{
    int shown[EZ2_TAB_CATS] = { 0 }, i;
    char name[32];
    const float was = ez2_tabs_at(&st->tabs, st->cat);

    for (i = 0; i < EZ2_SONGDB_CATEGORIES; i++)
        shown[i] = st->has_cat[i];
    for (i = 0; ez2_usersongs_root() && i < ez2_usercats_count(); i++)
        shown[EZ2_SONGDB_CATEGORIES + i] = st->has_user[i] ? word_room(ez2_usercats_label(i)) : 0;
    for (i = 0; i < 2; i++) {
        cards_tab_name(i, name, sizeof name);
        shown[EZ2_TAB_PLAYER + i] = word_room(name);
    }
    ez2_tabs_build(&st->tabs, st->tabs_short, st->tabs_short || (st->tabs_own && cards_searching()) ? g_p2_join ? 2 : 1 : 0,
                   shown);
    st->tabs_who = cards_who();
    st->tabs_turn = cards_found_turn();
    st->strip_scroll += ez2_tabs_at(&st->tabs, st->cat) - was;
    for (i = 0; i < 2; i++) {               /* theirs may say another name now */
        ezTextureFree(st->catart[EZ2_TAB_PLAYER + i]);
        st->catart[EZ2_TAB_PLAYER + i] = 0;
    }
}

/* On the way into a mode's first select. */
void select_tabs_open(SelectState *st, const ez2_songdb *full, const char *mode_name)
{
    const ez2_mode m = ez2_mode_from_name(mode_name);
    int i, *view;

    st->tabs_own = !ez2_faithful() && m != EZ2_MODE_CV2 &&          /* they have no strip */
                   !(m >= EZ2_MODE_5RADIO && m <= EZ2_MODE_14RADIO);
    st->tabs_short = st->tabs_own && (g_cfg.song_tabs == 1 || (g_cfg.song_tabs == 0 && cards_reader()));
    for (i = 0; i < ez2_usercats_count(); i++)
        st->has_user[i] = full->groups[EZ2_SONGDB_CATEGORIES + i].count > 0;
    view = st->tabs_short && full->count > 0 ? (int *)malloc((size_t)full->count * sizeof *view) : 0;
    for (i = 0; i < EZ2_SONGDB_CATEGORIES; i++)
        st->has_cat[i] = !view || ez2_songdb_category_view(full, i, view, 1) > 0;
    free(view);
    st->has_cat[EZ2_SONGDB_CAT_HOT] = st->has_cat[EZ2_SONGDB_CAT_ALL] = 1;     /* where it opens */
    tabs_build(st);
}

int select_tab_there(const SelectState *st, int cat)
{
    return ez2_tabs_find(&st->tabs, cat) >= 0;
}


/* THE LIST, READ AHEAD (platform.h, ezTexturePrefetch). The titles are
 * rendered text now, a millisecond or several each, and a category switch
 * used to show them arriving one a frame (the owner, 2026-12-23). In order:
 * the rows round the cursor with their big discs, the first rows of the categories either side,
 * the rest of this one, then the mode's other songs. Asked again when the
 * page or the tier changes or the cursor has gone a screenful. */
#define PREFETCH_PATHS 600
#define PREFETCH_NEAR  32               /* rows of it with their big discs */

typedef struct {
    char *buf;                          /* PREFETCH_PATHS of 512 */
    const char *path[PREFETCH_PATHS];
    int n;
    const char *mode;
} PrefetchList;

/* A song's big disc: the tier's own (0 NM, HD, SHD, EX), which it may lack, or
 * a package's, which is every tier's. 1 when it is that. */
static int select_bigdisc_path(const ez2_song_entry *e, int tier, char *out, size_t n)
{
    static const char *const kSuffix[] = { "", "-hd", "-shd", "-ex" };

    if (ez2_usersongs_asset(e->key, "Disc", out, n))
        return 1;
    snprintf(out, n, SR("system\\disc\\%s%s.abm"), e->key,
             kSuffix[tier >= 0 && tier < 4 ? tier : 0]);
    return 0;
}

/* `tier` -1: a row alone, its big disc not wanted yet. */
static void prefetch_add(PrefetchList *l, const ez2_song_entry *e, int tier)
{
    char *p;

    if (l->n + 4 > PREFETCH_PATHS)
        return;
    if (tier >= 0) {
        int own;

        p = l->buf + (size_t)l->n * 512;
        own = select_bigdisc_path(e, tier, p, 512);
        l->path[l->n++] = p;
        if (tier > 0 && !own) {
            p += 512;
            select_bigdisc_path(e, 0, p, 512);
            l->path[l->n++] = p;
        }
    }
    p = l->buf + (size_t)l->n * 512;
    select_title_path(l->mode, e, p, 512);
    l->path[l->n++] = p;
    p += 512;
    if (select_disc_path(l->mode, e, p, 512))
        l->path[l->n++] = p;
}

/* `count` entries of a ring out from `at`, from the `from`th nearest on. */
static void prefetch_ring(PrefetchList *l, const ez2_song_entry *e, const int *view,
                          int count, int at, int from, int to, int tier)
{
    int k;

    for (k = from; k < to && k < count; k++) {
        int d = (k + 1) / 2, i = k & 1 ? at + d : at - d;

        i = ((i % count) + count) % count;
        prefetch_add(l, &e[view ? view[i] : i], tier);
    }
}

void select_prefetch(const SelectState *st, const ez2_songdb *page,
                     const ez2_songdb *full, const char *root, const char *mode_name)
{
    PrefetchList l;
    ez2_mode pm = ez2_mode_from_name(mode_name);
    int *view, away, side;

    if (!full || full->count <= 0 || page->count <= 0)
        return;
    away = st->cursor - g_prefetch.cursor;
    if (g_prefetch.full == full && g_prefetch.cat == st->cat &&
        g_prefetch.count == page->count && g_prefetch.tier == st->tier &&
        away < 12 && away > -12)
        return;
    g_prefetch.full = full;
    g_prefetch.cat = st->cat;
    g_prefetch.count = page->count;
    g_prefetch.cursor = st->cursor;
    g_prefetch.tier = st->tier;
    l.n = 0;
    l.mode = mode_name;
    l.buf = (char *)malloc((size_t)PREFETCH_PATHS * 512);
    view = (int *)malloc((size_t)full->count * sizeof *view);
    if (l.buf && view) {
        const ez2_song_entry *near[PREFETCH_NEAR];
        int k;

        for (k = 0; k < PREFETCH_NEAR && k < page->count; k++) {
            int d = (k + 1) / 2, i = k & 1 ? st->cursor + d : st->cursor - d;

            near[k] = &page->entries[((i % page->count) + page->count) % page->count];
        }
        ahead_charts(root, mode_name, near, k);
        prefetch_ring(&l, page->entries, 0, page->count, st->cursor, 0, PREFETCH_NEAR,
                      pm == EZ2_MODE_CV2 ? -1 : st->tier > 0 ? st->tier : 0);
        for (k = 0; k < 20 && pm != EZ2_MODE_CV2; k++) {    /* the cursor song's badge */
            char *p = l.buf + (size_t)l.n * 512;

            snprintf(p, 512, SR("System\\SongSelect\\Version\\version_%02d.bmp"), k);
            l.path[l.n++] = p;
        }
        /* the four radio modes and CV2 have no pager */
        for (side = 1; side >= -1 && pm != EZ2_MODE_CV2 &&
             !(pm >= EZ2_MODE_5RADIO && pm <= EZ2_MODE_14RADIO); side -= 2) {
            int n = cat_songs(full, mode_name, ez2_tabs_step(&st->tabs, pm, st->cat, side),
                              view, full->count);

            prefetch_ring(&l, full->entries, view, n, 0, 0, 24, -1);
        }
        prefetch_ring(&l, page->entries, 0, page->count, st->cursor, PREFETCH_NEAR,
                      page->count, -1);
        prefetch_ring(&l, full->entries, 0, full->count, 0, 0, full->count, -1);
        ezTexturePrefetch(l.path, l.n);
    }
    free(view);
    free(l.buf);
}

/* The select is left: the thread idles, what it made stays for the return. */
void select_prefetch_stop(void)
{
    ahead_stop();
    ezTexturePrefetch(0, 0);
    g_prefetch.full = 0;
}

/* A song of a player's search is there for one of its charts: that is the one it
 * opens at, unless the difficulty they have is one that was found too. */
static void search_tier(SelectState *st, const ez2_songdb *db, const char *mode_name)
{
    const int p = st->cat - EZ2_TAB_PLAYER;
    const unsigned found = p >= 0 && p < 2 && st->cursor >= 0 && st->cursor < db->count
                               ? cards_found_tiers(p, &db->entries[st->cursor]) : 0;
    int *t = p == 1 && select_two_tiers(mode_name) ? &st->tier2 : &st->tier;
    const int has = *t < 0 ? st->tier : *t;
    int k;

    if (!found || (has >= 0 && has < EZ2_SONGDB_STEPS && (found >> has & 1)))
        return;
    for (k = 0; !(found >> k & 1); k++)
        ;
    *t = k;
}

void select_refresh(SelectState *st, const ez2_songdb *db,
                           const char *root, const char *mode_name,
                           const ez2_select_wheel *wheel)
{
    int want[SELECT_CACHE];
    int nwant = 0;
    int i, k, top;

    /* WHAT THIS FRAME WILL ASK FOR. The rail first - it is what a player
     * reads - and then the text fallback's window for the no-layout case.
     * The two overlap almost entirely; duplicates are dropped here so the
     * eviction pass below cannot throw away a row the rail still wants. */
    if (wheel) {
        ez2_select_rail r;

        for (k = 0; k < ez2_select_rail_slots(wheel) && nwant < SELECT_CACHE;
             k++) {
            if (!ez2_select_rail_place(wheel, k, &r))
                continue;
            if (r.entry < 0 || r.entry >= db->count)
                continue;
            for (i = 0; i < nwant; i++)
                if (want[i] == r.entry)
                    break;
            if (i == nwant)
                want[nwant++] = r.entry;
        }
    }
    top = select_top(st, db->count);
    for (k = top; k < top + SELECT_ROWS && k < db->count &&
                  nwant < SELECT_CACHE; k++) {
        for (i = 0; i < nwant; i++)
            if (want[i] == k)
                break;
        if (i == nwant)
            want[nwant++] = k;
    }

    for (i = 0; i < SELECT_CACHE; i++) {
        if (st->rowtex[i].idx < 0)
            continue;
        for (k = 0; k < nwant; k++)
            if (want[k] == st->rowtex[i].idx)
                break;
        if (k == nwant)
            select_row_drop(&st->rowtex[i]);
    }
    /* NEAREST THE CURSOR FIRST. A page fill - the screen's entry, every
     * category switch - used to load every wanted row in one frame: two
     * textures each, ten or more rows, sixty milliseconds with the HD pack,
     * a hitch a player feels on every switch (the owner, 2026-09-05). */
    for (i = 1; i < nwant; i++) {
        int v = want[i], j = i;
        int dv = v - st->cursor < 0 ? st->cursor - v : v - st->cursor;

        while (j > 0) {
            int u = want[j - 1];
            int du = u - st->cursor < 0 ? st->cursor - u : u - st->cursor;

            if (du <= dv)
                break;
            want[j] = u;
            j--;
        }
        want[j] = v;
    }
    {
        double t0 = ezTimeMsF();
        int loaded = 0;

    /* EVERY ROW THE PREFETCH HAS READY, for up to three milliseconds: only
     * its upload is left, and a category usually comes up whole. A row still
     * on its way is left to it - loading it here is what dropped frames.
     *
     * WITHOUT THE PREFETCH, ONE ROW A FRAME. Three a frame was fine at a
     * millisecond a load; on
     * the cabinet a plate is rasterised and a disc decoded at several
     * milliseconds each inside a 16.7 ms frame that already spends four,
     * and a category change - every visible row new at once - dropped
     * frames "for a second or so" (the owner, 2026-09-05). The rows load
     * nearest the cursor first, so the centre fills within a few frames. */
    for (k = 0; k < nwant && loaded < 1; k++) {
        SelectRowTex *r;
        char path[512], disc[512];
        int has_disc, ready, dready = 1;

        if (select_row_find(st, want[k]))
            continue;
        r = select_row_find(st, -1);
        if (r == 0)
            break;            /* unreachable: the eviction freed the room */
        select_title_path(mode_name, &db->entries[want[k]], path, sizeof path);
        has_disc = select_disc_path(mode_name, &db->entries[want[k]], disc, sizeof disc);
        ready = ezTextureReady(path);
        if (has_disc)
            dready = ezTextureReady(disc);
        if (ready == 0 || dready == 0)
            continue;
        if (ready < 0 || dready < 0 || ezTimeMsF() - t0 > 3.0)
            loaded++;         /* the last this frame */
        r->idx = want[k];
        r->title = screen_texture_load(g_spec, path);
        if (has_disc)
            r->disc = screen_texture_load(g_spec, disc);
    }
    }

    /* EZ2_TRACE_SCREENS: how long the list stood with a row missing */
    {
        static int trace = -1;
        static double since;

        if (trace < 0)
            trace = getenv("EZ2_TRACE_SCREENS") != 0;
        for (k = 0; trace && k < nwant; k++)
            if (!select_row_find(st, want[k]))
                break;
        if (trace && k < nwant && since == 0.0) {
            since = ezTimeMsF();
        } else if (trace && nwant && k == nwant) {
            if (since > 0.0 || st->rows_for != st->cat + 1)
                printf("select: bank %d, %d rows up after %.0f ms\n", st->cat, nwant,
                       since > 0.0 ? ezTimeMsF() - since : 0.0);
            st->rows_for = st->cat + 1;
            since = 0.0;
        }
    }

    /* The cursor song's big disc, per tier where the tree has one. ONCE PER
     * CURSOR AND TIER, whether or not a disc came of it: the `!st->bigdisc`
     * retry this carried made a song with no disc - a package whose bmson
     * had no jacket - re-read its song.ini and rescan system\disc (a
     * thousand-odd files, case-insensitively, twice) on EVERY frame it was
     * under the cursor: "Tokyo Rhythm makes the game lag when the focus is
     * on it" (the owner, 2026-09-05). */
    if (st->cursor >= 0 && st->cursor < db->count &&
        (st->bigdisc_for != st->cursor || st->bigdisc_tier != st->tier)) {
        const ez2_song_entry *e = &db->entries[st->cursor];
        char own[2048], base[2048];
        int t = st->tier >= 0 && st->tier < 4 ? st->tier : 0;
        int all = select_bigdisc_path(e, t, own, sizeof own);
        int have = ezTextureReady(own), nm = 1;
        static double disc_since;       /* EZ2_TRACE_SCREENS: waited for since */

        if (t > 0 && !all) {
            select_bigdisc_path(e, 0, base, sizeof base);
            nm = ezTextureReady(base);
        } else {
            snprintf(base, sizeof base, "%s", own);
        }
        /* ON ITS WAY: LEFT TO THE PREFETCH. A disc is thirty milliseconds of
         * a hard disk, the first of the folder ten times that, and the wheel
         * stood still for it on every song it had not shown yet (the owner,
         * 2026-12-24). The wheel draws the small one until it is there. */
        if (have != 0 && nm != 0) {
            char full[2048];
            const char *at = own;

            if (st->bigdisc) { ezTextureFree(st->bigdisc); st->bigdisc = 0; }
            if (st->bigdisc_nm) { ezTextureFree(st->bigdisc_nm); st->bigdisc_nm = 0; }
            /* nobody made it: found first, a tier's own being often absent */
            if (have < 0 && !all) {
                at = ez2_vfs_resolve(root, own, full, sizeof full) ? full : 0;
            }
            if (at)
                st->bigdisc = screen_texture_load(g_spec, at);
            /* the NM face: in its place, or for the swing's under-180 half */
            if (t > 0 && (all || nm > 0 || ez2_vfs_resolve(root, base, full, sizeof full))) {
                EzTexture *face = screen_texture_load(g_spec, all || nm > 0 ? base : full);

                if (st->bigdisc)
                    st->bigdisc_nm = face;
                else
                    st->bigdisc = face;
            }
            st->bigdisc_for = st->cursor;
            st->bigdisc_tier = st->tier;
            if (disc_since > 0.0 && getenv("EZ2_TRACE_SCREENS"))
                printf("select: disc of %s up after %.0f ms\n", e->key, ezTimeMsF() - disc_since);
            disc_since = 0.0;
        } else if (disc_since == 0.0) {
            disc_since = ezTimeMsF();
        }
    }

    /* The cursor song's ranking table, keyed like the big disc - the game
     * reloads it on every move (loadRankingFile @0x431420); an absent file
     * comes back as the EZ2AC_FN defaults, which is what a fresh tree shows. */
    if (st->cursor >= 0 && st->cursor < db->count &&
        st->rank_for != st->cursor) {
        ez2_mode_ranking_load(root, mode_name, db->entries[st->cursor].key, 0,
                              &st->ranktab);
        st->rank_for = st->cursor;
    }
    /* ONCE, FOUND OR NOT. TT_DiscCur.str names tt_disccur.bmp, _m and _grow,
     * which the shipped trees do not carry, so the clip does not load - and
     * `if (!st->disccur)` asked again every frame: three failed opens and
     * three console lines a frame, a laggy select on the cabinet (the owner,
     * 2026-10-02). Same rule as the lookups keyed on the cursor above. */
    if (!st->disccur && !st->disccur_tried) {
        char full[2048];
        st->disccur_tried = 1;
        if (ez2_vfs_resolve(root, SR("system\\SongSelect\\TT_DiscCur.str"), full, sizeof full))
            st->disccur = screen_clip_load(g_spec, full);
    }
    if (!st->verbadge && !st->verbadge_tried) {
        char full[2048];
        st->verbadge_tried = 1;
        if (ez2_vfs_resolve(root, SR("system\\SongSelect\\Version\\ani_Version.str"), full, sizeof full))
            st->verbadge = screen_clip_load(g_spec, full);
        st->verbadge_for = -1;
    }
    if (st->verbadge && st->cursor >= 0 && st->cursor < db->count &&
        st->verbadge_for != st->cursor) {
        const ez2_song_entry *e = &db->entries[st->cursor];
        char plate[2048];
        int kind = e->kind >= 0 && e->kind < EZ2_SONGDB_VERSIONS ? e->kind : 0;

        if (!custom_version_plate(e->key, plate, sizeof plate))
            snprintf(plate, sizeof plate,
                     SR("System\\SongSelect\\Version\\version_%02d.bmp"), kind);
        ez2_bga_clip_set_texture(st->verbadge, 1, 0, plate);
        st->verbadge_frame = 0;
        st->verbadge_for = st->cursor;
    }

    if (st->charts_for == st->cursor)
        return;
    st->chart_count = 0;
    if (st->cursor >= 0 && st->cursor < db->count)
        st->chart_count = ez2_songdb_charts(root, &db->entries[st->cursor],
                                            mode_name, 1, st->charts,
                                            EZ2_SONGDB_STEPS);
    st->charts_for = st->cursor;
    search_tier(st, db, mode_name);

    /* THE GAME'S COLUMN IS NOT KEPT HERE. m4458d0 @0x4458d0's clamp runs on
     * every browse tick and steps a missing tier DOWN one (EX -> SHD -> HD),
     * select_tier_tick below; the port used to drop to the song's first
     * chart, NM. What stays is the port's rule for a song the game's column
     * cannot describe - no NM chart: a radio stage, an import without one. */
    st->tier_chart = st->tier;
    if (tier_have(st, 0))
        return;
    for (i = 0; i < st->chart_count; i++)
        if (st->charts[i].tier == st->tier)
            return;
    st->tier = st->chart_count ? st->charts[0].tier : 0;
    st->tier_chart = st->tier;
}

/* THE DIFFICULTY COLUMN, the original's (ez2/selectwheel.h). `have` is the
 * cursor song's four levels as the row carries them - a chart at that tier.
 * Returns 1 when the song has NM, which the game's column takes as given. */
static int tier_have(const SelectState *st, int have[4])
{
    int i, h[4] = { 0, 0, 0, 0 };

    for (i = 0; i < st->chart_count; i++)
        if (st->charts[i].tier >= EZ2_TIER_NM && st->charts[i].tier <= EZ2_TIER_EX)
            h[st->charts[i].tier] = 1;
    if (have)
        memcpy(have, h, sizeof h);
    return h[EZ2_TIER_NM];
}

/* clampCursor, once: the tick's m4458d0 on the wheel, m444ae0 on the
 * difficulty page. Both return at once with the option panel up
 * (f_20c6bc), so the caller skips it then. */
void select_tier_tick(SelectState *st)
{
    int have[4];

    if (!tier_have(st, have))
        return;
    st->tier_chart = ez2_select_tier_clamp(&st->tier, have);
}

/* One step of the column: -1 toward NM (key 0x0b), +1 toward EX (0x0d).
 * Returns 1 when it moved (LevelChange), 0 when it did not (NoLevelChange),
 * -1 when the song has no column to step. */
int select_tier_move(SelectState *st, int dir)
{
    int have[4], k, cur = -1, next;

    if (tier_have(st, have)) {
        next = ez2_faithful() ? ez2_select_tier_step(st->tier, dir, have)
                              : ez2_select_tier_next(st->tier, dir, have);
        if (next == st->tier)
            return 0;
        st->tier = next;       /* the tick's clamp follows (select_tier_tick) */
        return 1;
    }
    /* no NM: the chart list, as before */
    for (k = 0; k < st->chart_count; k++)
        if (st->charts[k].tier == st->tier)
            cur = k;
    if (cur < 0)
        return -1;
    next = cur + (dir > 0 ? 1 : -1);
    if (next < 0 || next >= st->chart_count)
        return 0;
    st->tier = st->tier_chart = st->charts[next].tier;
    return 1;
}

/* 2P'S OWN DIFFICULTY. Off where the original's rules are asked for, in the
 * radio modes (a course has its charts), CV2Mix (one chart a song) and
 * EZ2Catch (one player). */
int select_two_tiers(const char *mode_name)
{
    ez2_mode m = ez2_mode_from_name(mode_name);

    return g_p2_join && !ez2_faithful() && m != EZ2_MODE_CV2 && m != EZ2_MODE_CATCH &&
           !(m >= EZ2_MODE_5RADIO && m <= EZ2_MODE_14RADIO);
}

/* A chart at that tier, and one that goes with 1P's - as far as is known: a
 * song just come to is taken to have it until its charts have been read. */
static int tier2_there(const SelectState *st, int tier)
{
    int i, one = st->tier_chart;

    if (tier < 0 || tier >= EZ2_SONGDB_STEPS)
        return 0;
    for (i = 0; i < st->chart_count && st->charts[i].tier != tier; i++)
        ;
    if (i >= st->chart_count)
        return 0;
    return tier == one || one < 0 || one >= EZ2_SONGDB_STEPS || !st->fits_known ||
           st->fits_for != st->cursor || st->fits[one][tier];
}

int select_tier2(SelectState *st)
{
    int d;

    if (st->tier2 < 0)
        return st->tier_chart;
    for (d = 0; d < EZ2_SONGDB_STEPS; d++) {    /* below first, as the game's column */
        if (tier2_there(st, st->tier2 - d))
            return st->tier2 - d;
        if (tier2_there(st, st->tier2 + d))
            return st->tier2 + d;
    }
    return st->tier_chart;
}

/* As select_tier_move, to the next they can have. */
int select_tier2_move(SelectState *st, int dir)
{
    int t = select_tier2(st);

    for (t += dir; t >= 0 && t < EZ2_SONGDB_STEPS; t += dir)
        if (tier2_there(st, t)) {
            st->tier2 = t;
            return 1;
        }
    return 0;
}

/* Which charts of the cursor's song go together, asked once it rests. */
void select_pairs_tick(SelectState *st, const char *mode_name, int wait)
{
    char at[EZ2_SONGDB_STEPS][1024];
    int i, got;

    if (st->fits_for != st->cursor) {
        st->fits_for = st->cursor;
        st->fits_rest = 0;
        st->fits_known = 0;
    }
    if (st->fits_known || st->charts_for != st->cursor)
        return;
    if (st->fits_rest >= 0) {
        if (++st->fits_rest < 8 && !wait)
            return;
        st->fits_rest = -1;                     /* asked */
        memset(at, 0, sizeof at);
        for (i = 0; i < st->chart_count; i++)
            if (st->charts[i].tier >= 0 && st->charts[i].tier < EZ2_SONGDB_STEPS)
                snprintf(at[st->charts[i].tier], sizeof at[0], "%s", st->charts[i].path);
        ahead_pairs((const char (*)[1024])at, ez2_mode_from_name(mode_name));
    }
    got = ahead_pairs_take(st->fits, wait);
    if (got > 0)
        st->fits_known = 1;
    else if (got < 0)
        st->fits_rest = 0;                      /* it was dropped: again */
}

/* THE WHEEL. Every visible row shows the song's own pictures - the disc at
 * the left, the 256x32 title beside it - the way the cabinet's select does,
 * with the text key as the fallback for a row whose asset is missing.
 * `stage`/`rounds` are the session's position, 0/0 outside a session. */
/* The BACKGROUND is the caller's: an opaque fill without a backdrop, the
 * screen's own movie plus a dark veil with one. */
/* The BPM readout - m434080 @0x434080 (src/songselectpage.cpp) transcribed:
 * both values printed through a magnitude-picked zero-pad into "DDD.DD",
 * drawn right-to-left in 16px glyphs, 7px a step and 5px around the point,
 * leading zeros and a trailing ".00"/"0" trimmed; the high value first, and
 * only a non-zero low value brings the range dash at wx-3 with its own text
 * 11px on. The songdb's per-step floats are the same pair the game's row
 * carries at +0x344/+0x348 - `a` is zero on every shipped entry, so the
 * dash path is data-dead today, and drawn anyway for the day it is not. */
static float bpm_walk(SelectState *st, const char *buf, int start, int stop,
                      float wx, float y)
{
    int i;

    for (i = start - 1; i >= stop; i--) {
        int g = buf[i] - '0';

        if (g == -2)
            g = 10;
        if (g >= 0 && g <= 10 && st->bpmglyph[g])
            draw_texture(st->bpmglyph[g], wx, y, 16.0f, 16.0f, 0xffffffff);
        /* The original reads buf[i-1] even at i == 0 (a byte before the
         * buffer - its own bug, spacing-only); the port stops at the edge. */
        if ((i > 0 && buf[i - 1] == '.') || g == 10)
            wx -= 5.0f;
        else
            wx -= 7.0f;
    }
    return wx;
}

static void bpm_format(float v, char *buf, size_t n)
{
    if (v >= 100.0f)
        snprintf(buf, n, "%3.2f", (double)v);
    else if (v >= 10.0f)
        snprintf(buf, n, "0%3.2f", (double)v);
    else
        snprintf(buf, n, "00%3.2f", (double)v);
}

static void draw_bpm_readout(SelectState *st, float x, float y,
                             float lo, float hi)
{
    char  bufA[8], bufB[8];
    float wx = x;
    int   stop1 = 0, stop2 = 0, i = 6, start2 = 6;

    if (!st->bpm_tried) {
        char p[64];
        int  k;

        st->bpm_tried = 1;
        for (k = 0; k < 12; k++) {
            snprintf(p, sizeof p, SR("System\\SongSelect\\bpm\\bpm_%02d.bmp"), k);
            st->bpmglyph[k] = screen_texture_load(g_spec, p);
        }
    }
    if (hi <= 0.0f)
        return;

    bpm_format(lo, bufA, sizeof bufA);
    bpm_format(hi, bufB, sizeof bufB);

    ezSetBlend(2, 2);
    if (bufB[0] == '0')
        stop1 = 1 + (bufB[1] == '0');
    if (bufB[4] == '0') {
        if (bufB[5] == '0')
            i = 3;
    } else if (bufB[5] == '0') {
        i = 5;
    }
    wx = bpm_walk(st, bufB, i, stop1, wx, y);

    if (lo != 0.0f) {
        if (bufA[0] == '0')
            stop2 = 1 + (bufA[1] == '0');
        if (bufA[4] == '0') {
            if (bufA[5] == '0')
                start2 = 3;
        } else if (bufA[5] == '0') {
            start2 = 5;
        }
        if (st->bpmglyph[11])
            draw_texture(st->bpmglyph[11], wx - 3.0f, y, 16.0f, 16.0f,
                         0xffffffff);
        wx -= 11.0f;
        (void)bpm_walk(st, bufA, start2, stop2, wx, y);
    }
    ezSetBlend(5, 6);
}

/* CV2'S FOUR DIALS, cells 5..8 of the effector readout - inputCV2Mix
 * @0x441fa0's tail (../../src/songselectinput.cpp:4161):
 *
 *   cell 8  efR_%02d      [g_37dcecc]   reverse
 *   cell 7  efSpeed_%02d  [g_37dcef8]   the 0..20 speed index
 *   cell 6  efnote_%02d   [g_37dcea4]   note skin, forced to 0 on sub-mode 8
 *   cell 5  efbp_%02d     [g_1b2eb7c]   the BP readout
 *
 * Each texture is the counter PLUS ONE, the way the ctor's loops number
 * them. Called on load and after every step. */
void cv2_fx_stamp(SelectState *st)
{
    static const char *const kName[4] = { "efbp", "efnote", "efSpeed", "efR" };
    int v[4];
    int i;

    if (!st->cv2_fx)
        return;
    v[0] = st->cv2_bp;
    v[1] = st->cv2_note;
    v[2] = st->cv2_speed;
    v[3] = st->cv2_r;
    for (i = 0; i < 4; i++) {
        char p[160];

        if (v[i] < 0)
            v[i] = 0;
        snprintf(p, sizeof p,
                 SR("System\\cv2mix\\modeselect\\effector\\%s_%02d.bmp"),
                 kName[i], v[i] + 1);
        ez2_bga_clip_set_texture(st->cv2_fx, 5 + i, 0, p);
    }
}

/* One press of the effector row on the CV2 select. `which` is 0..3 for
 * FX1..FX4, `kind` the cursor song's CV2 sub-mode byte (the original's
 * g_selectedKey, which m4391b0 also publishes as g_mixStyle) and `name` its
 * variant-stripped title, both of which the speed ladder reads. */
void cv2_fx_press(SelectState *st, int which, int kind, const char *name)
{
    int ambit = name && strcasecmp(name, "11ambit") == 0;

    switch (which) {
    case 0:                                  /* FX1 - reverse */
        st->cv2_r = (st->cv2_r + 1) % 2;
        p2_follow(st, EZ2_OPTROW_ORDER);     /* the row is both sides' */
        break;
    case 1:                                  /* FX2 - the speed dial */
        st->cv2_speed++;
        if (ambit) {
            /* ONE SONG HAS A FLOOR OF TWO, and the wrap honours it. */
            if (st->cv2_speed == 0 || st->cv2_speed >= 0x15)
                st->cv2_speed = 2;
        } else if (kind == 7) {
            /* StreetMix1st's dial is four stops, not twenty-one: the
             * handler hops 1 -> 2, 3 -> 6, 7 -> 10 and wraps past 10. */
            if (st->cv2_speed == 1)      st->cv2_speed = 2;
            else if (st->cv2_speed == 3) st->cv2_speed = 6;
            else if (st->cv2_speed == 7) st->cv2_speed = 0xa;
            else if (st->cv2_speed >= 0xb) st->cv2_speed = 0;
        } else if (st->cv2_speed >= 0x15) {
            st->cv2_speed = 0;
        }
        if (g_p2_join)
            st->opts[1].speed_index = -1;
        break;
    case 2:                                  /* FX3 - the note skin */
        if (kind == 8)                       /* `if (g_selectedKey != 8)` */
            break;
        st->cv2_note = (st->cv2_note + 1) % 2;
        p2_follow(st, EZ2_OPTROW_SKIN);
        break;
    default:                                 /* FX4 - the BP readout */
        st->cv2_bp = (st->cv2_bp + 1) % 2;
        break;
    }
    cv2_fx_stamp(st);
}

/* inputCV2Mix's tail, every tick for the cursor song (ez2_cv2_opts_tick):
 * scrolling onto 11ambit, a sub-mode 8 or a StreetMix1st song corrects the
 * dials with no press. The port used to apply these only in cv2_fx_press. */
void cv2_fx_tick(SelectState *st, const ez2_songdb *db)
{
    const ez2_song_entry *e;
    char stem[160];

    if (st->cursor < 0 || st->cursor >= db->count)
        return;
    e = &db->entries[st->cursor];
    snprintf(stem, sizeof stem, "%s", e->name[0] ? e->name : e->key);
    strip_variant(stem);
    if (ez2_cv2_opts_tick(e->kind, strcasecmp(stem, "11ambit") == 0,
                          &st->cv2_speed, &st->cv2_note))
        cv2_fx_stamp(st);
}

/* PUT THE TABLE IN THE WHEEL'S ORDER. The game builds its entry array from
 * `stage.ini`'s ALLSONG and looks each song's metadata up in `song.bin`
 * (SongSelectDirector's ctor @0x435390, ../../src/songselectctor.cpp:432);
 * the port loaded `song.bin` and used ITS order for the wheel. For every keys
 * mode the two agree, which is why this went unnoticed - but CV2Mix's songs
 * are folders named `1`..`99`, ALLSONG lists them in order and the table does
 * not, so its wheel came out shuffled. The disc art went with it: the ctor
 * indexes `cv2disc_%02d.bmp` by LOOP POSITION, `i + 1`, so a mis-ordered list
 * also hands every song the wrong disc.
 *
 * Entries ALLSONG does not name keep their table order at the end rather than
 * being dropped. The game would not show them at all, but silently losing a
 * song to a parse slip is the worse failure of the two. */
void order_by_allsong(const char *root, const char *mode_name,
                             const char *exe, ez2_songdb *db)
{
    char (*keys)[EZ2_STAGEINI_KEY];
    ez2_song_entry *ordered;
    char *taken;
    int n, i, k, w = 0;

    if (!db || db->count <= 0 || !root || !mode_name || !exe)
        return;
    keys = malloc((size_t)db->count * sizeof *keys);
    ordered = calloc((size_t)db->count, sizeof *ordered);
    taken = calloc((size_t)db->count, 1);
    if (!keys || !ordered || !taken) { free(keys); free(ordered); free(taken); return; }

    n = ez2_stageini_allsong(root, mode_name, exe, keys, db->count);
    if (n <= 0) { free(keys); free(ordered); free(taken); return; }

    for (i = 0; i < n && w < db->count; i++)
        for (k = 0; k < db->count; k++)
            if (!taken[k] && strcasecmp(db->entries[k].key, keys[i]) == 0) {
                ordered[w++] = db->entries[k];
                taken[k] = 1;
                break;
            }
    for (k = 0; k < db->count && w < db->count; k++)
        if (!taken[k])
            ordered[w++] = db->entries[k];

    memcpy(db->entries, ordered, (size_t)db->count * sizeof *ordered);
    free(keys); free(ordered); free(taken);
}

/* Seed the select PAGE from one category, the way the game's page seed
 * m435070 @0x435070 copies the matching rows into the director's own page
 * table. `cat` out of range (or a category this table resolves nothing
 * from) falls back to the WHOLE table - a port choice, so `--song`
 * preselects and thin categories degrade to browsable rather than empty. */
void seed_page(const ez2_songdb *full, const char *mode_name, int cat, ez2_songdb *page)
{
    int *view = 0;
    int n = 0, i;

    free(page->entries);
    memset(page, 0, sizeof *page);
    if (full->count <= 0)
        return;
    view = (int *)malloc((size_t)full->count * sizeof *view);
    if (view)
        n = cat_songs(full, mode_name, cat, view, full->count);
    page->entries = (ez2_song_entry *)
        calloc((size_t)(n > 0 ? n : full->count), sizeof *page->entries);
    if (!page->entries) { free(view); return; }
    if (n > 0) {
        for (i = 0; i < n; i++)
            page->entries[i] = full->entries[view[i]];
        page->count = n;
    } else if (cat < 0 || cat >= EZ2_TAB_CATS) {
        /* no category at all - the --song path - is the whole table */
        memcpy(page->entries, full->entries,
               (size_t)full->count * sizeof *page->entries);
        page->count = full->count;
    } else {
        /* A CATEGORY WITH NOTHING IN IT FOR THIS MODE IS EMPTY, not the whole
         * table: the CUSTOM bank showed every shipped song in a mode none of
         * the packages had a chart for (the owner, 2026-09-05). */
        page->count = 0;
    }
    free(view);
}

/* The plate of an added tab: a bank's name, or a player's. */
static void word_plate(SelectState *st, int g, const char *rel, const char *word)
{
    const int room = st->tabs.room[g];
    const int w = ez2_tab_picture(room, &st->catart_mid[g]);

    if (ez2_textspec_bank(rel, word, w, st->catart_mid[g], room))
        st->catart[g] = screen_texture_load(g_spec, rel);
    if (!st->catart[g])
        st->catart[g] = label_texture(word, w, 16, st->catart_mid[g], 13, 11.0f, 1, 0xffffff, 1, room);
}

/* The category strip - drawGenreStrip @0x432200: the 47 banks on a
 * 4700-unit ring, each at x = pos*0.45 + 10, y = 58, natural size under
 * blend 2,2 - the current one in the select's own bright cyan, the rest in
 * the dim blue. */
static void cat_art_load(SelectState *st)
{
    int i;

    if (!st->cat_tried) {
        char p[64];

        st->cat_tried = 1;
        /* the game's 47, then the port's own banks. Which banks exist, in what
         * order, and what they are called is `categories.ini`
         * (ez2/usercats.h), not this file. */
        for (i = 0; i < EZ2_SONGDB_CATEGORIES; i++) {
            if (!select_tab_there(st, i))
                continue;
            snprintf(p, sizeof p,
                     SR("System\\SongSelect\\Sortimage\\category_%02d.bmp"), i + 1);
            st->catart[i] = screen_texture_load(g_spec, p);
            st->catart_mid[i] = 62;
        }
        /* Each user bank's tab: its `Art` if the file names one and the tree
         * has it (the manifest's own plate goes through the same load, so it
         * is rendered at the window's scale like the 47 before it), else the
         * label rendered in the Sortimage style - measured off the shipped
         * ones: 128x16, a LIGHT geometric sans, centred on x=62, eleven-pixel
         * capitals sitting on row 13, white for the strip's tint (ttf.h's
         * light face: Fira Sans Light). A long one has more room on the strip
         * and a wider picture (selecttabs.h). */
        for (i = 0; i < ez2_usercats_count(); i++) {
            int g = EZ2_SONGDB_CATEGORIES + i;
            const char *art = ez2_usercats_art(i);

            st->catart[g] = 0;
            if (!select_tab_there(st, g))
                continue;
            if (art && art[0]) {        /* only what the file names */
                snprintf(p, sizeof p,
                         "System\\SongSelect\\Sortimage\\%s", art);
                st->catart[g] = screen_texture_load(g_spec, p);
                st->catart_mid[g] = 62;
            }
            if (!st->catart[g]) {       /* at the window's scale, as the 47 are */
                snprintf(p, sizeof p, "system/SongSelect/Sortimage/bank_%02d.abm", i + 1);
                word_plate(st, g, p, ez2_usercats_label(i));
            }
        }
    }
    for (i = 0; i < 2; i++) {               /* the players', in the room a name has */
        const int g = EZ2_TAB_PLAYER + i;
        char p[64], name[32];

        if (st->catart[g] || !select_tab_there(st, g))
            continue;
        cards_tab_name(i, name, sizeof name);
        snprintf(p, sizeof p, "system/SongSelect/Sortimage/player_%d.abm", i + 1);
        word_plate(st, g, p, name);
    }
}

static void draw_cat_strip(SelectState *st)
{
    int i;

    cat_art_load(st);
    ezSetBlend(2, 2);
    for (i = 0; i < st->tabs.n; i++) {
        const int g = st->tabs.cat[i];
        float ring = st->tabs.ring;
        float pos = st->tabs.at[i] - st->strip_scroll;

        if (pos > ring / 2)
            pos -= ring;
        if (-ring / 2 > pos)
            pos += ring;
        /* the short ring comes round again before the picture ends */
        for (; pos < 2500.0f && st->catart[g]; pos += ring)
            if (pos > -1500.0f)
                draw_texture(st->catart[g], pos * 0.45f + 72.0f - (float)st->catart_mid[g], 58.0f,
                             0.0f, 0.0f,
                             g == st->cat ? 0xff46e1ffu : 0xff1e4678u);
    }
    ezSetBlend(5, 6);
}

/* The strip's ease - m4445c0's tail: a third of the ring-shortest way per
 * tick, snapping in the one-unit bands at zero and at the seam, then the
 * rewrap into [0, 4700]. */
static void ease_cat_strip(SelectState *st)
{
    float ring = st->tabs.n ? st->tabs.ring : EZ2_SONGDB_CATEGORIES * 100.0f;
    float target = ez2_tabs_at(&st->tabs, st->cat);
    float delta = target - st->strip_scroll;
    float t;

    if (delta > ring / 2) {
        st->strip_scroll -= (ring - delta) * 0.33333334f;
    } else {
        t = delta;
        if (-ring / 2 > delta)
            t = delta + ring;
        st->strip_scroll += t * 0.33333334f;
    }
    if (1.0f > delta && delta > -1.0f)
        st->strip_scroll = target;
    if (-(ring - 1.0f) > delta && delta > -(ring + 1.0f))
        st->strip_scroll = target;
    if (st->strip_scroll > ring)
        st->strip_scroll -= ring;
    if (0.0f > st->strip_scroll)
        st->strip_scroll += ring;
}

/* One difficulty plate - drawDifficulty @0x432930 (src/songselectdiff.cpp,
 * decoded): the _m shadow half a pixel down-right under blend 9,6, the level
 * bar squarely on the position under 2,2 - bright blue 0xff46e1ff when this
 * column is the selection, grey 0xdcdcdcdc when not. Levels at or past 0x15
 * use the single alv_23 pair; below it the ALV_00..ALV_20 run. */
/* THE PAGE ON A WIDE CANVAS. The original's is one 640 block; centred in 16:9
 * it leaves two idle strips and a list that starts in mid-air. Here its parts
 * go where the width wants them: the title, the list and 1P on the left edge;
 * the clock, the ranking, the hint and 2P on the right one; the disc and its
 * levels, larger, in the middle of what is left. Every part keeps its own
 * coordinates and is drawn under an anchor, so 4:3 is the original to the
 * pixel. Not for CV2, whose page is one piece of art, nor for the radio
 * modes, nor where the user centres the whole interface. */
typedef struct SelWide {
    int   on;
    float s, dx, dy;        /* the disc's group */
} SelWide;

#define SEL_LIST_R  307.0f  /* the list panel's end, its cursor included */
#define SEL_RANK_W  126.0f  /* the ranking at the right edge */
#define SEL_DISC_X  472.0f  /* the focused disc's centre */

static SelWide select_wide(const char *mode_name)
{
    ez2_mode m = ez2_mode_from_name(mode_name);
    SelWide w = { 0, 1.0f, 0.0f, 0.0f };
    int cw = 640, ch = 480;
    float room;

    ezGetCanvas(&cw, &ch);
    if (cw < 740 || g_ui_anchor != EZ2_ANCHOR_CENTER ||
        g_bg_anchor != EZ2_ANCHOR_COVER || m == EZ2_MODE_CV2 ||
        (m >= EZ2_MODE_5RADIO && m <= EZ2_MODE_14RADIO))
        return w;
    room = (float)cw - SEL_LIST_R - SEL_RANK_W;
    w.on = 1;
    w.s = room / 337.0f;                /* 1.25 of the original at 16:9 */
    if (w.s > 1.25f) w.s = 1.25f;
    if (w.s < 1.0f)  w.s = 1.0f;
    w.dx = SEL_LIST_R + room * 0.5f - SEL_DISC_X * w.s;
    w.dy = -248.0f * (w.s - 1.0f);      /* its levels stay over the credits */
    return w;
}

static void wide_push(const SelWide *w, int anchor)
{
    if (w->on)
        ezPushAnchor(anchor);
}

static void wide_push_disc(const SelWide *w)
{
    if (w->on)
        ezPushPlace(w->s, w->dx, w->dy);
}

static void wide_pop(const SelWide *w)
{
    if (w->on)
        ezPopAnchor();
}

/* THE LIST PANEL ON A WIDE CANVAS. The page is authored for 640: its panels
 * bleed a few units past the picture's edge and stop, which in 16:9 leaves a
 * strip of bright backdrop beside a dark list. Each picture that reaches an
 * edge is carried on to the canvas's own by repeating its last column, in the
 * state it was just drawn with. At 4:3 the gutter is zero and nothing draws. */
static void edge_extend(EzTexture *t, const float *xy, const float *uv,
                        unsigned int argb, int at_left)
{
    float l = xy[0], r = xy[2], q[8], e[4], lo, hi, over;
    int cw = 640, ch = 480, k, tw = 0, th = 0, gl = 0;

    ezGetCanvas(&cw, &ch);
    /* the canvas's own edges as the picture's anchor sees them */
    lo = at_left ? 0.0f : -(float)(cw - 640) / 2.0f;
    hi = lo + (float)cw;
    if (cw <= 640 || t == 0 || xy[6] != l || xy[4] != r || r - l < 256.0f)
        return;
    ezTextureGLSize(t, &gl, &th);
    ezTextureSize(t, &tw, &th);
    if (tw <= 0)
        return;
    /* a picture whose uv stay inside it is clamped there, and a second coat of
     * a see-through shade would show as a line */
    over = uv[0] >= 0.0f && uv[0] + uv[2] <= 1.0f ? 0.0f : 1.0f;
    for (k = 0; k < 2; k++) {
        /* on the left, one unit over the picture: its first column is filtered with
         * the opposite edge (the textures repeat), a line 4:3 keeps off
         * the screen */
        float from = k ? r : lo, to = k ? hi : l + over;

        if ((k ? r < 639.0f : l > 0.0f) || from >= to)
            continue;
        /* A PACK PICTURE WIDER THAN THE PAGE CARRIES ITS OWN LEFT SIDE at the
         * end of its rows, past what the right of a wide canvas shows, as if
         * the picture stood again one width to the left (CV2's header and
         * footer: 1024 units for a page of 640). The game's own art has
         * nothing there. */
        if (k == 0 && xy[2] - xy[0] >= 1000.0f && uv[0] == 0.0f && uv[2] == 1.0f &&
            gl > tw) {
            to = l;
            e[2] = (to - from) / (r - l);
            e[0] = 1.0f - e[2];
            e[1] = uv[1];
            e[3] = uv[3];
            q[0] = q[6] = from;
            q[2] = q[4] = to;
            q[1] = xy[1]; q[3] = xy[3]; q[5] = xy[5]; q[7] = xy[7];
            ezDrawQuad(q, e, argb);
            continue;
        }
        q[0] = from; q[1] = xy[1];
        q[2] = to;   q[3] = xy[3];
        q[4] = to;   q[5] = xy[5];
        q[6] = from; q[7] = xy[7];
        /* the middle of the last texel */
        e[0] = uv[0] + (k ? uv[2] : 0.0f) + (k ? -0.5f : 0.5f) / (float)tw;
        e[1] = uv[1];
        e[2] = 0.0f;
        e[3] = uv[3];
        ezDrawQuad(q, e, argb);
    }
}

/* draw_texture, with that. */
void draw_texture_wide(EzTexture *t, float x, float y, float w, float h,
                              unsigned int argb, int at_left)
{
    static const float uv[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
    int tw = 0, th = 0;
    float xy[8], ox, oy;

    draw_texture(t, x, y, w, h, argb);
    ezTextureOffset(t, &ox, &oy);
    ezTextureSize(t, &tw, &th);
    if (w == 0.0f) w = (float)tw;
    if (h == 0.0f) h = (float)th;
    x += ox;
    y += oy;
    xy[0] = x;     xy[1] = y;
    xy[2] = x + w; xy[3] = y;
    xy[4] = x + w; xy[5] = y + h;
    xy[6] = x;     xy[7] = y + h;
    ezBindTexture(0, t);
    edge_extend(t, xy, uv, argb, at_left);
    ezBindTexture(0, 0);
}

/* The layout clip, then the rows of it that reach an edge - or, with the page
 * laid out wide, each row where its part of the page goes: the rows are told
 * apart by where the original has them. */
static void draw_layout_wide(ez2_bga_clip *c, int frame, const SelWide *w)
{
    ez2_bga_blit b;
    int i, n = ez2_bga_clip_layers(c), cw = 640, ch = 480;

    if (!w->on)
        ez2_bga_clip_draw(c, frame);
    ezGetCanvas(&cw, &ch);
    if (cw <= 640)
        return;
    for (i = 1; i < n; i++) {
        if (!ez2_bga_clip_blit(c, frame, i, &b) || b.clear)
            continue;
        ezSetCombiner(b.stage);
        ezSetBlend(b.src, b.dst);
        ezBindTexture(0, b.tex);
        if (!w->on) {
            edge_extend(b.tex, b.xy, b.uv, b.argb, 0);
        } else {
            /* where the row stands whatever its turn: the disc's ring rolls, and
             * its first corner goes left of 300 for a moment every round */
            float left = (b.xy[0] + b.xy[4] -
                          sqrtf((b.xy[2] - b.xy[0]) * (b.xy[2] - b.xy[0]) +
                                (b.xy[3] - b.xy[1]) * (b.xy[3] - b.xy[1]))) / 2.0f;

            if (left < 300.0f)                  /* the title, the list, the band */
                ezPushAnchor(EZ_ANCHOR_LEFT);
            else if (b.xy[1] < 100.0f && b.xy[5] < 110.0f)
                /* the hint; its words run past 640 in some languages */
                ezPushPlace(1.0f, (float)(cw - 640) - 30.0f, 0.0f);
            else                                /* the disc's ring, the captions */
                wide_push_disc(w);
            ezDrawQuad(b.xy, b.uv, b.argb);
            if (b.xy[2] - b.xy[0] > 600.0f)
                edge_extend(b.tex, b.xy, b.uv, b.argb, 1);
            ezPopAnchor();
        }
        ezBindTexture(0, 0);
    }
    ezSetCombiner(0);
    ezSetBlend(5, 6);
}

/* THE SAME FOR ART THAT STOPS SHORT OF ITS PICTURE'S EDGE (the course
 * ranking: the list's shade ends at 640 in a picture that runs to 653, the
 * name box starts at 4). The last column there is blank, so the page is held
 * to its 640 and each picture that crosses an edge is carried on from a column
 * just inside it: `gap` units is where the art starts at the left. */
void draw_clip_page(ez2_bga_clip *c, int frame, float gap)
{
    ez2_bga_blit b;
    int i, k, n = ez2_bga_clip_layers(c), cw = 640, ch = 480;
    float half;

    ezGetCanvas(&cw, &ch);
    if (cw <= 640) {
        ez2_bga_clip_draw(c, frame);
        return;
    }
    half = (float)(cw - 640) / 2.0f;
    /* 639: a quad is drawn one unit left of where it is named (the original's
     * bias), so the part that starts at 640 starts on the column before it */
    ezSetClipRect((cw - 640) / 2, 0, 639, ch);
    ez2_bga_clip_draw(c, frame);
    ezClearClip();
    for (i = 1; i < n; i++) {
        float l, r, q[8], e[4];

        if (!ez2_bga_clip_blit(c, frame, i, &b) || b.clear)
            continue;
        l = b.xy[0];
        r = b.xy[2];
        if (b.tex == 0 || b.xy[6] != l || b.xy[4] != r || r - l < 256.0f)
            continue;
        ezSetCombiner(b.stage);
        ezSetBlend(b.src, b.dst);
        ezBindTexture(0, b.tex);
        for (k = 0; k < 2; k++) {
            float at = k ? 638.5f : gap + 2.5f;     /* the column to repeat */

            if (k ? r < 640.0f : l > 0.0f)
                continue;
            q[0] = q[6] = k ? 640.0f : -half;
            q[2] = q[4] = k ? 640.0f + half : gap;
            q[1] = b.xy[1]; q[3] = b.xy[3]; q[5] = b.xy[5]; q[7] = b.xy[7];
            e[0] = b.uv[0] + b.uv[2] * (at - l) / (r - l);
            e[1] = b.uv[1];
            e[2] = 0.0f;
            e[3] = b.uv[3];
            ezDrawQuad(q, e, b.argb);
        }
        ezBindTexture(0, 0);
    }
    ezSetCombiner(0);
    ezSetBlend(5, 6);
}

/* The same for a page that stays centred (the radio modes' course list). */
void draw_clip_wide(ez2_bga_clip *c, int frame)
{
    static const SelWide centred = { 0, 1.0f, 0.0f, 0.0f };

    draw_layout_wide(c, frame, &centred);
}

/* WHOSE MARKER IS WHOSE, with two seated: "1P" and "2P" under them, side by
 * side while they share a column. `x` is where a marker's clip goes, `step`
 * the columns' distance. */
#define SEAT_UP 8
#define SEAT_W  24
#define SEAT_H  15
#define TIER2_TINT 0xffffa53cu          /* the column 2P alone is on */

/* White words on nothing, to be tinted: `up` pixels to one of the screen's. */
static EzTexture *words_make(const char *text, int w, int h, int base, float cap, int up)
{
    unsigned char *rgb = (unsigned char *)calloc((size_t)(w * up) * (size_t)(h * up), 3);
    unsigned char *rgba = (unsigned char *)malloc((size_t)(w * up) * (size_t)(h * up) * 4);
    const int n = w * up * h * up;
    EzTexture *t = 0;
    char font[1024];
    int i;

    if (rgb && rgba && ez2_ttf_find(font, sizeof font) &&
        ez2_ttf_render_box(font, text, rgb, w * up, h * up, w * up / 2, base * up,
                           cap * (float)up, 1, w * up)) {
        for (i = 0; i < n; i++) {
            rgba[i * 4 + 0] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = 0xff;
            rgba[i * 4 + 3] = rgb[i * 3];
        }
        t = ezTextureFromPixels(rgba, w * up, h * up);
    }
    free(rgb);
    free(rgba);
    return t;
}

/* THE NAME ENTRY'S, which was made for one player: whose name it is, in the
 * colour their column has on the song select, after the screen's DJ NAME. */
void seat_name_draw(int seat)
{
    static EzTexture *t[EZ2_PLAYERS];
    static int tried[EZ2_PLAYERS];

    seat = seat != 0;
    if (!tried[seat]) {
        tried[seat] = 1;
        t[seat] = words_make(seat ? "PLAYER 2" : "PLAYER 1", 96, 20, 15, 11.0f, SEAT_UP);
    }
    if (!t[seat])
        return;
    ezSetCombiner(0);
    ezSetBlend(5, 6);
    ezBindTexture(0, t[seat]);
    ezDrawTex(t[seat], 381.0f, 188.0f, 96.0f, 20.0f, seat ? TIER2_TINT : 0xff46e1ffu);
    ezBindTexture(0, 0);
}

static void seat_tags_draw(SelectState *st, float x, float y, float at1, float step)
{
    static const char *const kText[2] = { "1P", "2P" };
    float at2 = x + st->lv_col2 * step, near;
    int src, dst, k, i;

    if (!st->seat_tag_tried) {
        st->seat_tag_tried = 1;
        for (k = 0; k < 2; k++)
            st->seat_tag[k] = words_make(kText[k], SEAT_W, SEAT_H, 12, 9.5f, SEAT_UP);
    }
    near = at2 > at1 ? at2 - at1 : at1 - at2;
    near = near < 20.0f ? (20.0f - near) * 0.5f : 0.0f;     /* make room */
    ezGetBlend(&src, &dst);
    ezSetCombiner(0);
    ezSetBlend(5, 6);
    for (k = 0; k < 2; k++) {
        float cx = k ? at2 + (at2 >= at1 ? near : -near) : at1 - (at2 >= at1 ? near : -near);

        if (!st->seat_tag[k])
            continue;
        ezBindTexture(0, st->seat_tag[k]);
        for (i = 0; i < 9; i++)         /* outlined: a box behind them was not the game's way (the owner) */
            if (i != 4)
                ezDrawTex(st->seat_tag[k], cx - SEAT_W / 2.0f + (float)(i % 3 - 1), y + (float)(i / 3 - 1), SEAT_W, SEAT_H, 0xff000000u);
        ezDrawTex(st->seat_tag[k], cx - SEAT_W / 2.0f, y, SEAT_W, SEAT_H,
                  k ? TIER2_TINT : 0xff46e1ffu);
    }
    ezBindTexture(0, 0);
    ezSetBlend(src, dst);
}

/* The colour of column `k`: 1P's, 2P's alone, or nobody's. */
static unsigned tier_tint(int k, int one, int two, unsigned none)
{
    return k == one ? 0xff46e1ffu : k == two ? TIER2_TINT : none;
}

/* THE DIFFICULTY PANEL - drawLevels @0x4343b0 (src/songselect.cpp).
 *
 * It runs on EVERY tick of the select page and is PARKED OFF SCREEN until a
 * song is taken: `f_c0470` eases toward 512 while the page is in state 5 and
 * toward 0 otherwise, a fifth of the gap per frame, and every y is written
 * `<rest> - (512 - f_c0470)` - so at rest the whole thing sits 512px above
 * the screen and it slides down into place on the selection. That is the
 * panel; the port had a "SELECT DIFFICULTY" caption in its place.
 *
 * What it draws, in the original's order:
 *
 *   level_sel_Grad   (-5, 157) 645 wide, its own height, blend 9/6
 *   Level_top_font   (64, 168) its own size, blend 2/2   - the NM/HD/SHD/EX
 *                                                          caption row
 *   Level_%02d       x = 169/249/329/409, y = 207, the 64x64 glyph for each
 *                    tier's level - the SELECTED column tinted 0xff46e1ff,
 *                    the others white
 *   levelcursor.str  (f_c0474 + 193, 257), f_c0474 easing a third of the way
 *                    toward (g_4abd14 - 1) * 80
 *
 * Two departures, both flagged. The glyphs go through m404950 @0x404950, the
 * quad family's two-COLOUR member - 0xff46e1ff over 0xf53cd7f5 lit, white
 * over 0x64646464 unlit, a vertical ramp - and the port has no two-colour
 * textured quad, so each is drawn in its top colour alone; the unlit columns
 * come out brighter than the cabinet's. And the original draws all four
 * columns unconditionally, so a tier with no chart indexes Level_00, which
 * is a solid black 64x64 and therefore invisible under blend (2,2) - kept,
 * because it is why the game needs no availability test here. */
static void draw_level_panel(SelectState *st, const ez2_song_entry *e,
                             int phase, int frames, const SelWide *w, int two)
{
    static const float kBigX[4] = { 169.0f, 249.0f, 329.0f, 409.0f };
    float target = (phase == 1) ? 512.0f : 0.0f;
    float off;
    int   k;

    /* ease(): a fraction of the gap per call, snapping inside half a unit -
     * the file-scope helper drawLevels shares with the cursor chase. */
    st->lv_slide += (target - st->lv_slide) * 0.2f;
    if (target - st->lv_slide < 0.5f && target - st->lv_slide > -0.5f)
        st->lv_slide = target;
    target = (float)st->tier * 80.0f;      /* (g_4abd14 - 1) * 80 */
    st->lv_curx += (target - st->lv_curx) * 0.33333334f;
    if (target - st->lv_curx < 0.5f && target - st->lv_curx > -0.5f)
        st->lv_curx = target;

    off = 512.0f - st->lv_slide;
    if (off >= 511.0f)
        return;                            /* fully parked - nothing to draw */

    if (st->lvgrad) {
        ezSetBlend(9, 6);
        draw_texture_wide(st->lvgrad, -5.0f, 157.0f - off, 645.0f, 0.0f, 0xffffffff, 0);
    }
    /* the four choices over the disc they are for; the band behind them
     * runs the whole width */
    if (w->on)
        ezPushPlace(1.0f, w->dx + SEL_DISC_X * w->s - 320.0f, 0.0f);
    ezSetBlend(2, 2);
    if (st->lvtop)
        draw_texture(st->lvtop, 64.0f, 168.0f - off, 0.0f, 0.0f, 0xffffffff);

    for (k = 0; k < 4; k++) {
        int lv = (k < EZ2_SONGDB_STEPS) ? e->steps[k].level : 0;
        EzTexture *g;

        if (lv < 0 || lv > 23)
            lv = 0;
        g = st->lvbig[lv];
        if (!g)
            continue;
        draw_texture(g, kBigX[k], 207.0f - off, 0.0f, 0.0f,
                     tier_tint(k, st->tier, two, 0xffffffffu));
    }

    if (st->lvcursor && ez2_bga_clip_frames(st->lvcursor) > 0)
        ez2_bga_clip_draw_at(st->lvcursor,
                             frames % ez2_bga_clip_period(st->lvcursor),
                             st->lv_curx + 193.0f, 257.0f - off);
    if (two >= 0) {
        const int apart = st->lv_col2 * 80.0f - st->lv_curx > 1.0f ||
                          st->lv_col2 * 80.0f - st->lv_curx < -1.0f;

        if (apart && st->lvcursor && ez2_bga_clip_frames(st->lvcursor) > 0)
            ez2_bga_clip_draw_at(st->lvcursor, frames % ez2_bga_clip_period(st->lvcursor),
                                 st->lv_col2 * 80.0f + 193.0f, 257.0f - off);
        seat_tags_draw(st, 201.0f, 267.0f - off, st->lv_curx + 201.0f, 80.0f);
    }
    wide_pop(w);
    ezSetBlend(5, 6);
}

static void draw_difficulty_plate(SelectState *st, int level, float x, float y,
                                  unsigned tint)
{
    EzTexture *bar, *shadow;

    if (!st->lv_tried) {
        char p[64];
        int  k;

        st->lv_tried = 1;
        for (k = 0; k < 21; k++) {
            snprintf(p, sizeof p, SR("System\\SongSelect\\lvfont\\ALV_%02d.bmp"), k);
            st->lv_bar[k] = screen_texture_load(g_spec, p);
            snprintf(p, sizeof p, SR("System\\SongSelect\\lvfont\\ALV_%02d_m.bmp"), k);
            st->lv_shadow[k] = screen_texture_load(g_spec, p);
        }
        st->lv23_bar = screen_texture_load(g_spec, SR("system\\songselect\\lvfont\\alv_23.bmp"));
        st->lv23_shadow =
            screen_texture_load(g_spec, SR("system\\songselect\\lvfont\\alv_23_m.bmp"));
    }
    if (level >= 0x15) {
        bar = st->lv23_bar;
        shadow = st->lv23_shadow;
    } else if (level >= 0) {
        bar = st->lv_bar[level];
        shadow = st->lv_shadow[level];
    } else {
        return;
    }
    ezSetBlend(9, 6);
    if (shadow)
        draw_texture(shadow, x + 0.5f, y + 0.5f, 64.0f, 32.0f, 0xffffffff);
    ezSetBlend(2, 2);
    if (bar)
        draw_texture(bar, x, y, 64.0f, 32.0f, tint);
    ezSetBlend(5, 6);
}

/* The in-select ranking table - drawRankTable @0x432bb0 (src/songselect.cpp,
 * 100%), at the slide's rest position and full brightness (the slide state
 * f_20c69c/f_20c698 is update2's entry animation; at rest the origin term
 * cancels). Two walking y's, exactly as the original keeps them: `ry` for
 * the name rows, `y` for the score rows, both stepping 37 a row. */
/* `dx` is the panel's slide offset and `bright` its fade, both from the
 * ease g_1b2eb74 drives. The original splats the brightness into all four
 * channels and adds the offset to every glyph's x, which is why they are
 * parameters here rather than baked into the call. */
/* The keys pages' table for the cursor song at the cursor tier - the chart
 * whose name the name entry wrote under, parsed the same way play_chart
 * parses it for the write (stem + tier), so the two cannot disagree. The
 * ctor reads every row's four tiers once (m430cf0 per row and tier); the
 * port reads the one it is about to draw, and again after a stage (the
 * select is re-created in the original, so it re-reads; here `songrank_for`
 * is reset on the way back). */
static void select_songrank(SelectState *st, const char *root, const char *song, int tier2)
{
    ScoreChart of[EZ2_PLAYERS];
    ez2_mode mode = EZ2_MODE_UNKNOWN;
    int i, k;

    if (st->songrank_for == st->cursor && st->songrank_tier == st->tier && st->songrank_tier2 == tier2 &&
        st->songrank_turn == cards_scores_turn())
        return;
    memset(of, 0, sizeof of);
    for (k = 0; k < EZ2_PLAYERS; k++) {
        of[k].tier = k ? tier2 : st->tier;
        ez2_ranking_defaults(&of[k].t);
        for (i = 0; i < st->chart_count && st->charts[i].tier != of[k].tier; i++)
            ;
        if (i < st->chart_count) {
            ez2_chart_id id;

            if (ez2_chart_id_parse(st->charts[i].path, &id) && id.stem[0]) {
                mode = id.mode;
                of[k].path = st->charts[i].path;
                of[k].tier = (int)id.tier;
                ez2_ranking_load(root, ez2_mode_name(id.mode), id.stem, (int)id.tier, &of[k].t);
                ez2_ranking_sort(&of[k].t);
                if (!ez2_faithful())
                    rank_grades(ez2_mode_name(id.mode), id.stem, (int)id.tier, &of[k].t, of[k].grade);
            }
        }
    }
    st->songrank = of[0].t;
    memcpy(st->songrank_grade, of[0].grade, sizeof st->songrank_grade);
    st->scores = mode != EZ2_MODE_UNKNOWN && !ez2_faithful() ? cards_scores(mode, song, of, st->score) : 0;
    st->songrank_for = st->cursor;
    st->songrank_tier = st->tier;
    st->songrank_tier2 = tier2;
    st->songrank_turn = cards_scores_turn();
}

/* A player's lamp and letter beside a song of the list: the port's own, for who has a card.
 * Red is a stage lost, green one cleared, gold an ALL COMBO. It is the chart they have
 * chosen, or the nearest below that the song has. */
static void rail_mark(const unsigned char *mark, const ez2_song_entry *e, int tier, float x, float y, int bright, int frames)
{
    static const unsigned kLamp[4] = { 0, 0xff2f45, 0x35e07a, 0xffc82a };
    const float light = (float)(bright < 0 ? 0 : bright > 255 ? 255 : bright) / 255.0f;
    int lamp, src, dst;
    unsigned a;

    if (tier < 0) tier = 0;
    if (tier >= EZ2_SONGDB_STEPS) tier = EZ2_SONGDB_STEPS - 1;
    while (tier > 0 && e->steps[tier].level <= 0)
        tier--;
    lamp = mark[tier] & 3;
    if (!lamp || light <= 0.0f || y < 82.0f)        /* above it is the category strip */
        return;
    ezGetBlend(&src, &dst);
    ezBindTexture(0, 0);
    ezSetBlend(5, 6);
    /* an ALL COMBO's breathes */
    a = (unsigned)(light * (lamp == LAMP_ALL ? 205.0f + 50.0f * sinf((float)(frames % 90) * 0.0698132f) : 255.0f));
    ezDrawRect(x - 1.0f, y - 8.0f, x + 4.0f, y + 8.0f, (unsigned)(light * 110.0f) << 24);
    ezDrawRect(x, y - 7.0f, x + 3.0f, y + 7.0f, a << 24 | kLamp[lamp]);
    scorebar_letter(g_spec, mark[tier] >> 2, x + 3.5f, y - 7.0f, 14.0f, light);
    ezBindTexture(0, 0);
    ezSetBlend(src, dst);
}

/* How far the names of the list go to the left for the players' lamps. */
static float rail_room(const char *mode_name, const ez2_songdb *db)
{
    const ez2_mode m = ez2_mode_from_name(mode_name);
    const int n = ez2_faithful() ? 0 : (cards_marks(0, m, db) != 0) + (cards_marks(1, m, db) != 0);

    return n == 2 ? 20.0f : n ? 3.0f : 0.0f;
}

/* `five` is the keys pages' table (five rows, ez2_ranking); NULL draws
 * `st->ranktab`, the radio wheel's. */
static void draw_rank_table(SelectState *st, float x, float y,
                            float dx, int bright, int rows,
                            const ez2_ranking *five, int radio)
{
    /* TWO TABLES, TWO ORIGINS. drawRankTable @0x4332xx (the radio wheel's,
     * songselect.cpp:713) places everything at `x - 41` with the rows at
     * ry + 17 and the scores at y + 31; drawCourseRankTable (the keys
     * pages', :782) has no -41 and sits 27 higher. Measured both:
     * course5k parks the radio panel at -206.5,67.5 with glyph rows at
     * 105.5; play5k_hits rests the keys panel at 504,103 with rows at 141. */
    const float ox = radio ? 41.0f : 0.0f;
    const float oy = radio ? 27.0f : 0.0f;
    unsigned int col = ((unsigned int)bright << 24) |
                       ((unsigned int)bright << 16) |
                       ((unsigned int)bright <<  8) |
                        (unsigned int)bright;
    float cx = x + 24.0f;
    float wx = cx;
    float ry = y;
    int i, j, k;

    if (!st->rank_tried) {
        static const char order[] =
            "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789<>()*^_/-;.";
        char p[80];

        st->rank_tried = 1;
        st->rankpanel_m =
            screen_texture_load(g_spec, (radio ? SR("System\\SongSelect\\radio_rank\\p_Rank_panel_mask.bmp")
                          : SR("System\\SongSelect\\Rank\\p_Rank_panel_mask.bmp")));
        st->rankpanel =
            screen_texture_load(g_spec, (radio ? SR("System\\SongSelect\\radio_rank\\p_Rank_panel.bmp")
                          : SR("System\\SongSelect\\Rank\\p_Rank_panel.bmp")));
        for (i = 0; i < 128; i++)
            st->rankmap[i] = -1;
        for (i = 0; i < 48 && order[i]; i++) {
            snprintf(p, sizeof p,
                     SR("System\\SongSelect\\rank\\font\\srf_%02d.bmp"), i);
            st->rankglyph[i] = screen_texture_load(g_spec, p);
            st->rankmap[(unsigned char)order[i]] = (signed char)i;
        }
    }

    ezSetBlend(9, 6);
    if (st->rankpanel_m)
        draw_texture(st->rankpanel_m, x - 72.0f - ox + dx, y - 48.0f + oy,
                     0.0f, 0.0f, col);
    ezSetBlend(2, 2);
    if (st->rankpanel)
        draw_texture(st->rankpanel, x - 72.0f - ox + dx, y - 48.0f + oy,
                     0.0f, 0.0f, col);

    /* HOW MANY ROWS IS THE TABLE'S, NOT THE DATA'S. drawRankTable @0x4332xx
     * - the radio wheel's, at (120, 89) - runs `i < 8`; the keys pages'
     * drawCourseRankTable at (577, 152) runs its two loops to 5, and its
     * panel art only has room for five. Drawing eight into the five-row box
     * is what put scores outside it. */
    for (i = 0; i < rows; i++) {
        for (j = 7; j >= 0; j--) {
            unsigned char ch = (unsigned char)
                (five ? five->slots[i].name[j] : st->ranktab.name[i][j]);

            if (ch && ch != ' ' && ch < 128 && st->rankmap[ch] >= 0 &&
                st->rankglyph[(int)st->rankmap[ch]])
                draw_texture(st->rankglyph[(int)st->rankmap[ch]],
                             wx - ox + dx, ry - 10.0f + oy, 16.0f, 16.0f,
                             col);
            wx -= 8.0f;
        }
        wx = cx;
        ry += 37.0f;
        {
            int div = 1000000;

            for (k = 7; k > 0; k--) {
                int d = ((five ? five->slots[i].score : st->ranktab.score[i])
                         / div) % 10;

                if (d >= 0 && st->rankglyph[26 + d])
                    draw_texture(st->rankglyph[26 + d],
                                 (wx - 55.0f) - ox + dx, y + 4.0f + oy,
                                 16.0f, 16.0f, col);
                wx += 8.0f;
                div = div / 10;
            }
        }
        wx = cx;
        y += 37.0f;
        /* THE PORT'S OWN: the score's letter, under its place */
        if (five && st->songrank_grade[i] && bright)
            scorebar_letter(g_spec, st->songrank_grade[i], x - 53.0f + dx, y - 33.0f, 16.0f, (float)bright / 255.0f);
        ezSetBlend(2, 2);
    }
    ezSetBlend(5, 6);
}

/* ---- the option layer, shared --------------------------------------------
 *
 * The radio modes' channel select IS this screen in the original, with the
 * same layer over it, so its loading, its slide and its drawing are here for
 * both (title.c's run_channel_select has a SelectState of its own that uses
 * nothing else). */
void select_opts_load(SelectState *st, const char *root, const char *mode_name)
{
    if (!st->optpanel_tried) {
        char op[1024];

        st->optpanel_tried = 1;
        st->optpanel_key = -1;
        st->stylepanel_at = 0;
        st->stylepanel_style = -1;
        st->rank_on = 0;
        st->rank_slide = 0.0f;
        st->rank_ramp = 0.0f;
        st->rank_bright = 0;
        /* The ctor takes EffectPanel_catch.str in EZ2Catch and
         * EffectPanel.str everywhere else (@0x435390). */
        if (ez2_vfs_resolve(root,
                            ez2_mode_from_name(mode_name) == EZ2_MODE_CATCH
                              ? SR("system\\SongSelect\\Effector\\EffectPanel_catch.str")
                            : ez2_mode_from_name(mode_name) == EZ2_MODE_RUBY
                              ? SR("system\\SongSelect\\Effector\\EffectPanel_Ruby.str")
                              : SR("system\\SongSelect\\Effector\\EffectPanel.str"),
                            op, sizeof op))
            st->optpanel = screen_clip_load(g_spec, op);
        /* The same file again for 2P - see the struct's note on why it
         * cannot be the same clip. */
        if (ez2_vfs_resolve(root,
                            ez2_mode_from_name(mode_name) == EZ2_MODE_CATCH
                              ? SR("system\\SongSelect\\Effector\\EffectPanel_catch.str")
                            : ez2_mode_from_name(mode_name) == EZ2_MODE_RUBY
                              ? SR("system\\SongSelect\\Effector\\EffectPanel_Ruby.str")
                              : SR("system\\SongSelect\\Effector\\EffectPanel.str"),
                            op, sizeof op))
            st->optpanel2 = screen_clip_load(g_spec, op);
        if (g_p2_join && ez2_mode_from_name(mode_name) != EZ2_MODE_CATCH) {
            /* A player's own layer goes by their keys and not by the effector
             * row, and its plate says so (text/manifest.ini). */
            const char *plate = ez2_mode_from_name(mode_name) == EZ2_MODE_RUBY
                                    ? SR("system\\SongSelect\\Effector\\p_EffectPop_ruby.bmp")
                                    : SR("system\\SongSelect\\Effector\\p_effectpop.bmp");
            char own[300];

            snprintf(own, sizeof own, "%s#p1", plate);
            st->opt_plate = ezTextureLoad(own);
            snprintf(own, sizeof own, "%s#p2", plate);
            ez2_bga_clip_set_texture(st->optpanel2, 2, 0, own);
        }
        st->opt_plate_own = 0;
        if (ez2_vfs_resolve(root,
                            SR("system\\SongSelect\\StyleSelect\\STYLE_SELECT.str"),
                            op, sizeof op))
            st->stylepanel = screen_clip_load(g_spec, op);
        if (g_p2_join && st->stylepanel)
            st->stylepanel2 = screen_clip_load(g_spec, op);
        st->stylepanel2_at = 0;
        st->stylepanel2_style = -1;
        /* NOT ITS TWIN. The ctor also attaches STYLE_SELECT_nend.str
           to m_c07c4 with the loop flag SET, and the port used to draw
           that one as the steady-state holder under the flash. The
           decomp side scanned the original's .text for the member's
           displacement (REQUESTS.md, 2026-09-03): the ctor, the dtor
           and two EH funclets are its only references, no
           register-relative path reaches it, and attach registers
           nothing - the original never ticks or draws it. What keeps
           the plate on screen is the ONE-SHOT's re-arm in update
           @0x443380, reproduced in the draw below. */
    }
}

static void layer_slide(int page, float *slide)
{
    *slide += page >= 1 ? 50.0f : -50.0f;
    *slide = *slide >= 511.0f ? 511.0f : *slide <= 0.0f ? 0.0f : *slide;
}

void select_opts_slide(SelectState *st)
{
    /* THE OPTION PANEL'S SLIDE - update2 @0x446540's own step: +-50 a
     * frame toward 511 while the layer is up and toward 0 while it is
     * down, clamped at both ends. Nothing eases it; the game moves it
     * in flat 50-pixel jumps, which is ten frames end to end. */
    layer_slide(st->opt_page, &st->opt_slide);
    layer_slide(st->p2_opt_page, &st->p2_opt_slide);
}

/* The layer of 1P's counters, shared or 1P's own, `dx` from its authored place. */
void select_opts_panel_draw(SelectState *st, const char *mode_name, float dx, int frames)
{
    if (st->optpanel && (st->opt_slide > 0.0f ||
                         (frames > 9 &&
                          ez2_mode_from_name(mode_name) != EZ2_MODE_CV2)))
    {
        int vals[EZ2_OPTROW_COUNT] = { 0 };
        int r;

        for (r = 1; r < EZ2_OPTROW_COUNT; r++)
            vals[r] = *select_opt_counter(st, (ez2_optrow)r);
        optpanel_draw(st->optpanel, &st->optpanel_key,
                      ez2_mode_from_name(mode_name), st->opt_page, vals,
                      dx, frames);
    }
}

/* The panel-skin preview beside it. */
static void style_draw(ez2_bga_clip *clip, int *named, int at, int shown,
                       const char *mode_name, float dx, int frames)
{
    if (clip && ez2_bga_clip_frames(clip) > 0) {
        /* Its row 2 is the style's own name plate - the ctor seeds it
         * `setCell(2, 0, f_c04b8[g_37dcf1c * 2])` over
         * StyleSelect\STYLE_<mode><n>.bmp, numbered from 1. */
        if (*named != shown) {
            char sp[256];

            snprintf(sp, sizeof sp,
                     SR("system\\SongSelect\\StyleSelect\\STYLE_%s%d.bmp"),
                     mode_name, shown + 1);
            ez2_bga_clip_set_texture(clip, 2, 0, sp);
            *named = shown;
        }
        /* IT PLAYS ONCE, THEN CYCLES FROM TICK 16. The ctor attaches it
         * with the loop flag CLEAR (`m_c05a8.attach(res, 0)`), so on its
         * own it would run once and show nothing; but all three arms of
         * update @0x443380 (../../src/songselectupdate.cpp:243, 363, 520;
         * bytes 0x4436f3..0x443702) re-arm it every frame:
         *
         *     (a quoted block of the reconstruction is left out of this copy)
         *
         * so ticks 0..15 play once and ticks 16..end loop forever - the
         * plate never leaves. That is the whole of the "persistent
         * preview" the cabinet shows; there is no second chart under it
         * (see the load site). The origin is the per-frame (833 - slide,
         * 317); the ctor's (322, 316) is overwritten before the first
         * tick. */
        int n = ez2_bga_clip_frames(clip);
        int sf = frames - at;

        if (sf >= n)
            sf = n > 16 ? 16 + (sf - n) % (n - 16) : n - 1;
        if (sf >= 0)
            ez2_bga_clip_draw_at(clip, sf,
                                 dx + STYLE_PREVIEW_LEAD, 317.0f);
    }
}

void select_opts_style_draw(SelectState *st, const char *mode_name, float dx, int frames)
{
    ez2_mode mode = ez2_mode_from_name(mode_name);

    /* EZ2CATCH's plate is f_c0498[g_37dced0] - its BGA counter (0x4470df),
     * STYLE_EZ2CATCH1..3. */
    if (st->opt_slide > 0.0f || (frames > 9 && mode != EZ2_MODE_CV2))
        style_draw(st->stylepanel, &st->stylepanel_style, st->stylepanel_at,
                   mode == EZ2_MODE_CATCH ? st->opt_bga : g_mix_style, mode_name, dx, frames);
}

/* WHOSE THE LAYER IS. The art says nothing of it, and with two seated there are
 * three: a line of the port's own above it. */
#define TAG_W  160
#define TAG_H  20
#define TAG_UP 4

static void tag_draw(SelectState *st, int whose, float dx)
{
    static const char *const kText[3] = { "PLAYER 1", "PLAYER 2", "BOTH PLAYERS" };
    int src, dst;

    if (!st->opt_tag_tried) {
        static unsigned char rgb[TAG_W * TAG_UP * TAG_H * TAG_UP * 3];
        static unsigned char rgba[TAG_W * TAG_UP * TAG_H * TAG_UP * 4];
        const int w = TAG_W * TAG_UP, h = TAG_H * TAG_UP;
        char font[1024];
        int k, i;

        st->opt_tag_tried = 1;
        for (k = 0; k < 3 && ez2_ttf_find(font, sizeof font); k++) {
            memset(rgb, 0, sizeof rgb);
            if (!ez2_ttf_render_box(font, kText[k], rgb, w, h, 0, 15 * TAG_UP,
                                    11.0f * TAG_UP, 2, w))
                continue;
            for (i = 0; i < w * h; i++) {
                rgba[i * 4 + 0] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = 0xff;
                rgba[i * 4 + 3] = rgb[i * 3];
            }
            st->opt_tag[k] = ezTextureFromPixels(rgba, w, h);
        }
    }
    if (!st->opt_tag[whose])
        return;
    ezGetBlend(&src, &dst);
    ezSetCombiner(0);
    ezSetBlend(5, 6);
    ezBindTexture(0, st->opt_tag[whose]);
    ezDrawTex(st->opt_tag[whose], OPT_TAG_X + dx, OPT_TAG_Y, TAG_W, TAG_H, 0xffffffff);
    ezBindTexture(0, 0);
    ezSetBlend(src, dst);
}

/* THE HELP LINE TAKES TURNS. The game's own (E2 E3, or the course select's
 * notice) holds, then the one for START + KEY3 comes in from the right behind
 * it and holds, and round again. Each rests where the game has its line, or as
 * far left of that as its words need to end on the screen; the other is out of
 * sight then. The first is taken out of the layout, whose rows have it standing
 * still. With one player there is no such shortcut, and the layout keeps its
 * line unless the words are too long for where it is. */
#define HINT_HOLD 180
#define HINT_FADE 16            /* a line goes out over this much at the left */
#define HINT_INK  51            /* the tile's first column with anything in it */

static void hint_load(SelectState *st, int course)
{
    static const unsigned char none[4] = { 0, 0, 0, 0 };
    static const char own[] = "system/SongSelect/VF/port_ownoptions.abm";
    static const char kCat[] = "system/SongSelect/VF/ot_categoryexpl.abm";
    st->hint_tried = -1;
    if (course) {
        if (!ez2_textspec_has("system/SongSelect/TT_course_notice1_own.abm"))
            return;
        st->hint[0] = ezTextureLoad("system\\SongSelect\\TT_course_notice1.bmp");
        st->hint[2] = ezTextureLoad("system\\SongSelect\\TT_course_notice1.bmp#own");
        /* the band is 188 of the tile's 256, and the next begins where it ends */
        st->hint_w[0] = st->hint_w[1] = 188.0f;
    } else {
        if (!ez2_textspec_has(own))
            return;
        st->hint[0] = ezTextureLoad(kCat);
        st->hint[1] = ezTextureLoad("system/SongSelect/VF/ot_categoryexpl_m.abm");
        st->hint[2] = ezTextureLoad(own);
        st->hint[3] = ezTextureLoad("system/SongSelect/VF/port_ownoptions_m.abm");
        st->hint_w[0] = (float)(ez2_textspec_has(kCat) ? ez2_textspec_ink_end(kCat) : 205);
        st->hint_w[1] = (float)ez2_textspec_ink_end(own);
    }
    st->hint_none = ezTextureFromPixels(none, 1, 1);
    if (!st->hint[0] || !st->hint[2] || !st->hint_none)
        return;
    st->hint_tried = 1;
}

void select_opts_hint_draw(SelectState *st, ez2_bga_clip *layout, const char *mode_name,
                           int course, int frames)
{
    const SelWide sw = select_wide(mode_name);
    const ez2_mode mode = ez2_mode_from_name(mode_name);
    /* the tile's corner, the window it is seen through, and where on the canvas */
    const float y = course ? 74.0f : 70.0f;
    float rest[2] = { 23.0f, 23.0f }, go[2], dx;
    int left = 56, right = 244, cw = 640, ch = 480, src, dst, k, i, t, at = 0, by = 0;

    if (mode == EZ2_MODE_CV2 || mode == EZ2_MODE_CATCH || !layout || (!g_p2_join && (course || ez2_faithful())))
        return;
    if (!st->hint_tried)
        hint_load(st, course);
    if (st->hint_tried < 0)
        return;
    ezGetCanvas(&cw, &ch);
    dx = !course && sw.on ? (float)(cw - 640) - 30.0f : (float)(cw - 640) / 2.0f;     /* as draw_layout_wide has it */
    go[0] = go[1] = 188.0f;
    if (!course) {
        right = sw.on ? 670 : 640;
        for (k = 0; k < 2; k++)
            rest[k] = st->hint_w[k] + 412.0f > (float)right - 5.0f ? (float)right - 5.0f - st->hint_w[k] : 412.0f;
        left = (int)(rest[1] < rest[0] && g_p2_join ? rest[1] : rest[0]) + HINT_INK - 3 - HINT_FADE;
        for (k = 0; k < 2; k++) {       /* out at one side, in from the other, and not too close */
            const float end = rest[k] + st->hint_w[k], next = rest[!k] + (float)HINT_INK;

            go[k] = end + 2.0f - (float)left;
            if (go[k] < (float)right + 2.0f - next) go[k] = (float)right + 2.0f - next;
            if (go[k] < end + 36.0f - next) go[k] = end + 36.0f - next;
        }
    }
    if (!g_p2_join && !st->hint_off && rest[0] == 412.0f)
        return;
    if (!st->hint_off) {                /* its own line out of a layout just opened */
        st->hint_off = 1;
        for (k = course ? 5 : 8; k <= (course ? 5 : 9); k++)
            ez2_bga_clip_set_texture_ref(layout, k, 0, st->hint_none);
    }
    if (g_p2_join) {
        t = frames % (2 * HINT_HOLD + (int)go[0] + (int)go[1]);
        if (t >= HINT_HOLD + (int)go[0]) {
            t -= HINT_HOLD + (int)go[0];
            at = 1;
        }
        by = t > HINT_HOLD ? t - HINT_HOLD : 0;
    }
    ezGetBlend(&src, &dst);
    ezSetCombiner(0);
    ezPushPlace(1.0f, dx, 0.0f);
    for (i = course ? HINT_FADE : 0; i <= HINT_FADE; i += 2) {      /* the fade in slices, then the rest */
        const int from = course ? left : left + i, w = i < HINT_FADE ? 2 : right - from;
        const unsigned v = i < HINT_FADE ? (unsigned)(255 * (i + 1) / HINT_FADE) : 255u, c = v << 24 | v << 16 | v << 8 | v;

        ezSetClipRect(from + (int)dx, (int)y, w, course ? 64 : 32);
        for (k = 0; k < (by ? 2 : 1); k++) {
            const int line = at ^ k;
            const float x = (float)(int)(rest[line] + (k ? (float)(int)go[at] : 0.0f)) - (float)by;

            if (st->hint[line * 2 + 1]) {
                ezSetBlend(9, 6);
                draw_texture(st->hint[line * 2 + 1], x, y, 0.0f, 0.0f, c);
            }
            ezSetBlend(2, 2);
            draw_texture(st->hint[line * 2], x, y, 0.0f, 0.0f, c);
        }
    }
    ezClearClip();
    ezPopAnchor();
    ezSetBlend(src, dst);
}

void select_opts_layers_draw(SelectState *st, const char *mode_name, int frames)
{
    const SelWide sw = select_wide(mode_name);
    const int own = st->p1_own != 0;
    /* The shared layer is where the original has it. 1P's own comes in from
     * 1P's edge, and its preview with it, at the lead it has there. */
    float dx = st->p1_own ? -OPTPANEL_X - (511.0f - st->opt_slide) : 511.0f - st->opt_slide;

    if (own != st->opt_plate_own && st->optpanel && st->opt_plate) {
        EzTexture *was = ez2_bga_clip_swap_texture(st->optpanel, 2, 0, st->opt_plate);

        if (was != st->opt_plate) {     /* it had one to give: it is drawn from the start */
            st->opt_plate = was;
            st->opt_plate_own = own;
        }
    }
    wide_push(&sw, st->p1_own ? EZ_ANCHOR_LEFT : EZ_ANCHOR_RIGHT);
    select_opts_panel_draw(st, mode_name, dx, frames);
    select_opts_style_draw(st, mode_name, dx, frames);
    if (g_p2_join && st->opt_slide > 0.0f)
        tag_draw(st, st->p1_own ? 0 : 2, dx);
    wide_pop(&sw);
    if (st->optpanel2 && st->p2_opt_slide > 0.0f) {
        int vals[EZ2_OPTROW_COUNT] = { 0 }, r;

        for (r = EZ2_OPTROW_ORDER; r <= EZ2_OPTROW_BGA; r++)
            vals[r] = p2_value(st, (ez2_optrow)r);
        dx = 511.0f - st->p2_opt_slide;
        wide_push(&sw, EZ_ANCHOR_RIGHT);
        optpanel_draw(st->optpanel2, &st->optpanel2_key, EZ2_MODE_5KEY,
                      st->p2_opt_page, vals, dx, frames);
        style_draw(st->stylepanel2, &st->stylepanel2_style, st->stylepanel2_at,
                   mix_style(1), mode_name, dx, frames);
        tag_draw(st, 1, dx);
        wide_pop(&sw);
    }
}

/* `layout` is songselect_layout.str, the game's own frame - passed in
   rather than drawn by the caller because m439f00 ticks it AFTER the page's
   own two halves, so it belongs between the name rail and everything the
   update tick draws over the page. NULL means the tree has no layout and
   the port falls back to its text list; `native` is exactly that test. */
static void draw_select(const ez2_songdb *db, SelectState *st,
                        const ez2_select_wheel *wheel,
                        const char *mode_name, int stage, int rounds,
                        ez2_bga_clip *layout, int phase, const char *root,
                        int frames)
{
    const SelWide sw = select_wide(mode_name);
    char line[128];
    int native = layout != 0;
    int top, row, i;
    /* Over the game's own layout the widgets keep to ITS list panel - the
     * left column - and the screen's own "SELECT A MUSIC" replaces the
     * port's header. */
    int panel_w = native ? 340 : SCREEN_W - 16;

    /* The game font is 16px tall at scale 1; the 3x5 fallback needs 2 to be
     * readable at all. One knob, two fonts. */
    ezSetTextScale(g_font_ok ? 1 : 2);
    /* No header, no "STAGE n/n", no "2P JOINED", no "NOTE ..." readout:
     * the original draws no free text here (SCREEN-AUDIT.md 3.12). The
     * stage is the TT_Stage plate drawn after the category strip below; a
     * joined second player is 2PLAYER.str; the option's icon is on the
     * option panel. */
    if (!native) {
        snprintf(line, sizeof line, "%s   %d SONGS", mode_name, db->count);
        ezDrawText(16, 12, line, 0xffffff40);   /* the no-layout fallback */
    }

    /* THE DISC CAROUSEL - the game's own select page (m439f00 @0x439f00 /
     * m431ae0 @0x431ae0): every entry near the scroll flies the arc as a
     * disc, the base under it, the ring 3px larger over it, sized and dimmed
     * by distance, the focused one carrying the big disc art. The placement
     * is ez2_select_wheel_place - the same math, unit-tested - and the
     * focus lands at (473.6, 231), which is why the hand-placed 454,230 big
     * disc this replaces always looked nearly right. */
    /* CV2MIX HAS ITS OWN SELECT PAGE and it is not this one. update
     * @0x443380's `case 12` calls m439dc0 @0x439dc0 - which runs m4391b0
     * @0x4391b0 and its own chart refreshes - where every other keys arm
     * calls m439f00. No disc carousel, no name rail: one column of entry
     * panels at x 45, the focus at d == 500 rather than 700, and a flat
     * 39.06 pitch with no cosine arc. The placement is
     * ez2_select_cv2_place, unit-tested beside the other two. */
    if (native && wheel && ez2_mode_from_name(mode_name) == EZ2_MODE_CV2) {
        int k;

        if (!st->cv2_tried) {
            int lv;

            st->cv2_tried = 1;
            st->cv2_panel = screen_texture_load(g_spec, 
                SR("system\\CV2Mix\\Targetname\\0-BackPanel.bmp"));
            st->cv2_panel_m = screen_texture_load(g_spec, 
                SR("system\\CV2Mix\\Targetname\\0-BackPanel_mask.bmp"));
            for (lv = 0; lv < 10; lv++) {
                char lp[256];

                snprintf(lp, sizeof lp,
                         SR("System\\CV2Mix\\modeselect\\Lvfont\\lv_%02d.bmp"),
                         lv);
                st->cv2_lv[lv] = screen_texture_load(g_spec, lp);
                snprintf(lp, sizeof lp,
                         SR("System\\CV2Mix\\ModeSelect\\Time\\time%02d.bmp"), lv);
                st->cv2_time[lv] = screen_texture_load(g_spec, lp);
                snprintf(lp, sizeof lp,
                         SR("System\\CV2Mix\\ModeSelect\\Time\\time%02d_mask.bmp"), lv);
                st->cv2_time_m[lv] = screen_texture_load(g_spec, lp);
            }
            st->cv2_bar = screen_texture_load(g_spec, 
                SR("System\\CV2Mix\\modeselect\\o_ListBar.bmp"));
            st->cv2_cursor = screen_texture_load(g_spec, 
                SR("System\\CV2Mix\\modeselect\\o_ListCursor.bmp"));
            st->cv2_disc_for = -1;
            st->cv2_disc_frame = 0;
            if (root) {
                char cp[2048];

                /* THE DISC AND THE READOUT ARE CHARTS, not hand-placed
                 * sprites: m439dc0 @0x439dc0 ticks m_bf05c and m_bf278
                 * every frame (../../src/songselect.cpp) and the ctor
                 * @0x435390 attaches these two files to them
                 * (../../wip/songselect-ctor.cpp's manifest). */
                if (ez2_vfs_resolve(root,
                                    SR("system\\CV2Mix\\Disc\\tglevelicon.str"),
                                    cp, sizeof cp))
                    st->cv2_disc = screen_clip_load(g_spec, cp);
                if (ez2_vfs_resolve(root,
                        SR("system\\CV2Mix\\modeselect\\effector\\effector.str"),
                        cp, sizeof cp))
                    st->cv2_fx = screen_clip_load(g_spec, cp);
            }
            /* the ctor forces g_37dcef8's low byte */
            st->cv2_speed = st->cv2_speed_first ? st->cv2_speed_first - 1 : 1;
            cv2_fx_stamp(st);
        }

        for (k = 0; k < ez2_select_cv2_slots(wheel); k++) {
            ez2_select_cv2 c;
            const SelectRowTex *rt;
            unsigned col;
            float py;
            int tw = 0, th = 0, lvl = 0, q;

            if (!ez2_select_cv2_place(wheel, k, &c))
                continue;
            if (c.entry < 0 || c.entry >= db->count)
                continue;
            rt = select_row_find(st, c.entry);
            col = ((unsigned)c.bright << 24) | ((unsigned)c.bright << 16) |
                  ((unsigned)c.bright << 8) | (unsigned)c.bright;

            /* m4324b0 centres everything on the ENTRY texture's own height,
             * so without one there is nothing to place against. */
            if (!rt || !rt->title)
                continue;
            ezTextureSize(rt->title, &tw, &th);
            py = c.y + (float)th * 0.5f;

            /* The panel pair, mask under 9/6 then plate under 2/2, at the
             * entry's width - the drawer passes the ENTRY's width to both. */
            if (st->cv2_panel_m) {
                ezSetBlend(9, 6);
                draw_texture(st->cv2_panel_m, c.x, py + EZ2_CV2_PANEL_DY,
                             (float)tw, 0.0f, col);
            }
            if (st->cv2_panel) {
                ezSetBlend(2, 2);
                draw_texture(st->cv2_panel, c.x, py + EZ2_CV2_PANEL_DY,
                             (float)tw, 0.0f, col);
            }
            ezSetBlend(2, 2);
            draw_texture(rt->title, c.x + EZ2_CV2_NAME_DX,
                         py + EZ2_CV2_NAME_DY, (float)tw, (float)th, col);

            /* The chart's level, one or two 32x32 digits. */
            for (q = 0; q < EZ2_SONGDB_STEPS; q++)
                if (db->entries[c.entry].steps[q].level > 0) {
                    lvl = db->entries[c.entry].steps[q].level;
                    break;
                }
            if (lvl <= 9) {
                if (st->cv2_lv[lvl])
                    draw_texture(st->cv2_lv[lvl], c.x + EZ2_CV2_LEVEL_DX,
                                 c.y + EZ2_CV2_LEVEL_DY, 32.0f, 32.0f, col);
            } else {
                if (st->cv2_lv[lvl / 10 % 10])
                    draw_texture(st->cv2_lv[lvl / 10 % 10],
                                 c.x + EZ2_CV2_LEVEL_DX2,
                                 c.y + EZ2_CV2_LEVEL_DY, 32.0f, 32.0f, col);
                if (st->cv2_lv[lvl % 10])
                    draw_texture(st->cv2_lv[lvl % 10],
                                 c.x + EZ2_CV2_LEVEL_DX3,
                                 c.y + EZ2_CV2_LEVEL_DY, 32.0f, 32.0f, col);
            }
        }
        /* m4391b0's own tail, after the rows: the list bar at (23,89) under
         * blend (2,1) with an alpha-less white - the plate is opaque, the
         * colour only tints it - and the thumb over it, riding the scroll.
         *   f_20c640 = f_c4 / count, capped 96;  y = f_20c640 * 2.65 + 90
         * (../../src/songselectcv2page.cpp:83-92). */
        if (st->cv2_bar) {
            ezSetBlend(2, 1);
            draw_texture(st->cv2_bar, 23.0f, 89.0f, 0.0f, 0.0f, 0x00ffffffu);
        }
        if (st->cv2_cursor) {
            float f = wheel->count > 0
                ? wheel->scroll / (float)wheel->count : 0.0f;

            if (f >= 96.0f)
                f = 96.0f;
            ezSetBlend(2, 2);
            draw_texture(st->cv2_cursor, 24.0f, f * 2.65f + 90.0f,
                         0.0f, 0.0f, 0xffffffffu);
        }
        if (layout && ez2_bga_clip_frames(layout) > 0)
            draw_layout_wide(layout, frames % ez2_bga_clip_period(layout), &sw);
        /* The effector readout - four 47x47 dials at y 380, x 426..611 -
         * and then the disc. Both are charts m439dc0 ticks after the page
         * (../../src/songselect.cpp:105). */
        if (st->cv2_fx && ez2_bga_clip_frames(st->cv2_fx) > 0)
            ez2_bga_clip_draw(st->cv2_fx,
                              frames % ez2_bga_clip_period(st->cv2_fx));
        if (st->cv2_disc && ez2_bga_clip_frames(st->cv2_disc) > 0) {
            int n = ez2_bga_clip_period(st->cv2_disc);
            int f;

            /* THE DISC'S PLATE IS THE CURSOR SONG'S, and the chart RESTARTS
             * on a step: m4391b0 sets cell 4 from the entry's own texture
             * every tick and inputCV2Mix @0x441fa0 calls m_bf05c.reset()
             * whenever the cursor moved. The plate itself is a NUMBERED
             * generic - the ctor takes `cv2disc_%02d` by loop position, not
             * by song key (../../src/songselectctor.cpp:858). */
            if (st->cv2_disc_for != wheel->cursor) {
                char dp[256];

                snprintf(dp, sizeof dp,
                         SR("system\\CV2Mix\\Disc\\cv2disc_%02d.bmp"),
                         wheel->cursor + 1);
                ez2_bga_clip_set_texture(st->cv2_disc, 4, 0, dp);
                st->cv2_disc_for = wheel->cursor;
                st->cv2_disc_frame = 0;
            }
            /* `if (isDone()) seek(0x3d)` - the slide-in runs to the chart's
             * last pose and the glow's pulse then loops from 61
             * (songselectcv2page.cpp:80). Measured on the original's glow
             * alpha: it holds pose 180 - the file's last - and only then
             * jumps back to 61, so the wrap is over the PERIOD (181), not
             * the frame count, and the cycle is 120 frames. */
            f = st->cv2_disc_frame;
            if (f >= n)
                f = n > 61 ? 61 + (f - n) % (n - 61) : 0;
            ez2_bga_clip_draw(st->cv2_disc, f);
            st->cv2_disc_frame++;
        }
        ezSetBlend(5, 6);
    } else if (native && wheel) {
        int ci;

        /* THE RANKING PANEL'S EASE, update2 @0x446540's own, run only in the
         * wheel phases there ("phases 4 and 5 only"). Out: a ramp counter
         * climbs to 300 by 16 a frame and the slide takes (300 - ramp) * .08
         * of it, so it arrives fast and settles, capped at 213; the fade
         * climbs by 0x19. In: a flat -25 a frame and -0x19, floored at 0. */
        if (st->rank_on) {
            st->rank_ramp += 16.0f;
            if (st->rank_ramp >= 300.0f)
                st->rank_ramp = 300.0f;
            st->rank_slide += (300.0f - st->rank_ramp) * 0.02f * 4.0f;
            if (st->rank_slide >= 213.0f)
                st->rank_slide = 213.0f;
            st->rank_bright += 0x19;
            if (st->rank_bright >= 0xfe)
                st->rank_bright = 0xff;
        } else {
            st->rank_ramp = 0.0f;
            st->rank_slide -= 25.0f;
            if (st->rank_slide <= 1.0f)
                st->rank_slide = 0.0f;
            st->rank_bright -= 0x19;
            if (st->rank_bright <= 1)
                st->rank_bright = 0;
        }

        select_opts_slide(st);
        if (!st->optpanel_tried) {
            select_opts_load(st, root, mode_name);
            st->rank_on = sw.on;    /* the wide page has room for it */
        }

        if (!st->carousel_tried) {
            st->carousel_tried = 1;
            st->discmask  = screen_texture_load(g_spec, SR("system\\disc\\disc-mask.bmp"));
            st->shapemask = screen_texture_load(g_spec, SR("system\\disc\\shape_mask.bmp"));
            st->scrollcur =
                screen_texture_load(g_spec, SR("system\\SongSelect\\VF\\o_scrollcusor.bmp"));
            st->scrollcur_m =
                screen_texture_load(g_spec, SR("system\\SongSelect\\VF\\o_scrollcusor_m.bmp"));
            /* The rail's backing strip (512x32, stretched to 490 tall) and
             * the highlight clip that marks the focused row - m438d30's
             * first two draws. */
            st->railstrip =
                screen_texture_load(g_spec, SR("system\\SongSelect\\VF\\b_mask_2.bmp"));
            {
                char rp[2048];
                int  lvi;

                if (ez2_vfs_resolve(root,
                                    SR("system\\SongSelect\\VF\\Selectcursor.str"),
                                    rp, sizeof rp))
                    st->railcursor = screen_clip_load(g_spec, rp);

                /* The difficulty panel's art, from the ctor's own manifest
                 * (@0x435390): an 8x128 gradient the draw stretches 645
                 * wide, the 512x64 NM/HD/SHD/EX caption, twenty-two 64x64
                 * level glyphs and the two cursor charts. The ctor loads
                 * Level_00..Level_21 in its loop and then OVERWRITES slot
                 * 21 with Level_23 - reproduced, because a level of 21
                 * draws the 23 glyph in the original too. */
                st->lvgrad = screen_texture_load(g_spec, 
                    SR("system\\songselect\\largeLvFont\\level_sel_Grad.bmp"));
                st->lvtop = screen_texture_load(g_spec, 
                    SR("system\\songselect\\largeLvFont\\Level_top_font.bmp"));
                for (lvi = 0; lvi < 22; lvi++) {
                    snprintf(rp, sizeof rp,
                             SR("System\\SongSelect\\LargeLvFont\\Level_%02d.bmp"),
                             lvi);
                    st->lvbig[lvi] = screen_texture_load(g_spec, rp);
                }
                if (st->lvbig[21])
                    ezTextureFree(st->lvbig[21]);
                st->lvbig[21] = screen_texture_load(g_spec, 
                    SR("system\\songselect\\LargeLvFont\\Level_23.bmp"));
                if (ez2_vfs_resolve(root,
                        SR("system\\songselect\\LargeLvFont\\levelcursor.str"),
                        rp, sizeof rp))
                    st->lvcursor = screen_clip_load(g_spec, rp);
                if (ez2_vfs_resolve(root,
                        SR("system\\songselect\\Lvfont\\levelcursor2.str"),
                        rp, sizeof rp))
                    st->lvcursor2 = screen_clip_load(g_spec, rp);
            }
        }
        wide_push_disc(&sw);
        for (ci = 0; ci < db->count; ci++) {
            ez2_select_place p;
            const SelectRowTex *r = select_row_find(st, ci);
            unsigned col;
            float dx, dy;
            int focused;

            if (!ez2_select_wheel_place(wheel, ci, &p))
                continue;
            col = ((unsigned)p.bright << 24) | ((unsigned)p.bright << 16) |
                  ((unsigned)p.bright << 8) | (unsigned)p.bright;
            dx = p.x - p.size * 0.5f;
            dy = p.y - p.size * 0.5f;

            focused = (p.size >= 176.0f && ci == st->cursor &&
                       st->bigdisc_for == st->cursor && st->bigdisc);

            if (!focused) {
                /* The drawer's unfocused layering: base (9,6), discsmall
                 * thumb (2,2), ring (9,6) at s+3. */
                if (st->discmask) {
                    ezSetBlend(9, 6);
                    draw_texture(st->discmask, dx, dy, p.size, p.size, col);
                }
                if (r && r->disc) {
                    ezSetBlend(2, 2);
                    draw_texture(r->disc, dx, dy, p.size, p.size, col);
                }
                if (st->shapemask) {
                    ezSetBlend(9, 6);
                    draw_texture(st->shapemask, dx, dy, p.size + 3.0f,
                                 p.size + 3.0f, col);
                }
                continue;
            }

            /* THE FOCUS - m431ae0's swing machine. Reaching full scale on a
             * new entry latches it (angle 0, step -30); the base draws twice
             * ROTATED by the swing under (9,6), the art under (2,2) - the NM
             * face below 180 degrees, the tier's own past it - and the ring
             * at angle 0. Two simplifications, both flagged: the pulse
             * globals g_37dcf30/34/38 (a size heartbeat whose writer is
             * unread) are taken as 0, and the four per-tier sprites collapse
             * to the two faces the flip can actually show. */
            if (st->sw_for != ci) {
                st->sw_for = ci;
                st->sw_angle = 0.0f;
                st->sw_diff = 0;
                st->sw_step = -30.0f;
            }
            {
                static const int kDiffIdx[4] = { 0, 1, 3, 4 };  /* f_f4 */
                int di = (st->tier >= 0 && st->tier < 4)
                             ? kDiffIdx[st->tier] : 0;
                EzTexture *nm_face =
                    st->bigdisc_nm ? st->bigdisc_nm : st->bigdisc;
                EzTexture *art =
                    (180.0f > st->sw_angle) ? nm_face : st->bigdisc;

                if (di != st->sw_diff) {
                    st->sw_step = 0.0f - st->sw_step;
                    st->sw_diff = di;
                }

                if (st->discmask) {
                    ezSetBlend(9, 6);
                    draw_texture_rot(st->discmask, dx, dy, p.size, p.size,
                                     st->sw_angle, col);
                    draw_texture_rot(st->discmask, dx, dy, p.size, p.size,
                                     st->sw_angle, col);
                }
                ezSetBlend(2, 2);
                draw_texture_rot(art, dx, dy, p.size, p.size,
                                 st->sw_angle, col);
                if (st->shapemask) {
                    ezSetBlend(9, 6);
                    draw_texture_rot(st->shapemask, dx, dy, p.size, p.size,
                                     0.0f, col);
                }

                /* The spring - the ladder and advance live in the wheel
                 * module so the rest angles are unit-tested. */
                ez2_select_swing_tick(st->sw_diff, &st->sw_angle,
                                      &st->sw_step);
            }
        }

        wide_pop(&sw);

        /* THE SONG-NAME RAIL - m438d30 @0x438d30, the page draw's second
         * half and the half a player reads. It runs AFTER the carousel and
         * BEFORE the layout frame, which is the order m439f00 has:
         *
         *     the disc loop; m438d30(); m_bccc8.m403940()
         *
         * so the layout's own frame art lands over the plates rather than
         * under them - which is why `layout` is drawn from here and not
         * from the frame loop.
         *
         * Every plate is a 256x32 picture (`system\songname\<key>.bmp`,
         * the same key as the disc art) placed by ez2_select_rail_place -
         * the same math, unit-tested. The focused row is the one at d==700,
         * sitting in the widened gap the y bands open for it. */
        {
            int slots = ez2_select_rail_slots(wheel);
            const float room = rail_room(mode_name, db);
            int k;

            wide_push(&sw, EZ_ANCHOR_LEFT);
            if (st->railstrip) {
                ezSetBlend(9, 6);
                draw_texture_wide(st->railstrip, 0.0f, 64.0f, 0.0f, 490.0f,
                                  0xffffffff, sw.on);
            }
            if (st->railcursor && ez2_bga_clip_frames(st->railcursor) > 0) {
                int cw = 640, ch = 480, half;

                /* its line starts three units off the 640 screen: a stray
                 * dot on a wide one */
                ezGetCanvas(&cw, &ch);
                half = sw.on ? 0 : (cw - 640) / 2;
                if (half > 0)
                    ezSetClipRect(half, 0, cw - half, ch);
                ez2_bga_clip_draw(st->railcursor,
                                  frames % ez2_bga_clip_period(st->railcursor));
                if (half > 0)
                    ezClearClip();
            }

            ezSetBlend(2, 2);
            for (k = 0; k < slots; k++) {
                ez2_select_rail r;
                const SelectRowTex *rt;
                unsigned col;
                int tw = 0, th = 0;

                if (!ez2_select_rail_place(wheel, k, &r))
                    continue;
                if (r.entry < 0 || r.entry >= db->count)
                    continue;
                rt = select_row_find(st, r.entry);
                if (!rt || !rt->title)
                    continue;
                ezTextureSize(rt->title, &tw, &th);
                /* A GRADIENT, NOT A TINT. m438d30 hands drawOne a banded
                 * `bright`, and the original's plate has its LEFT corners
                 * white and its RIGHT corners the band (play5k_hits select
                 * frame 300: 15tyr ffffffff/ffffffff/64646464/64646464) -
                 * drawOne @0x4323c0 is a STUB, and the port had tinted the
                 * whole plate. The word is built with the original's shifts
                 * and ORs, so a negative band gives its ffffffd3. And HALF A
                 * PIXEL: the rows sit at x 26.5, y 189.8 there; this call put
                 * them at 26.0 / 189.3. */
                col = (unsigned)(r.bright << 24) | (unsigned)(r.bright << 16) |
                      (unsigned)(r.bright << 8) | (unsigned)r.bright;
                draw_texture_hgrad(rt->title, r.x + 0.5f - room,
                                   r.y + (float)th * 0.5f + EZ2_SELECT_RAIL_DY + 0.5f,
                                   (float)tw, (float)th, 0xffffffff, col);
            }
            wide_pop(&sw);
        }
        if (layout && ez2_bga_clip_frames(layout) > 0)
            draw_layout_wide(layout, frames % ez2_bga_clip_period(layout), &sw);
        select_opts_hint_draw(st, layout, mode_name, 0, frames);
        wide_push(&sw, EZ_ANCHOR_LEFT);
        /* 1P's, then 2P's, in the room the names have left (rail_room) */
        for (i = 0; i < EZ2_PLAYERS && !ez2_faithful(); i++) {
            const unsigned char *mark = cards_marks(i, ez2_mode_from_name(mode_name), db);
            const float x = i ? 248.5f : 248.5f - rail_room(mode_name, db);
            const int tier = i && select_two_tiers(mode_name) ? select_tier2(st) : st->tier;
            ez2_select_rail r;
            int k;

            for (k = 0; mark && k < ez2_select_rail_slots(wheel); k++)
                if (ez2_select_rail_place(wheel, k, &r) && r.entry >= 0 && r.entry < db->count)
                    rail_mark(mark + r.entry * EZ2_SONGDB_STEPS, &db->entries[r.entry], tier, r.x + x,
                              r.y + 16.0f + EZ2_SELECT_RAIL_DY + 18.5f, r.bright, frames);
        }

        /* THE CATEGORY STRIP GOES OVER THE LAYOUT, not under it. update
         * @0x443380's wheel arm (src/songselectupdate.cpp, case 4) runs
         * m439f00 - which is the discs, the rail and the layout tick - and
         * only near its END calls drawGenreStrip @0x432200. It was drawn
         * first here, which was invisible while the layout was drawn from
         * the frame loop and would have buried it now. */
        draw_cat_strip(st);
        /* drawGenreStrip @0x432200's tail: `drawTex(f_c0084[g_elemCount],
         * 138, 35)` - System\SongSelect\Stage\TT_Stage_<stage index>.bmp
         * (ctor @0x435390:1446). */
        if (rounds > 0) {
            static EzTexture *plate;
            static int plate_for = -1;

            if (plate_for != stage - 1) {
                char rel[96];

                if (plate) ezTextureFree(plate);
                snprintf(rel, sizeof rel,
                         SR("System\\SongSelect\\Stage\\TT_Stage_%d.bmp"),
                         stage - 1);
                plate = screen_texture_load(g_spec, rel);
                plate_for = stage - 1;
            }
            if (plate) {
                ezSetCombiner(0);
                ezSetBlend(2, 2);   /* the original's, measured: b2/2 */
                draw_texture(plate, 138.0f, 35.0f, 0.0f, 0.0f, 0xffffffff);
                ezSetBlend(5, 6);
            }
        }
        /* THE "USES KEYS" PANEL, at (24, 292) - the pair drawn on the way out
         * of m435730 (../../src/songselectpage.cpp:338). One MASK for every
         * mode under blend 9/6, then a per-mode PLATE under 2/2:
         *
         *     mode 10 (EZ2Catch)  TT_UseKey_catch_panel.bmp
         *     mode 1  (RubyMix)   TT_UseKey_ruby_panel.bmp
         *     otherwise           TT_UseKey2_panel.bmp
         *
         * IT IS HIDDEN AT REST. f_c04b4 steps **+30 while f_20c6bc >= 1 and
         * -30 to zero while it is 0**, and f_20c6bc is raised while the
         * OPTION overlay is up - so this legend belongs to the options, not
         * to the wheel. Drawing it always put it over a song row, which is
         * how the direction got checked. The port's own flag for that overlay
         * is `opt_page`. */
        {
            ez2_mode um = ez2_mode_from_name(mode_name);

            if (!st->ukey_tried) {
                st->ukey_tried = 1;
                st->ukey_mask = screen_texture_load(g_spec, 
                    SR("system\\SongSelect\\TT_UseKey2_panel_m.bmp"));
                st->ukey[0] = screen_texture_load(g_spec, 
                    SR("system\\SongSelect\\TT_UseKey2_panel.bmp"));
                st->ukey[1] = screen_texture_load(g_spec, 
                    SR("system\\SongSelect\\TT_UseKey_ruby_panel.bmp"));
                st->ukey[2] = screen_texture_load(g_spec, 
                    SR("system\\SongSelect\\TT_UseKey_catch_panel.bmp"));
            }
            st->ukey_fade += (st->opt_page >= 1) ? 30 : -30;
            if (st->ukey_fade > 255) st->ukey_fade = 255;
            if (st->ukey_fade < 0)   st->ukey_fade = 0;
            if (st->ukey_fade > 0) {
                EzTexture *plate = (um == EZ2_MODE_CATCH) ? st->ukey[2]
                                 : (um == EZ2_MODE_RUBY)  ? st->ukey[1]
                                                          : st->ukey[0];
                unsigned a = (unsigned)st->ukey_fade;
                unsigned col = (a << 24) | (a << 16) | (a << 8) | a;

                if (st->ukey_mask) {
                    ezSetBlend(9, 6);
                    draw_texture(st->ukey_mask, 24.0f, 292.0f, 0.0f, 0.0f, col);
                }
                if (plate) {
                    ezSetBlend(2, 2);
                    draw_texture(plate, 24.0f, 292.0f, 0.0f, 0.0f, col);
                }
            }
        }
        ezSetBlend(5, 6);

        wide_pop(&sw);
        wide_push_disc(&sw);
        /* The disc cursor clip keeps turning over the focus. */
        if (st->disccur && ez2_bga_clip_frames(st->disccur) > 0)
            ez2_bga_clip_draw(st->disccur,
                              (int)(st->disccur_frame %
                                    (unsigned)ez2_bga_clip_frames(st->disccur)));
        /* The version badge: m439f00 ticks it every frame and, once done,
         * seeks to 0x78 and ticks on - so frames 0..119 play once and
         * 120..end cycle. */
        if (st->verbadge && ez2_bga_clip_frames(st->verbadge) > 0) {
            int n = ez2_bga_clip_frames(st->verbadge), f = st->verbadge_frame;

            if (f >= n)
                f = n > 0x78 ? 0x78 + (f - n) % (n - 0x78) : n - 1;
            ez2_bga_clip_draw(st->verbadge, f);
            st->verbadge_frame++;
        }
        wide_pop(&sw);

        /* The BPM readout, at the update tick's own coordinates - every
         * page arm calls m434080(235, 250, f84, ...). */
        if (st->cursor >= 0 && st->cursor < db->count) {
            const ez2_song_entry *ce = &db->entries[st->cursor];
            float lo = 0.0f, hi = 0.0f;
            const char *at = "";        /* the chart chosen */
            int two;
            int k;

            for (k = 0; k < EZ2_SONGDB_STEPS; k++)
                if (ce->steps[k].level > 0) {
                    lo = ce->steps[k].a;
                    hi = ce->steps[k].b;
                    break;
                }
            for (k = 0; k < st->chart_count && st->charts_for == st->cursor; k++)
                if (st->charts[k].tier == st->tier)
                    at = st->charts[k].path;
            if (hi <= 0.0f && !ez2_faithful())      /* an added song */
                bpmbar_range(at, &lo, &hi);
            wide_push(&sw, EZ_ANCHOR_LEFT);
            draw_bpm_readout(st, 235.0f, 250.0f, lo, hi);
            wide_pop(&sw);

            /* update @0x443380's cluster order is m434080, drawLevels,
             * drawCourseRankTable, m4394e0 - so the panel goes here, over
             * the BPM readout and UNDER the rank table and the plates. */
            /* (and 2P's column, the port's: -1 while there is one for both) */
            two = select_two_tiers(mode_name) ? select_tier2(st) : -1;
            if (two >= 0) {
                st->lv_col2 += ((float)two - st->lv_col2) * 0.33333334f;
                if ((float)two - st->lv_col2 < 0.01f && (float)two - st->lv_col2 > -0.01f)
                    st->lv_col2 = (float)two;
            }
            draw_level_panel(st, ce, phase, frames, &sw, two);

            /* The four difficulty plates (m4394e0's row): one column per
             * tier with a chart, at the game's own 371/417/463/509 and
             * y = 362, the selected column lit. The layout clip carries the
             * NM/HD/SHD/EX captions these sit under. */
            {
                static const float kPlateX[4] =
                    { 371.0f, 417.0f, 463.0f, 509.0f };
                float t2 = (float)st->tier * 46.0f;   /* (g_4abd14 - 1) * 46 */

                wide_push_disc(&sw);

                for (k = 0; k < 4 && k < EZ2_SONGDB_STEPS; k++)
                    if (ce->steps[k].level > 0)
                        draw_difficulty_plate(st, ce->steps[k].level,
                                              kPlateX[k], 362.0f,
                                              tier_tint(k, st->tier, two, 0xdcdcdcdcu));

                /* AND ITS CURSOR. m4394e0 eases f_c047c toward the column a
                 * third of the way per tick and puts levelcursor2.str at
                 * (f_c047c + 394, 387) - the marker that says which column
                 * B2/B4 are on while the wheel still has the focus. */
                st->lv_curx2 += (t2 - st->lv_curx2) * 0.33333334f;
                if (t2 - st->lv_curx2 < 0.5f && t2 - st->lv_curx2 > -0.5f)
                    st->lv_curx2 = t2;
                if (st->lvcursor2 && ez2_bga_clip_frames(st->lvcursor2) > 0)
                    ez2_bga_clip_draw_at(st->lvcursor2,
                        frames % ez2_bga_clip_period(st->lvcursor2),
                        st->lv_curx2 + 394.0f, 387.0f);
                if (two >= 0) {
                    const float gap = st->lv_col2 * 46.0f - st->lv_curx2;

                    if ((gap > 1.0f || gap < -1.0f) && st->lvcursor2 &&
                        ez2_bga_clip_frames(st->lvcursor2) > 0)
                        ez2_bga_clip_draw_at(st->lvcursor2,
                            frames % ez2_bga_clip_period(st->lvcursor2),
                            st->lv_col2 * 46.0f + 394.0f, 387.0f);
                    /* a wide page has the credits under the row: over it there */
                    seat_tags_draw(st, 401.0f, sw.on ? 336.0f : 398.0f, st->lv_curx2 + 401.0f, 46.0f);
                }
                wide_pop(&sw);
                if (!ez2_faithful() && !(ez2_mode_from_name(mode_name) >= EZ2_MODE_5RADIO &&
                                         ez2_mode_from_name(mode_name) <= EZ2_MODE_14RADIO)) {
                    const float in = st->opt_slide > st->p2_opt_slide ? st->opt_slide : st->p2_opt_slide;

                    /* under the levels; a wide page has the credits there: beside them */
                    if (sw.on)
                        wide_push(&sw, EZ_ANCHOR_RIGHT);
                    else
                        wide_push_disc(&sw);
                    bpmbar_draw(g_spec, at, ez2_mode_from_name(mode_name), sw.on ? 440.0f : 381.0f,
                                two >= 0 && !sw.on ? 413.0f : 396.0f,
                                1.0f - in / 200.0f);     /* an option layer would leave its foot */
                    wide_pop(&sw);
                }
            }
        }

        /* AFTER THE DISCS. update @0x443380 draws the course-panel cluster
         * - the BPM, drawLevels, drawCourseRankTable, m4394e0 - after the
         * page's own draw, so the ranking sits OVER the carousel. It was
         * emitted before it here and the focused disc covered it. */
        /* WHICH SIDE THE RANKING SITS ON IS THE PAGE'S, NOT A CHOICE.
         * drawWheel - the RADIO modes' page - calls drawRankTable(120, 89)
         * and offsets every glyph by `f_20c69c - k_tableOriginX`, so it
         * comes in from the LEFT. The keys pages call
         * drawCourseRankTable(577, 152) instead, four sites in update
         * @0x443380, and that one's offset is `k_tableOriginX - f_20c69c` -
         * the opposite sign, so it comes in from the RIGHT. k_tableOriginX
         * is 213, which is also the slide's cap: at rest both offsets are
         * zero and the table sits where its call puts it.
         *
         * The port drew the left one for every mode and drew it always.
         *
         * WHAT THE PORT SHOWS THERE IS ITS OWN RANKING - the song's top
         * eight out of rank_<mode>_<chart>.bin - where a keys page's
         * drawCourseRankTable reads per-course, per-stage rows the port has
         * no model for. Same slot, same ease, the data it has. */
        /* Drawn at every brightness, as the original does: fully out it is
         * an invisible quad at x 717, off the 640 screen, but it is in the
         * draw list (ranking5k, select frames 0..900). */
        {
            int radio = (ez2_mode_from_name(mode_name) >= EZ2_MODE_5RADIO &&
                         ez2_mode_from_name(mode_name) <= EZ2_MODE_14RADIO);

            if (radio)
                draw_rank_table(st, 120.0f, 89.0f,
                                st->rank_slide - 213.0f, st->rank_bright, 8,
                                0, 1);
            else {
                select_songrank(st, root, db->entries[st->cursor].key, select_two_tiers(mode_name) ? select_tier2(st) : st->tier);
                wide_push(&sw, EZ_ANCHOR_RIGHT);
                if (st->scores)
                    scorebar_draw(g_spec, st->score, st->scores, st->rank_slide / 213.0f, (float)st->rank_bright / 255.0f);
                else draw_rank_table(st, 577.0f, 152.0f,
                                213.0f - st->rank_slide, st->rank_bright, 5,
                                &st->songrank, 0);
                wide_pop(&sw);
            }
        }

        /* The scroll cursor on the layout's left rail track (m4394e0's
         * tail): the wheel fraction 0..100 - capped to 100 from 99.8 -
         * rides x=12, y = frac*3 + 110, the _m shadow under 9,6 and the
         * cursor under 2,2, both at natural size and angle 0. */
        {
            float frac = wheel->scroll / (float)wheel->count;

            wide_push(&sw, EZ_ANCHOR_LEFT);
            if (frac >= 99.8f)
                frac = 100.0f;
            ezSetBlend(9, 6);
            if (st->scrollcur_m)
                draw_texture(st->scrollcur_m, 12.0f, frac * 3.0f + 110.0f,
                             0.0f, 0.0f, 0xffffffff);
            ezSetBlend(2, 2);
            if (st->scrollcur)
                draw_texture(st->scrollcur, 12.0f, frac * 3.0f + 110.0f,
                             0.0f, 0.0f, 0xffffffff);
            ezSetBlend(5, 6);
            wide_pop(&sw);
        }
    }

    /* THE TEXT LIST IS THE NO-LAYOUT FALLBACK, and nothing else. The game's
     * own select page has no text list - f_dc, the only list panel in the
     * tree, is CV2Mix's alone (src/songselectcv2page.cpp) - and it used to
     * be toggleable here, which put a menu panel on a play key. Without the
     * layout chart there is no other way to see what the wheel holds, so it
     * stays for that case: necessary, and only then. */
    if (native)
        goto no_list;

    top = select_top(st, db->count);

    /* The cursor bar, EASED the way the game's list panel eases its own
     * (drawListPanel @0x432f00): a third of the remaining gap per frame,
     * snapping once inside half a pixel. The bar is one rectangle chasing
     * the cursor's row, not a per-row highlight. */
    {
        float cy = (float)(SELECT_TOP_Y + (st->cursor - top) * SELECT_ROW_H);
        float d;

        if (st->bar_y < 0.0f)
            st->bar_y = cy;
        d = cy - st->bar_y;
        if (d < 0.5f && d > -0.5f)
            st->bar_y = cy;
        else
            st->bar_y += d * 0.33333334f;
        ezFillRect(8, (int)(st->bar_y + 0.5f) - 2, panel_w, SELECT_ROW_H - 1,
                   native ? 0xff28304c : 0xff303048);
    }

    for (row = 0; row < SELECT_ROWS && top + row < db->count; row++) {
        const ez2_song_entry *e = &db->entries[top + row];
        const SelectRowTex *r = select_row_find(st, top + row);
        int y = SELECT_TOP_Y + row * SELECT_ROW_H;
        int on = (top + row == st->cursor);

        if (r && r->disc)
            draw_texture(r->disc, 16.0f, (float)y, 32.0f, 32.0f,
                         on ? 0xffffffff : 0xffb0b0b0);

        if (r && r->title) {
            int tw = 0, th = 0;

            ezTextureSize(r->title, &tw, &th);
            draw_texture(r->title, 56.0f, (float)y, (float)tw, (float)th,
                         on ? 0xffffffff : 0xffa0a0a0);
        } else {
            /* The key IS the title in twelve of the thirteen tables; the
             * name field is only filled in for CV2Mix, where the key is a
             * number instead. Print the name when there is one and the BPM
             * otherwise, which is the other thing the table knows and a
             * player can use. */
            if (e->name[0])
                snprintf(line, sizeof line, "%-16.16s %.24s", e->key, e->name);
            else
                snprintf(line, sizeof line, "%-24.24s %3d BPM", e->key,
                         (int)e->steps[0].b);
            ezDrawText(56, y + 8, line, on ? 0xffffffff : 0xff909090);
        }

        /* The cursor row carries its level too, at the panel's edge, so the
         * wheel answers "what am I about to play" without a second look. */
        if (on && !native) {   /* the native layout's bottom bar carries it */
            for (i = 0; i < st->chart_count; i++)
                if (st->charts[i].tier == st->tier) {
                    snprintf(line, sizeof line, "LV %d", st->charts[i].level);
                    ezDrawText(SCREEN_W - 90, y + 8, line, 0xffffff40);
                    break;
                }
        }
    }

    /* The cursor song's tiers and their levels. Which one is chosen is shown
     * by COLOUR, not by a marker character: the HUD font is 3x5 and has no
     * punctuation to spare. */
    {
        int x = 16;
        int y = SELECT_TOP_Y + SELECT_ROWS * SELECT_ROW_H + 8;

        for (i = 0; i < st->chart_count; i++) {
            int here = st->charts[i].tier == st->tier;
            snprintf(line, sizeof line, "%s %d",
                     ez2_songdb_tier_name(st->charts[i].tier),
                     st->charts[i].level);
            ezDrawText(x, y, line, here ? 0xffffffff : 0xff606060);
            x += 90;
        }
        if (!st->chart_count)
            ezDrawText(16, y, "NO CHART", 0xffff6060);
    }

no_list:
    /* THE OPTION PANEL IS DRAWN LAST, over everything else. update
       @0x443380 refreshes its two charts AFTER the page draw and after the
       course-panel cluster - m434080's BPM, drawLevels,
       drawCourseRankTable, m4394e0 - so it covers the disc and the
       difficulty numbers rather than sliding in behind them. It used to be
       emitted right after the ranking table, which is near the TOP of the
       page's own drawing. */
    /* THE PANEL'S FOUR READOUT ROWS, and they are DIFFERENT PER PAGE -
     * the per-mode handler re-seeds all four every tick under
     * `if (f_20c6bc >= 1)` (songselectinput.cpp:638), switching on
     * g_37dced4:
     *
     *   page one  row3 EFFECTOR_CATE_1          row4 f_bfee8[g_37dcecc]
     *             row5 f_bfe9c[g_37dcea4]       row6 f_bff54 (fixed)
     *   page two  row3 EFFECTOR_CATE_2          row4 f_bfed4[g_37dcec8]
     *             row5 f_bfe5c[g_37dcee4]       row6 f_bff58[g_37dced0]
     *
     * ALL FOUR ARE DRIVEN NOW. The first pass drove rows 3, 4 and 6 and
     * keyed its dirty check on `order` alone - which is CONSTANT on page
     * two, so after the first frame there nothing was ever re-set again
     * and every button but page one's FX2 changed a counter that no cell
     * read. The key is the whole row set. */
    /* AND IT IS DRAWN WHILE IT IS CLOSED, PARKED OFF THE RIGHT EDGE. The
     * original does not stop drawing the layer when it slides away - it
     * draws it at slide 0, which is 511 px right of its authored place, so
     * `p_effectpop` sits at x 714 and the three option rows at 827..1339,
     * entirely off a 640-wide screen. Measured on play5k_hits: it is there
     * on frames 9..1070 of a select nobody opened the layer on, always at
     * the same x. CV2 has no option layer (its effector row IS the options)
     * and never loads one. */
    select_opts_layers_draw(st, mode_name, frames);

    /* NO "SELECT DIFFICULTY" CAPTION. The game has no such text: what
     * appears on the selection is drawLevels' PANEL (draw_level_panel
     * above), which slides down from off screen carrying the gradient
     * banner, the NM/HD/SHD/EX caption strip and the four big level
     * glyphs. The port drew a line of its own font in its place. */
    /* And no key legend at the bottom either - the keys are in the readme
     * and in tools/ez2port.sh's header. */
}

/* Run the select screen until something is chosen. Returns 1 with `out` set,
 * or 0 if the player quit.
 *
 * `frame_limit` and `shot` are what make a screen testable with nobody at the
 * keyboard: the same pair play_chart already takes, for the same reason. */
/* THE SONG SELECT'S COUNTDOWN, from the ctor @0x435390 (`f_bfd48 = 0x50`,
 * `f_bfd58 = 10`, songselectctor.cpp:1708) and update2 @0x446540's phases 4
 * and 5 (songselectupdate2.cpp:819-906):
 *
 *   phase 4 (the wheel):  f_bfd5c += 1; at 60: f_bfd48 -= 1, and under ten
 *                         timecount.wav; at 0: f_bfda4 = 1, f_bfd58 = 10, the
 *                         option layer closes, DECIDE plays, and the keys
 *                         modes go to phase 5 (the difficulty page) while
 *                         the radio four and CV2 go straight to 7 (confirm).
 *   phase 5 (difficulty): while f_bfda4 == 0 the same 80 s clock keeps
 *                         (a quoted block of the reconstruction is left out of this copy)
 *
 * drawCounter @0x434a30 (songselect.cpp:298) draws two 32x32 digits of
 * `VF\TimeFont\Time_%d.bmp` at (568,20) and (590,20), blend (2,2), from
 * f_bfd58 on the expired difficulty page and f_bfd48 everywhere else, on
 * every frame of phases 2, 4, 5, 6 and 7. The ten glyphs and the tick are
 * shared by the song select and the radio channel page, so they live
 * here and are freed with the plate at shutdown. */
static EzTexture *g_timefont[10];
static int g_timefont_tried;
static EzSound *g_snd_timecount;

void timefont_draw(int value)
{
    int i;

    if (!g_timefont_tried) {
        char path[96];

        g_timefont_tried = 1;
        for (i = 0; i < 10; i++) {
            snprintf(path, sizeof path,
                     SR("system\\SongSelect\\VF\\TimeFont\\Time_%d.bmp"), i);
            g_timefont[i] = screen_texture_load(g_spec, path);
        }
    }
    if (value < 0) value = 0;
    ezSetCombiner(0);
    ezSetBlend(2, 2);
    if (g_timefont[value % 10])
        draw_texture(g_timefont[value % 10], 590.0f, 20.0f, 32.0f, 32.0f,
                     0xffffffff);
    if (g_timefont[value / 10 % 10])
        draw_texture(g_timefont[value / 10 % 10], 568.0f, 20.0f, 32.0f, 32.0f,
                     0xffffffff);
}

/* CV2MIX COUNTS DOWN IN ITS OWN 64x64 GLYPHS, and not through drawCounter:
 * its update arm is m439dc0 @0x439dc0 (../../src/songselect.cpp:105), which
 * paints the mask run under blend (9,6) and the solid run under (2,2) at
 * (566,0) and (526,0), always from f_bfd48 - there is no difficulty page on
 * this screen to give the expired ten-second count a use. */
void cv2_timefont_draw(SelectState *st, int value)
{
    if (value < 0)
        value = 0;
    ezSetCombiner(0);
    ezSetBlend(9, 6);
    if (st->cv2_time_m[value % 10])
        draw_texture(st->cv2_time_m[value % 10], 566.0f, 0.0f, 64.0f, 64.0f,
                     0xffffffff);
    if (st->cv2_time_m[value / 10 % 10])
        draw_texture(st->cv2_time_m[value / 10 % 10], 526.0f, 0.0f, 64.0f,
                     64.0f, 0xffffffff);
    ezSetBlend(2, 2);
    if (st->cv2_time[value % 10])
        draw_texture(st->cv2_time[value % 10], 566.0f, 0.0f, 64.0f, 64.0f,
                     0xffffffff);
    if (st->cv2_time[value / 10 % 10])
        draw_texture(st->cv2_time[value / 10 % 10], 526.0f, 0.0f, 64.0f,
                     64.0f, 0xffffffff);
}

void timecount_play(const char *root)
{
    if (!g_snd_timecount) {
        char path[2048];

        if (ez2_vfs_resolve(root, SR("system\\ModeSelect\\timecount.ssf"), path,
                            sizeof path))
            g_snd_timecount = ezSoundLoad(path);
        if (!g_snd_timecount)
            return;
    }
    ezSoundStop(g_snd_timecount);
    ezSoundPlay(g_snd_timecount, 0);
}

void timefont_free(void)
{
    int i;

    for (i = 0; i < 10; i++)
        if (g_timefont[i]) { ezTextureFree(g_timefont[i]); g_timefont[i] = 0; }
    g_timefont_tried = 0;
    if (g_snd_timecount) { ezSoundFree(g_snd_timecount); g_snd_timecount = 0; }
}

/* THE SONG SELECT'S EXIT EYECATCH - update2 @0x446540 phases 8 and 9 and
 * update @0x443380's cases 8/9: `system\eyecatch\<song>.bmp` drawn plain
 * (blend 2,1) under `channel_eyecatch\common\Stage_Mask.bmp` (9,6) and
 * `Stage_1.bmp` (2,2), fading in from black ten a tick (phase 8), then held
 * sixty ticks (phase 9, `f_a0 >= 0x3c`) before the hand-over. The radio
 * family and CV2 pick their own pictures; the radio page runs run_eyecatch
 * for stage 1 instead.
 *
 * CV2 RUNS IT TOO, and the port used to skip it. Measured on playcv2_hits:
 * the original's select screen is 1038 frames where the port's was 951, and
 * the missing 87 are exactly this - 26 of fade at ten a tick and 60 of hold.
 * It draws ONE picture, `system\CV2Mix\eyecatch\<name>.bmp` at 1024x512
 * over the whole screen under blend (2,1), with neither the stage mask nor
 * the stage plate; and it is keyed by the song's stripped NAME, as every
 * other CV2 asset is, not by the numeric key. */
static void select_eyecatch(const char *root, const ez2_song_entry *e,
                            int cv2, int frame_limit, const char *shot)
{
    char rel[300];
    EzTexture *pic, *mask, *plate;
    int level = 0, hold = 0, frames = 0;

    (void)root;
    if (cv2) {
        char stem[160];

        snprintf(stem, sizeof stem, "%s", e->name[0] ? e->name : e->key);
        strip_variant(stem);
        snprintf(rel, sizeof rel, SR("system\\CV2Mix\\eyecatch\\%s.bmp"), stem);
    } else if (!ez2_usersongs_asset(e->key, "Eyecatch", rel, sizeof rel)) {
        snprintf(rel, sizeof rel, SR("system\\eyecatch\\%s.bmp"), e->key);
    }
    pic = screen_texture_load(g_spec, rel);
    /* THE STAGE PLATE IS THE RADIO FAMILY'S ONLY. Phase 7 of update2
     * @0x446540 loads Stage_Mask and Stage_1 inside the `f78 == 6/7/8/9`
     * arm (songselectupdate2.cpp:980-985) and nowhere else, and update
     * @0x443380 draws the two handles unconditionally - unloaded, they
     * draw nothing. So a keys mode's eyecatch is the song's picture alone;
     * the port drew the mask and the "1st stage" plate over every one of
     * them, on every stage (the owner, cabinet 2026-09-12). The original's
     * own 5KeyMix session (ez2oracle/ending5k, orig/textures.txt) loads
     * system\eyecatch\<song>.bmp and neither plate. The radio page's
     * stage-1 pick goes through run_eyecatch, which keeps its plate. */
    mask = 0;
    plate = 0;
    if (!pic)
        return;
    while (ezPlatformPump()) {
        EzInputEvent ev[16];

        if (frame_limit >= 0 && frames >= frame_limit)
            break;
        ezBeginFrame();
        fill_screen(0xff000000);
        ezSetCombiner(0);
        ezSetBlend(2, 1);
        if (pic)   draw_texture(pic, 0.0f, 0.0f, 0.0f, 0.0f, 0xffffffff);
        ezSetBlend(9, 6);
        if (mask)  draw_texture(mask, 0.0f, 0.0f, 0.0f, 0.0f, 0xffffffff);
        ezSetBlend(2, 2);
        if (plate) draw_texture(plate, 0.0f, 0.0f, 0.0f, 0.0f, 0xffffffff);
        ezSetBlend(5, 6);
        draw_fade(level);
        ezEndFrame();
        ezPresent();
        frames++;
        credit_pump(ev, ezInputEvents(ev, 16));  /* no input but a coin */
        if (level < 255) {
            level += transition_step(0, 10);   /* a theme's pace, with one */
            if (level > 0xfe)
                level = 0xff;
        } else if (++hold >= 0x3c) {
            take_shot(shot);
            break;
        }
        frame_pace();
    }
    if (pic)   ezTextureFree(pic);
    if (mask)  ezTextureFree(mask);
    if (plate) ezTextureFree(plate);
}

static ez2_bga_clip *seat_p1, *seat_p2, *wait_p2;   /* the seat plates, see run_select */

/* WHICH TREE THEY CAME FROM. CV2Mix ships its own copies under
 * System\CV2Mix\Common and they are not the shared ones: measured on
 * playcv2_hits, its player plate is 256 wide at (0,448) where the shared one
 * is 128 at (-12,445), and its wait plate sits at (384,448) rather than
 * (506,445). The clips are held across screens, so the tree they were opened
 * from has to be remembered or a CV2 stage would leave the wrong plates
 * behind for the next mode. */
static int seat_from_cv2 = -1;

/* THE RADIO WHEEL'S RANK TABLE IS THE SAME drawRankTable(120, 89): the
 * course wheel runs on the song select's class, and its table is the keys
 * page's own drawer with the course's ranking (loadRankingFile on every
 * move). The channel screen used to draw a different art set (nrf/scfont
 * glyphs on white_entry rows); measured on course5k the original parks
 * p_rank_panel at -206.5 and srf glyph rows at -166.5.. - exactly what
 * draw_rank_table gives at (120, 89) with dx = slide - 213. A file-static
 * state of its own: the drawer loads its glyphs and panel lazily. */
void select_rank_table_draw(const char *root, const char *mode_name,
                            const char *key, float x, float y, float dx,
                            int bright)
{
    static SelectState cst;
    static char loaded_key[128];

    if (key && strcmp(loaded_key, key) != 0) {
        ez2_mode_ranking_load(root, mode_name, key, 0, &cst.ranktab);
        snprintf(loaded_key, sizeof loaded_key, "%s", key);
    }
    draw_rank_table(&cst, x, y, dx, bright, 8, 0, 1);
}


static const char *cat_word(int i)
{
    static char own[2][32];

    if (i >= EZ2_TAB_PLAYER && i < EZ2_TAB_CATS) {
        cards_tab_name(i - EZ2_TAB_PLAYER, own[i - EZ2_TAB_PLAYER], sizeof own[0]);
        return own[i - EZ2_TAB_PLAYER];
    }
    if (i >= 0 && i < EZ2_SONGDB_CATEGORIES)
        return ez2_tab_word(i);
    i -= EZ2_SONGDB_CATEGORIES;
    if (i >= 0 && i < ez2_usercats_count()) {
        const char *l = ez2_usercats_label(i);

        return l && l[0] ? l : ez2_usercats_name(i);
    }
    return "";
}

/* THE OPTION LAYER'S WORDS, after the effector's own value plates
 * (System\SongSelect\Effector\EFFECTOR_*.bmp, songselectctor.cpp): a row's
 * name, its values in counter order, and how many there are. */
static const struct {
    const char *name;
    int         count;
    const char *value[12];
} k_opt_words[EZ2_OPTROW_COUNT] = {
    { "", 0, { "" } },
    { "Note order", 11, { "OFF", "RANDOM", "S-RANDOM", "PS", "FR", "M-RANDOM", "H-RANDOM",
                          "MIRROR", "MIRROR A", "KEY", "SP" } },
    { "Note skin", 12, { "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12" } },
    { "Fader", 4, { "OFF", "FADE OUT", "FADE IN", "BLINK" } },
    { "Panel", 4, { "OFF", "REVERSE", "4D", "5D" } },
    { "Background", 3, { "ON", "BLACK", "OFF" } },
    { "Auto", 4, { "OFF", "SCRATCH", "PEDAL", "SCRATCH + PEDAL" } },
    { "Switch", 2, { "OFF", "ON" } },
    { "4D", 2, { "OFF", "ON" } },
};

/* THE DECK on the song select (deck.c): what each control does on the
 * wheel, with the option layer up, on the difficulty page and in CV2Mix -
 * the arms of the input switch below, read where they decide. The 2P
 * option panel (P2 START + key 3) is not shown. */
static void select_deck(menu_scene *msc, const SelectState *st, const char *mode_name,
                        int phase, int picked, int secs, int cv2m, int straight)
{
    ez2_mode m = ez2_mode_from_name(mode_name);
    int radio = m >= EZ2_MODE_5RADIO && m <= EZ2_MODE_14RADIO;
    DeckHints dh;
    int side, k, pedal = ezInputDown(EZ_IN_PEDAL) || ezInputDown(EZ_IN_P2_PEDAL);

    deck_hints_clear(&dh);
    if (!picked) {
        for (side = 0; side < (g_p2_join || menu_wide(mode_name) ? 2 : 1); side++) {
            unsigned char *c = dh.side[side];

            if (cv2m) {                     /* one chart a song: the wheel and go */
                c[DECK_TT] = EZS_ACT_MOVE;
                c[DECK_KEY1] = c[DECK_KEY1 + 2] = c[DECK_KEY1 + 4] = EZS_ACT_DECIDE;
            } else if (phase == 1) {        /* the difficulty page */
                c[DECK_TT] = EZS_ACT_TIER;
                c[DECK_KEY1 + 1] = c[DECK_KEY1 + 3] = EZS_ACT_TIER;
                c[DECK_KEY1] = c[DECK_KEY1 + 2] = c[DECK_KEY1 + 4] = EZS_ACT_DECIDE;
            } else if (st->opt_page > 0) {  /* the option layer: the wheel waits */
                c[DECK_KEY1] = c[DECK_KEY1 + 2] = c[DECK_KEY1 + 4] = EZS_ACT_DECIDE;
                c[DECK_KEY1 + 1] = c[DECK_KEY1 + 3] = EZS_ACT_STYLE;
                c[DECK_PEDAL] = EZS_ACT_STYLE;
            } else {                        /* the wheel */
                c[DECK_TT] = EZS_ACT_MOVE;
                /* the page opens only with FX1 and both STARTs up */
                if (!ezInputDown(EZ_IN_EFFECT1) && !ezInputDown(EZ_IN_START) &&
                    !ezInputDown(EZ_IN_P2_START))
                    c[DECK_KEY1] = c[DECK_KEY1 + 2] = c[DECK_KEY1 + 4] =
                        straight ? EZS_ACT_PLAY : EZS_ACT_DECIDE;
                c[DECK_KEY1 + 1] = c[DECK_KEY1 + 3] = EZS_ACT_TIER;
            }
        }
        /* either START backs out of the difficulty page while time is left */
        if (!cv2m && phase == 1 && secs != 0)
            dh.side[0][DECK_START] = dh.side[1][DECK_START] = EZS_ACT_BACK;
        if (cv2m) {
            for (k = 0; k < 4; k++)
                dh.fx[k] = EZS_ACT_CHANGE;
        } else if (phase == 0 && st->opt_page > 0) {
            if (!pedal)
                dh.fx[0] = EZS_ACT_PAGE;
            for (k = 2; k <= 4; k++)
                if (ez2_select_fx_row(m, st->opt_page, k) != EZ2_OPTROW_NONE)
                    dh.fx[k - 1] = EZS_ACT_CHANGE;
        } else if (phase == 0) {
            if (!pedal)
                dh.fx[0] = EZS_ACT_OPTIONS;
            if (!radio)
                dh.fx[1] = dh.fx[2] = EZS_ACT_CATEGORY;
            dh.fx[3] = EZS_ACT_RANKING;
        }
    }
    menu_scene_deck(msc, &dh);
}

/* The option layer as a skin's data, for both selects. */
void select_opts_feed(menu_scene *m, SelectState *st, const char *mode_name)
{
    ez2_scene *s = menu_scene_raw(m);

    if (!s)
        return;
    menu_scene_signal(m, EZS_SIG_OPTION_PAGE, (float)st->opt_page);
    menu_scene_signal(m, EZS_SIG_OPTION_PAGES,
                      ez2_mode_from_name(mode_name) == EZ2_MODE_RUBY ? 1.0f : 2.0f);
    menu_scene_signal(m, EZS_SIG_STYLE, (float)g_mix_style);
    menu_scene_signal(m, EZS_SIG_NOTE_ORDER, (float)st->order);
    menu_scene_signal(m, EZS_SIG_NOTE_SKIN, (float)st->opt_a4);
    menu_scene_signal(m, EZS_SIG_FADER, (float)st->opt_c8);
    menu_scene_signal(m, EZS_SIG_PANEL, (float)st->opt_ee4);
    menu_scene_signal(m, EZS_SIG_BGA_OPTION, (float)st->opt_bga);
    menu_scene_signal(m, EZS_SIG_AUTO, (float)st->opt_auto);
    /* THE OPTION LAYER'S ROWS, while a page is up: one entry per effector
     * key that steps something on it (ez2_select_fx_row) - offset the key's
     * place (FX2 0, FX3 1, FX4 2), values the key (2..4), the option
     * (ez2_optrow), its value and how many values it has; words its name
     * and value. Empty while the layer is shut. */
    if (ez2_scene_wants_list(s, "Options")) {
        EzsItem items[3];
        ez2_mode md = ez2_mode_from_name(mode_name);
        int fx, n = 0;

        for (fx = 2; st->opt_page > 0 && fx <= 4; fx++) {
            ez2_optrow row = ez2_select_fx_row(md, st->opt_page, fx);
            int *v = select_opt_counter(st, row);

            if (row == EZ2_OPTROW_NONE || !v)
                continue;
            memset(&items[n], 0, sizeof items[n]);
            items[n].offset = (float)(fx - 2);
            items[n].index = (int)row;
            items[n].value[0] = (float)fx;
            items[n].value[1] = (float)row;
            items[n].value[2] = (float)*v;
            items[n].value[3] = (float)(row == EZ2_OPTROW_PANEL && md == EZ2_MODE_SCRATCH
                                            ? 2 : k_opt_words[row].count);
            n++;
        }
        ez2_scene_list(s, "Options", items, n);
        for (fx = 0; fx < n; fx++) {
            int row = items[fx].index, v = (int)items[fx].value[2];
            char key[8];

            snprintf(key, sizeof key, "FX%d", (int)items[fx].value[0]);
            ez2_scene_item_word(s, "Options", fx, "key", key);
            ez2_scene_item_word(s, "Options", fx, "name", k_opt_words[row].name);
            ez2_scene_item_word(s, "Options", fx, "value",
                                v >= 0 && v < k_opt_words[row].count ? k_opt_words[row].value[v] : "");
        }
    }
}

/* ---- the song select as a skin's data (SKIN-EDITOR-ROADMAP.md A2, A3) ----
 *
 * Everything the classic screen shows, sent to its scene every frame: the
 * state as channels, and four lists - `Wheel` (the name rail's rows: offset
 * from the focus, the song's index, values level at the cursor's tier / its
 * version / the classic rail's plate top / its brightness, words title and
 * key, picture the title plate), `Categories` (the strip: offset from the bank shown,
 * picture the tab), `Tiers` (the four columns: offset from the cursor's,
 * values level / 1 when it has a chart) and `Ranking` (the chart's top
 * five: offset the row, values score / place, word name). The pictures:
 * `disc` (the focused disc, the cursor tier's face) and each list's
 * entries `<stream>.<index>`. */
static void select_scene_feed(menu_scene *m, SelectState *st, const ez2_songdb *db,
                              const ez2_select_wheel *w, const char *mode_name,
                              int countdown, int picked, int stage, int rounds)
{
    ez2_scene *s = menu_scene_raw(m);
    const ez2_song_entry *cur = st->cursor >= 0 && st->cursor < db->count
                                    ? &db->entries[st->cursor] : 0;
    float lo = 0.0f, hi = 0.0f;
    int k;

    if (!s)
        return;
    menu_scene_signal(m, EZS_SIG_COUNTDOWN, (float)countdown);
    menu_scene_signal(m, EZS_SIG_LEAVING, picked ? 1.0f : 0.0f);
    menu_scene_signal(m, EZS_SIG_MENU_PAGES, 2.0f);
    menu_scene_signal(m, EZS_SIG_CREDIT_SHOWN, 1.0f);
    menu_scene_signal(m, EZS_SIG_MODE, (float)ez2_mode_from_name(mode_name));
    menu_scene_signal(m, EZS_SIG_SEATED, 1.0f);
    menu_scene_signal(m, EZS_SIG_P2 + EZS_SIG_SEATED, g_p2_join ? 1.0f : 0.0f);
    menu_scene_signal(m, EZS_SIG_TIER, (float)st->tier);
    menu_scene_signal(m, EZS_SIG_CATEGORY, (float)st->cat);
    menu_scene_signal(m, EZS_SIG_RANK_SHOWN, st->rank_on ? 1.0f : 0.0f);
    menu_scene_signal(m, EZS_SIG_STAGE, (float)stage);
    menu_scene_signal(m, EZS_SIG_ROUNDS, (float)rounds);
    if (cur) {
        for (k = 0; k < EZ2_SONGDB_STEPS; k++)
            if (cur->steps[k].level > 0) {
                lo = cur->steps[k].a;
                hi = cur->steps[k].b;
                break;
            }
        menu_scene_signal(m, EZS_SIG_BPM, hi);
        menu_scene_signal(m, EZS_SIG_BPM_LOW, lo);
        menu_scene_signal(m, EZS_SIG_SONG_VERSION, (float)cur->kind);
        menu_scene_signal(m, EZS_SIG_LEVEL,
                          st->tier >= 0 && st->tier < EZ2_SONGDB_STEPS
                              ? (float)cur->steps[st->tier].level : 0.0f);
    }
    if (ez2_scene_wants_image(s, "disc"))
        ez2_scene_image(s, "disc", st->bigdisc);

    /* the name rail's rows, focus at d = 700 */
    if (ez2_scene_wants_list(s, "Wheel")) {
        EzsItem items[40];
        int slot, n = 0, nslots = ez2_select_rail_slots(w);

        for (slot = 0; slot < nslots && n < 40; slot++) {
            ez2_select_rail r;
            const ez2_song_entry *e;

            if (!ez2_select_rail_place(w, slot, &r) || r.entry < 0 || r.entry >= db->count)
                continue;
            e = &db->entries[r.entry];
            memset(&items[n], 0, sizeof items[n]);
            /* the rail's own distance (the ring wrapped), 700 the focus */
            items[n].offset = (r.d - 700.0f) / 100.0f;
            items[n].index = r.entry;
            items[n].value[0] = st->tier >= 0 && st->tier < EZ2_SONGDB_STEPS
                                    ? (float)e->steps[st->tier].level : 0.0f;
            items[n].value[1] = (float)e->kind;
            /* the classic rail's own place and fade for the row: the plate's
             * top (by its title's height, as the rail draws it), and its
             * brightness 0..255 */
            {
                SelectRowTex *row = select_row_find(st, r.entry);
                int tw = 0, th = 32;

                if (row && row->title)
                    ezTextureSize(row->title, &tw, &th);
                items[n].value[2] = r.y + (float)th * 0.5f + EZ2_SELECT_RAIL_DY + 0.5f;
            }
            items[n].value[3] = (float)(r.bright < 0 ? 0 : r.bright);
            n++;
        }
        ez2_scene_list(s, "Wheel", items, n);
        for (k = 0; k < n; k++) {
            const ez2_song_entry *e = &db->entries[items[k].index];
            char rel[160], slotname[48];
            const char *title = 0;
            SelectRowTex *row = select_row_find(st, items[k].index);

            snprintf(rel, sizeof rel, "system/songname/%s.abm", e->key);
            title = ez2_textspec_words(rel);
            ez2_scene_item_word(s, "Wheel", k, "title", title ? title : e->name);
            ez2_scene_item_word(s, "Wheel", k, "key", e->key);
            snprintf(slotname, sizeof slotname, "Wheel.%d", items[k].index);
            if (row && row->title && ez2_scene_wants_image(s, slotname))
                ez2_scene_image(s, slotname, row->title);
        }
    }
    if (ez2_scene_wants_list(s, "Categories")) {
        EzsItem items[EZ2_TAB_CATS];
        int i, n = 0;
        float ring = st->tabs.n ? st->tabs.ring : 100.0f;

        cat_art_load(st);
        for (i = 0; i < st->tabs.n; i++) {
            float pos = st->tabs.at[i] - st->strip_scroll;

            if (pos > ring / 2) pos -= ring;
            if (-ring / 2 > pos) pos += ring;
            memset(&items[n], 0, sizeof items[n]);
            items[n].offset = pos / 100.0f;
            items[n].index = st->tabs.cat[i];
            items[n].value[0] = st->tabs.cat[i] == st->cat ? 1.0f : 0.0f;
            n++;
        }
        ez2_scene_list(s, "Categories", items, n);
        for (i = 0; i < n; i++)
            ez2_scene_item_word(s, "Categories", i, "name", cat_word(items[i].index));
        for (i = 0; i < n; i++) {
            char slotname[48];

            snprintf(slotname, sizeof slotname, "Categories.%d", items[i].index);
            if (st->catart[items[i].index] && ez2_scene_wants_image(s, slotname))
                ez2_scene_image(s, slotname, st->catart[items[i].index]);
        }
    }
    menu_scene_word(m, "category", cat_word(st->cat));
    select_opts_feed(m, st, mode_name);
    if (cur && ez2_scene_wants_list(s, "Tiers")) {
        EzsItem items[4];

        for (k = 0; k < 4; k++) {
            int c, has = 0;

            for (c = 0; c < st->chart_count; c++)
                if (st->charts[c].tier == k)
                    has = 1;
            /* four fixed columns: offset the column, value 2 the cursor's */
            memset(&items[k], 0, sizeof items[k]);
            items[k].offset = (float)k;
            items[k].index = k;
            items[k].value[0] = (float)cur->steps[k].level;
            items[k].value[1] = (float)has;
            items[k].value[2] = k == st->tier ? 1.0f : 0.0f;
        }
        ez2_scene_list(s, "Tiers", items, 4);
        {
            static const char *const kTierWord[4] = { "NM", "HD", "SHD", "EX" };

            for (k = 0; k < 4; k++)
                ez2_scene_item_word(s, "Tiers", k, "name", kTierWord[k]);
        }
    }
    if (ez2_scene_wants_list(s, "Ranking")) {
        EzsItem items[5];

        for (k = 0; k < 5; k++) {
            memset(&items[k], 0, sizeof items[k]);
            items[k].offset = (float)k;
            items[k].index = k;
            items[k].value[0] = (float)st->ranktab.score[k];
            items[k].value[1] = (float)(k + 1);
        }
        ez2_scene_list(s, "Ranking", items, 5);
        for (k = 0; k < 5; k++)
            ez2_scene_item_word(s, "Ranking", k, "name", st->ranktab.name[k]);
    }
}

/* When the song list was asked for, until its first picture has shown (the log). */
double g_select_asked;

static void select_up(void)
{
    if (g_select_asked > 0.0)
        ezLogf("load: song select up %.0f ms after it was asked for\n",
               ezTimeMsF() - g_select_asked);
    g_select_asked = 0.0;
}

/* EZ2_TRACE_SCREENS: the tab, and what is on it */
static void tab_trace(const SelectState *st, const ez2_songdb *db)
{
    const ez2_song_entry *e = db->count > 0 ? &db->entries[st->cursor < db->count ? st->cursor : 0] : 0;

    if (getenv("EZ2_TRACE_SCREENS"))
        printf("tab: %s, %d songs, on %s at level %d\n", cat_word(st->cat), db->count, e ? e->key : "-",
               e ? e->steps[0].level : 0);
}

/* Another page: nothing that was loaded by its place in the old one stands. */
static void select_page_new(SelectState *st, int cursor)
{
    int k;

    st->cursor = cursor;
    st->charts_for = -1;
    st->bigdisc_for = -1;
    st->sw_for = -1;
    st->rank_for = -1;
    st->songrank_for = -1;
    st->verbadge_for = -1;              /* cursor 0 -> 0 is a new song */
    st->bar_y = -1.0f;
    for (k = 0; k < SELECT_CACHE; k++)
        select_row_drop(&st->rowtex[k]);
    g_prefetch.full = 0;
}

/* Who plays, or what they played or searched for, may be another than when the tabs
 * were made: the players' own again, and the page when it is one of theirs, or when
 * a search is to be shown. 1 = it is a new page. */
static int select_tabs_tick(SelectState *st, ez2_songdb *db, const ez2_songdb *full, const char *mode_name,
                            int played)
{
    char key[EZ2_SONGDB_KEY + 1] = "";
    const int more = st->tabs_turn != cards_found_turn() && st->tabs_who == cards_who();
    int i, at = 0, show, was, found;

    if (!st->tabs_own)
        return 0;
    show = cards_show(&found);
    if (show >= 0 && !found && st->cat == EZ2_TAB_PLAYER + show)
        show = -1;                      /* they are there, on the song they chose */
    if (!played && show < 0 && !more && st->tabs_who == cards_who())
        return 0;
    was = st->cat;
    tabs_build(st);
    if (show >= 0 && select_tab_there(st, EZ2_TAB_PLAYER + show))
        st->cat = EZ2_TAB_PLAYER + show;
    else
        show = -1;
    if (!select_tab_there(st, st->cat)) {
        st->cat = st->tabs.cat[0];
        st->strip_scroll = ez2_tabs_at(&st->tabs, st->cat);
    } else if (st->cat < EZ2_TAB_PLAYER)
        return 0;
    if (st->cursor >= 0 && st->cursor < db->count)
        snprintf(key, sizeof key, "%s", db->entries[st->cursor].key);
    seed_page(full, mode_name, st->cat, db);
    if ((played || more) && show < 0 && st->cat == was)     /* the one they were on may be out of their search: */
        at = st->cursor < db->count ? st->cursor : db->count > 0 ? db->count - 1 : 0;       /* the one in its place */
    for (i = 0; (played || more) && show < 0 && i < db->count; i++)
        if (strcmp(db->entries[i].key, key) == 0) {
            at = i;
            break;
        }
    select_page_new(st, at);
    return 1;
}

int run_select(ez2_songdb *db, const ez2_songdb *full,
                      const char *root,
                      const char *mode_name, SelectState *st,
                      ez2_song_chart *out, int frame_limit, const char *shot,
                      int auto_pick, int stage, int rounds)
{
    g_spec = screen_spec_reload(g_spec, "select.ini");
    g_screen = "select"; trace_screen();
    /* A theme's scene behind the song select (SCENE-RENDERER.md step 4),
     * in place of the backdrop clip; it hears the wheel. */
    menu_scene *msc = menu_skin_open(g_spec);
    int msc_cur = -1, msc_phase = 0, msc_picked = 0;
    int msc_tier = -1, msc_style = -1, msc_opt = -1, msc_optsum = -1;
    lights_off();
    int frames = 0, picked = 0, skinned = 0, warmed = 0;
    /* CV2Mix differs from every other mode on this screen in three ways -
     * its music, its confirm, and its panel. See the three blocks below. */
    const int cv2m = (ez2_mode_from_name(mode_name) == EZ2_MODE_CV2);
    /* AND A THEME MAY HAVE NO DIFFICULTY PAGE (flow.ini `[select]
     * difficulty = none`, MODDING.md 5.2 R3): the black keys already pick
     * the tier on the wheel, so a white key plays it at once and the clock
     * confirms it - CV2Mix's way, with the tier. Never in faithful mode. */
    const int straight = !cv2m && flow_variant_is("select.difficulty", "none");
    /* THE DIFFICULTY PHASE - m444ae0 @0x444ae0's state 5, the port's shape:
     * START on a song opens the tier pick instead of playing at once. The
     * wheel freezes, the scratch and level keys move the TIER - the disc's
     * swing and the lit plate are the game's own feedback for it - the
     * confirm is refused for the first 30 ticks exactly as the original
     * gates its white keys, and F backs out (the original's key 4). */
    int phase = 0, phase_age = 0;
    JudgeCode jcode;          /* JUDGEMENT CHANGE's code and plate */
    judge_code_open(&jcode);
    /* The countdown - see timefont_draw. `secs` is f_bfd48, `sub` f_bfd58,
     * `subsec` f_bfd5c, `expired` f_bfda4. */
    int secs = 80, sub = 10, subsec = 0, expired = 0;
    /* The pager's and FX3's hold-to-repeat counters (m4445c0 @0x4445c0:
     * `f_c0e28/2c` armed at 150 ticks, one page every 4; input5KeyMix
     * @0x43ff00: FX3 held 150 ticks steps the note skin every 5). */
    int hold2 = 0, hold3 = 0;
    /* Mode_Outro.str - the mode plate animating OUT over the wheel as it
     * fades in: the ctor @0x435390 loads it with modetext%02d(_m) in cells
     * 4/5 (songselectctor.cpp:1157-1163), phase 1 plays modeoutro.wav
     * (songselectupdate2.cpp:467) and update draws it, once, until done
     * (songselectupdate.cpp:80, :263). The port used to play this clip at
     * the END of a session (SCREEN-AUDIT.md 2.2, 3.13). */
    ez2_bga_clip *outro = 0;
    EzSound *snd_outro = 0;
    int outro_frame = 0, drawn = 0;
    int own_held[EZ2_PLAYERS] = { 0, 0 };   /* each side's START + KEY3, their own layer */
    /* Closed on entry. play_chart clears the same struct on ITS entry, so
     * neither screen can inherit the other's panel. */
    if (getenv("EZ2_PANEL_DEMO")) {          /* see play_chart's hook */
        st->p2_opt_page = 1;
        st->p2_opt_slide = 511.0f;
        st->opts[1].note_style = 2;          /* a visibly different note skin */
        st->opts[1].order      = 7;          /* MIRROR, so the cell differs */
        if (getenv("EZ2_PANEL_BOTH")) {      /* both, to SEE why only one */
            st->opt_page = 1;
            st->opt_slide = 511.0f;
            st->order = 5;
            st->opt_a4 = 6;
        }
        if (getenv("EZ2_PANEL_P1")) {        /* 1P's instead, on the left */
            st->p2_opt_page = 0;
            st->p2_opt_slide = 0.0f;
            st->opt_page = 1;
            st->opt_slide = 511.0f;
            st->p1_own = 1;
            st->order = 7;
            st->opt_a4 = 2;
        }
    }
    Fade fd;
    ez2_bga_clip *bgclip = 0, *layout = 0;
    SelWide page;           /* how the page is laid out this frame */
    /* The wheel model - the game's step thresholds and chase
     * (ez2/selectwheel.[ch]). The scratch channels' presses feed it. */
    ez2_select_wheel wheel;
    EzSound *snd_move = 0, *snd_decide = 0;
    /* THE REST OF THE CTOR'S VOICES (@0x435390). The port had the move and
       the confirm and used the move for everything else, which is why the
       buttons sounded wrong rather than silent: the original plays a
       DIFFERENT sample for each of these. */
    EzSound *snd_level = 0, *snd_nolevel = 0;   /* m_bfd38 / m_bfd3c */
    EzSound *snd_efftab = 0, *snd_effsnd = 0;   /* m_bfd18 / m_bfd1c */
    EzSound *snd_skin = 0;                     /* m_bfd40, SkinChange.wav */
    /* THE PREVIEW: system\preview\<key>.ssf, 462 of them shipped - the
     * wheel plays the cursor song's snippet after a short dwell, looped,
     * the way the cabinet does. */
    EzSound *prev = 0, *prev_new = 0;
    int prev_got;
    /* AND CV2'S LOOPING BGM ITS OWN, which is the whole point of the second
     * handle. It used to share `prev`, and `prev` is stopped and freed on
     * every cursor step - that is the preview's rule, m_sndPreview->q5() in
     * inputCV2Mix's `moved` arm - so the background music restarted each
     * time the wheel moved. They are two objects in the original: the pump
     * in update2 @0x446540 restarts m_sndPreview under the CV2 flag CLEAR
     * and m_bfd44 under it set, and nothing in the move arm touches the
     * second. */
    EzSound *bgm = 0;
    int bgm_tried = 0;
    int prev_for = -1, prev_ask = -1;
    {
        char op[2048], img[96];
        ez2_mode om = ez2_mode_from_name(mode_name);

        /* never in CV2MIX: update @0x443380 leaves m_bc674 undrawn on
         * g_1b2eb6c, in both phases that draw it. CV2 has no plate, and the
         * clip stands on 5K ONLY's without one. */
        if (!cv2m &&
            ez2_vfs_resolve(root, SR("system\\modeselect\\VF_ModeInout\\Mode_Outro.str"),
                            op, sizeof op))
            outro = screen_clip_load(g_spec, op);
        if (outro && (int)om >= 0 && (int)om < 12) {
            snprintf(img, sizeof img,
                     SR("system\\modeselect\\VF_ModeInOut\\modetext%02d_m.bmp"), (int)om + 1);
            ez2_bga_clip_set_texture(outro, 4, 0, img);
            snprintf(img, sizeof img,
                     SR("system\\modeselect\\VF_ModeInOut\\modetext%02d.bmp"), (int)om + 1);
            ez2_bga_clip_set_texture(outro, 5, 0, img);
        }
        if (ez2_vfs_resolve(root, SR("system\\modeselect\\modeoutro.ssf"), op, sizeof op))
            snd_outro = ezSoundLoad(op);
    }

    /* The screen's own scenery, per the ctor's manifest @0x435390: the
     * SongSelect_BG movie at the back, songselect_bg.str's animated layer
     * over it, and the VF layout frame over that (players +0xbc890 and
     * +0xbccc8 in the original). The port's widgets ride on top. */
    {
        char vp[2048];

        /* CV2MIX BRINGS ITS OWN BACKDROP. The ctor @0x435390 branches on the
         * CV2 flag for this exact chart (../../src/songselectctor.cpp:1088):
         *
         *     g_1b2eb6c ? "system\\CV2Mix\\ModeSelect\\BG\\tgbg.str"
         *               : "system\\SongSelect\\bg\\default\\songselect_bg.str"
         *
         * and the port took the second arm for every mode, which is why CV2's
         * select screen wore the ordinary one. There is no CV2 movie in the
         * ctor's manifest - tgbg.str IS the animation - so the .spv stays on
         * the normal path only. */
        if (ez2_mode_from_name(mode_name) == EZ2_MODE_CV2) {
            if (ez2_vfs_resolve(root,
                                SR("system\\CV2Mix\\ModeSelect\\BG\\tgbg.str"),
                                vp, sizeof vp))
                bgclip = screen_clip_load(g_spec, vp);
        } else {
            /* NO MOVIE HERE. `bg/SongSelect_BG.spv` sits beside the clip
             * and the port used to draw it behind - but `songselect_bg.str`
             * is 75 opaque 512x512 `loop####` frames over the whole screen
             * (plus an e_scanline mask), so the movie is never once visible.
             * It is a dev placeholder (the owner, 2026-09-07): a smooth blue
             * gradient nothing like the screen's real backdrop. Decoding a
             * 1978-frame movie every frame to draw it under an opaque layer
             * is pure waste. */
            if (ez2_vfs_resolve(root,
                                SR("system\\SongSelect\\bg\\default\\songselect_bg.str"),
                                vp, sizeof vp))
                bgclip = screen_clip_load(g_spec, vp);
        }
        /* AND ITS OWN LAYOUT FRAME. The same block that picks the backdrop
         * picks this one (../../src/songselectctor.cpp:1111 against :1130):
         * the keys modes attach `SongSelect\VF\songselect_layout.str` to
         * +0xbccc8, CV2 attaches `CV2Mix\ModeSelect\tgselect.str` to the
         * same member, and the radio modes 6..9 take neither - they get
         * `SongSelect\CourseLayout.str` on a different member (+0xbcaac).
         * Only the CV2 half is corrected here; the port has never drawn the
         * course layout and that is its own gap. */
        if (ez2_vfs_resolve(root,
                            ez2_mode_from_name(mode_name) == EZ2_MODE_CV2
                                ? SR("system\\CV2Mix\\ModeSelect\\tgselect.str")
                                : SR("system\\SongSelect\\VF\\songselect_layout.str"),
                            vp, sizeof vp))
            layout = screen_clip_load(g_spec, vp);
        st->hint_off = 0;

        /* The move and confirm sounds the ctor loads (@0x435390): select2
         * for the keys modes, select for the radio modes 6..9, decide for
         * the confirm - the code says .wav, the tree ships .ssf, the same
         * substitution the preview already makes. */
        {
            ez2_mode m = ez2_mode_from_name(mode_name);
            int cv2 = (m == EZ2_MODE_CV2);
            /* AND ITS OWN VOICES. The same ctor branches the move and the
             * confirm on the CV2 flag too (../../src/songselectctor.cpp:921
             * and :938), from `system\CV2Mix\Common\`:
             *
             *     move    CV2 select.wav | radio 6..9 select.wav | select2.wav
             *     decide  CV2 decide.wav | decide.wav
             *
             * The port played the shared pair for CV2, the same way it wore
             * the shared backdrop. */
            const char *mv = cv2 ? SR("system\\CV2Mix\\Common\\select.ssf")
                           : (m >= EZ2_MODE_5RADIO && m <= EZ2_MODE_14RADIO)
                                 ? SR("system\\SongSelect\\select.ssf")
                                 : SR("system\\SongSelect\\select2.ssf");
            const char *dc = cv2 ? SR("system\\CV2Mix\\Common\\decide.ssf")
                                 : SR("system\\SongSelect\\Decide.ssf");

            if (ez2_vfs_resolve(root, mv, vp, sizeof vp))
                snd_move = ezSoundLoad(vp);
            if (ez2_vfs_resolve(root, dc, vp, sizeof vp))
                snd_decide = ezSoundLoad(vp);
            /* LevelChange when the difficulty column MOVED and NoLevelChange
               when it could not - m444ae0 @0x444ae0 picks between them on
               `if (g_4abd14 != prev)`, which is the pair's whole point. */
            if (ez2_vfs_resolve(root, SR("system\\SongSelect\\LevelChange.ssf"),
                                vp, sizeof vp))
                snd_level = ezSoundLoad(vp);
            if (ez2_vfs_resolve(root, SR("system\\SongSelect\\NoLevelChange.ssf"),
                                vp, sizeof vp))
                snd_nolevel = ezSoundLoad(vp);
            /* EffectTab on the option layer's own toggle, EffectSound on a
               step inside it - update2 @0x446540, the m_bfd18 site beside
               `f_ec = (f_ec == 0)` and the m_bfd1c one gated on
               `f_20c6bc >= 1 && (getState(7)|| (8) || (9))`. */
            if (ez2_vfs_resolve(root, SR("system\\SongSelect\\EffectTab.ssf"),
                                vp, sizeof vp))
                snd_efftab = ezSoundLoad(vp);
            if (ez2_vfs_resolve(root, SR("system\\SongSelect\\EffectSound.ssf"),
                                vp, sizeof vp))
                snd_effsnd = ezSoundLoad(vp);
            /* The PEDAL's own voice - update2 @0x446540 sounds m_bfd40 on
               the skin step. */
            if (ez2_vfs_resolve(root, SR("system\\SongSelect\\SkinChange.ssf"),
                                vp, sizeof vp))
                snd_skin = ezSoundLoad(vp);
        }
    }

    select_tabs_tick(st, db, full, mode_name, 1);
    tab_trace(st, db);
    ez2_select_wheel_init(&wheel, db->count, st->cursor);
    /* THE SEAT PLATES. update @0x443380's wheel state ticks 1PLAYER.str for
     * a seated P1 (`countListA() == 2 || (getListAF8() == 0 && countListA()
     * == 1)`), 2PLAYER.str for a seated P2, and for a lone player the OTHER
     * side's wait plate (`countListA() != 2`: getListAF8() == 1 ->
     * 1PLAYERWait.str, else 2PLAYERWait.str) - the ctor @0x435390 loads all
     * of them from System\common. Measured: player_1 at (-12.5,445.5) and
     * pleasewait at (506.5,445.5) on every wheel frame with P1 alone. Kept
     * for the process, like the stage plate above. */
    {
        char rel[256], pp[2048];
        const char *dir = cv2m ? "CV2Mix\\Common" : "Common";

        if (seat_from_cv2 != cv2m) {
            ez2_bga_clip_free(seat_p1); seat_p1 = 0;
            ez2_bga_clip_free(seat_p2); seat_p2 = 0;
            ez2_bga_clip_free(wait_p2); wait_p2 = 0;
            seat_from_cv2 = cv2m;
        }
        snprintf(rel, sizeof rel, SR("system\\%s\\1Player.str"), dir);
        if (!seat_p1 && ez2_vfs_resolve(root, rel, pp, sizeof pp))
            seat_p1 = screen_clip_load(g_spec, pp);
        snprintf(rel, sizeof rel, SR("system\\%s\\2Player.str"), dir);
        if (!seat_p2 && ez2_vfs_resolve(root, rel, pp, sizeof pp))
            seat_p2 = screen_clip_load(g_spec, pp);
        snprintf(rel, sizeof rel, SR("system\\%s\\2PLAYERWait.str"), dir);
        if (!wait_p2 && ez2_vfs_resolve(root, rel, pp, sizeof pp))
            wait_p2 = screen_clip_load(g_spec, pp);
    }
    fade_reset(&fd);
    /* CV2 FADES IN AT FIVE A FRAME WHERE THE KEYS MODES DO THIRTY. Measured
     * off the original's own fade quad on the select screen: playcv2_hits
     * has `modeselect\fadeblack` at alpha 1 on frame 0 and +5 a frame to
     * 0xfb on frame 50, so its phase 2 is 51 frames long, not 9 - and the
     * countdown, which update2 only runs once the screen is up, first ticks
     * on frame 111 there against frame 69 on every keys select. */
    fd.in_frames = cv2m ? 51 : 9;   /* phase 2: f_bfdb8 += 0x1e (CV2: 5) */
    fd.out_frames = 51;    /* phase 7: f_bfdb8 -= 5, TT_DiscCloseUp over it */

    while (ezPlatformPump()) {
        EzInputEvent ev[32];
        int nev, i;

        if (!picked && phase == 0)
            select_fx_lamps(ez2_mode_from_name(mode_name), st);
        lights_frame(EZ2_LIGHTS_SELECT, mode_name);
        /* Phase 7 ramps the preview down with the picture:
         * `m_sndPreview->q8((f_bfdb8 - 0xff) * 10000 / 300)`. */
        if (picked && prev && fd.leave_at >= 0)
            ezSoundVolume(prev, (fade_level(&fd, frames) - 255) * 10000 / 300);
        if (picked && fade_gone(&fd, frames)) {
            if (prev) { ezSoundStop(prev); ezSoundFree(prev); prev = 0; }
            /* the song's picture held on a timer: not under a theme's
             * pace (screen_paced_out) */
            if (!screen_paced_out(0))
                select_eyecatch(root, &db->entries[st->cursor], cv2m,
                                frame_limit, shot);
            ez2_bga_clip_free(outro);
            if (snd_outro) { ezSoundStop(snd_outro); ezSoundFree(snd_outro); }
            lights_off();
            judge_code_free(&jcode);
            menu_scene_close(msc);
            ez2_bga_clip_free(bgclip);
            ez2_bga_clip_free(layout);
            if (prev) { ezSoundStop(prev); ezSoundFree(prev); }
            if (bgm)  { ezSoundStop(bgm);  ezSoundFree(bgm);  bgm = 0; }
            if (snd_move)   { ezSoundStop(snd_move);   ezSoundFree(snd_move); }
            if (snd_decide) { ezSoundStop(snd_decide); ezSoundFree(snd_decide); }
            if (snd_level)  { ezSoundStop(snd_level);  ezSoundFree(snd_level); }
            if (snd_nolevel){ ezSoundStop(snd_nolevel);ezSoundFree(snd_nolevel);}
            if (snd_efftab) { ezSoundStop(snd_efftab); ezSoundFree(snd_efftab); }
            if (snd_effsnd) { ezSoundStop(snd_effsnd); ezSoundFree(snd_effsnd); }
            if (snd_skin)   { ezSoundStop(snd_skin);   ezSoundFree(snd_skin); }
            return 1;
        }

        /* WITH NOBODY AT THE KEYBOARD the frame limit means "time is up".
         * For a person that is a quit; under --auto it is a PICK, and it
         * happens after a short beat rather than the whole budget - an
         * unattended session should not idle at a menu. */
        if (!picked && auto_pick &&
            frames >= ((frame_limit >= 0 && frame_limit < 30) ? frame_limit
                                                              : 30)) {
            int k;
            take_shot(shot);       /* the wheel as last presented */
            select_refresh(st, db, root, mode_name, &wheel);
            select_tier_tick(st);
            for (k = 0; k < st->chart_count; k++)
                if (st->charts[k].tier == st->tier_chart) {
                    *out = st->charts[k];
                    picked = 1;
                    fade_leave(&fd, frames);
                    break;
                }
            if (!picked) {
                    lights_off();
                    judge_code_free(&jcode);
                    menu_scene_close(msc);
                    ez2_bga_clip_free(bgclip);
                ez2_bga_clip_free(layout);
                if (prev) { ezSoundStop(prev); ezSoundFree(prev); }
                if (bgm)  { ezSoundStop(bgm);  ezSoundFree(bgm);  bgm = 0; }
                if (snd_move)   { ezSoundStop(snd_move);   ezSoundFree(snd_move); }
                if (snd_decide) { ezSoundStop(snd_decide); ezSoundFree(snd_decide); }
                return 0;          /* the cursor's song has no such tier */
            }
        }
        if (frame_limit >= 0 && frames >= frame_limit) {
            lights_off();
            judge_code_free(&jcode);
            menu_scene_close(msc);
            ez2_bga_clip_free(bgclip);
            ez2_bga_clip_free(layout);
            if (prev) { ezSoundStop(prev); ezSoundFree(prev); }
            if (bgm)  { ezSoundStop(bgm);  ezSoundFree(bgm);  bgm = 0; }
            if (snd_move)   { ezSoundStop(snd_move);   ezSoundFree(snd_move); }
            if (snd_decide) { ezSoundStop(snd_decide); ezSoundFree(snd_decide); }
            if (snd_level)  { ezSoundStop(snd_level);  ezSoundFree(snd_level); }
            if (snd_nolevel){ ezSoundStop(snd_nolevel);ezSoundFree(snd_nolevel);}
            if (snd_efftab) { ezSoundStop(snd_efftab); ezSoundFree(snd_efftab); }
            if (snd_effsnd) { ezSoundStop(snd_effsnd); ezSoundFree(snd_effsnd); }
            if (snd_skin)   { ezSoundStop(snd_skin);   ezSoundFree(snd_skin); }
            ez2_bga_clip_free(outro);
            if (snd_outro) { ezSoundStop(snd_outro); ezSoundFree(snd_outro); }
            return picked;
        }

        /* The preview waits for the game's own dwell - the idle counter
         * @0x43b8d0 reaches 0x1e ticks after the last step (the old 20-frame
         * guess is retired). */
        /* CV2MIX PLAYS A LOOPING BGM, NOT PER-SONG PREVIEWS.
         *
         * update2 @0x446540's pump says it outright - "restart whichever
         * voice this mode owns":
         *
         *     (a quoted block of the reconstruction is left out of this copy)
         *
         * and the ctor loads m_bfd44 as
         * `System\CV2Mix\ModeSelect\Modeselect.wav` with the LOOP flag set
         * (src/songselectctor.cpp:918). The port ran the preview path for
         * every mode, and CV2's table keys by NUMBER - "92" for `11ambit-5o1`
         * - so it asked for `system\preview\92.ssf`, found nothing, and the
         * screen sat in silence. That is the reported "no background music".
         *
         * IT HAS ITS OWN HANDLE. It used to share `prev` with the preview,
         * and `prev` is stopped and freed on every cursor step - which is
         * the PREVIEW's rule, not this one's - so the background music
         * restarted each time the wheel moved (the owner, 2026-09-08). The
         * two are separate objects in the original and the move arm touches
         * only m_sndPreview. */
        if (cv2m && !bgm_tried) {
            char bp[2048];

            /* Tried ONCE, whether or not it loads, or a tree without the
             * file would re-resolve a path every frame for the whole
             * screen. */
            bgm_tried = 1;
            if (ez2_vfs_resolve(root,
                                SR("system\\CV2Mix\\ModeSelect\\ModeSelect.ssf"),
                                bp, sizeof bp) &&
                (bgm = ezSoundLoad(bp)) != 0)
                ezSoundPlay(bgm, 1);
        }
        if (!cv2m &&
            prev_for != st->cursor && prev_ask != st->cursor && wheel.idle >= 6 &&
            st->cursor >= 0 && st->cursor < db->count) {
            char pp[2048], leaf[160];
            const char *key = db->entries[st->cursor].key;

            /* read on a thread while the dwell runs (ahead.c): it is megabytes */
            prev_ask = st->cursor;
            snprintf(leaf, sizeof leaf, SR("system\\preview\\%s.ssf"), key);
            if (ez2_usersongs_asset(key, "Preview", pp, sizeof pp))
                ahead_preview(0, pp);
            else
                ahead_preview(root, leaf);
        }
        if (!cv2m &&
            prev_for != st->cursor && ez2_select_wheel_wants_preview(&wheel) &&
            st->cursor >= 0 && st->cursor < db->count &&
            (prev_got = ahead_preview_take(&prev_new)) != 0) {
            char pp[2048], leaf[160];

            if (prev) {
                ezSoundStop(prev);
                ezSoundFree(prev);
                prev = 0;
            }
            prev_for = st->cursor;
            snprintf(leaf, sizeof leaf, SR("system\\preview\\%s.ssf"),
                     db->entries[st->cursor].key);
            if (prev_got > 0)
                prev = prev_new;
            else if (ez2_usersongs_asset(db->entries[st->cursor].key, "Preview", pp, sizeof pp) ||
                     ez2_vfs_resolve(root, leaf, pp, sizeof pp))
                prev = ezSoundLoad(pp);
            if (prev) {
                /* levelled like the song's own play (ez2/loudness.h) -
                 * the DJM previews were built 8 dB under the game's */
                double trim = ezp_loud_trim(1, db->entries[st->cursor].key);

                if (trim != 0.0)
                    ezSoundTrim(prev, trim);
                ezSoundPlay(prev, 1);
                if (getenv("EZ2_TRACE_SCREENS"))
                    printf("select: preview %s at frame %d (dwell %d)\n",
                           db->entries[st->cursor].key, frames, wheel.idle);
            }
        }

        /* after the first frame: until then the pictures warm.c had made for
         * this screen are still to be taken */
        if (frames > 0)
            select_prefetch(st, db, full, root, mode_name);
        if (frames == 40 && !picked)    /* settled: the stage's panel, meanwhile */
            warm_stage(root, mode_name);
        if (picked && !warmed) {
            warmed = 1;
            warm_song(out->path);
        }
        select_refresh(st, db, root, mode_name, &wheel);
        /* clampCursor: m4458d0 on the wheel (not in the radio four, which
         * have no column - their charts carry no NM), m444ae0 on the
         * difficulty page; both return with the option panel up. */
        if (st->opt_page == 0)
            select_tier_tick(st);
        if (select_two_tiers(mode_name))
            select_pairs_tick(st, mode_name, 0);
        if (cv2m)
            cv2_fx_tick(st, db);
        st->disccur_frame++;
        /* The scene hears the wheel, compared with last frame's: the cursor
         * moving is a move, the difficulty page opening or a chart picked
         * the decide, the page closing unpicked the back. */
        if (msc) {
            if (msc_cur >= 0 && wheel.cursor != msc_cur)
                menu_scene_event(msc, EZS_HIT_MENU_MOVE);
            if (phase > msc_phase || (picked && !msc_picked))
                menu_scene_event(msc, EZS_HIT_MENU_DECIDE);
            else if (phase < msc_phase && !picked)
                menu_scene_event(msc, EZS_HIT_MENU_BACK);
            {
                int optsum = st->order * 1000000 + st->opt_a4 * 10000 + st->opt_c8 * 1000 +
                             st->opt_ee4 * 100 + st->opt_bga * 10 + st->opt_auto;

                if (msc_tier >= 0 && st->tier != msc_tier)
                    menu_scene_event(msc, EZS_HIT_TIER_MOVE);
                if (msc_style >= 0 && g_mix_style != msc_style)
                    menu_scene_event(msc, EZS_HIT_STYLE_CHANGE);
                if (msc_opt >= 0 && st->opt_page != msc_opt)
                    menu_scene_event(msc, EZS_HIT_OPTION_TAB);
                if (msc_optsum >= 0 && optsum != msc_optsum)
                    menu_scene_event(msc, EZS_HIT_OPTION_STEP);
                msc_tier = st->tier;
                msc_style = g_mix_style;
                msc_opt = st->opt_page;
                msc_optsum = optsum;
            }
            select_scene_feed(msc, st, db, &wheel, mode_name,
                              (phase == 1 && expired) ? sub : secs, picked, stage, rounds);
            select_deck(msc, st, mode_name, phase, picked, secs, cv2m, straight);
            msc_cur = wheel.cursor;
            msc_phase = phase;
            msc_picked = picked;
            menu_scene_menu(msc, wheel.cursor, wheel.count, wheel.scroll / 100.0f);
            /* the page: 0 the wheel, 1 the difficulty page */
            menu_scene_signal(msc, EZS_SIG_MENU_PAGE, (float)(phase != 0));
            /* The words of the song under the cursor and its chosen chart
             * (sent every frame; the library only refills text that
             * changed). */
            if (wheel.cursor >= 0 && wheel.cursor < db->count) {
                int k, level = 0;

                for (k = 0; k < st->chart_count; k++)
                    if (st->charts[k].tier == st->tier_chart)
                        level = st->charts[k].level;
                scene_song_words(menu_scene_raw(msc), db->entries[wheel.cursor].key, level,
                                 mode_name, ez2_songdb_tier_name(st->tier_chart));
            }
        }
        ezBeginFrame();
        /* THE CLOSED OPTION PANELS start drawing at frame ten, and loaded all
         * their art there - a stall in the middle of the mode plate's way
         * out. Drawn once under everything, they load with the rest. */
        if (frames == 0 && !drawn++ && !ez2_faithful() && !cv2m) {
            select_opts_load(st, root, mode_name);
            select_opts_panel_draw(st, mode_name, 0.0f, 10);
            select_opts_style_draw(st, mode_name, 0.0f, 10);
        }
        fill_screen(0xff101018);
        skinned = menu_skin_draw(msc);
        if (!skinned && !menu_scene_draw(msc)) {
            /* The backdrop, and only the backdrop, takes the canvas. */
            ezPushAnchor(g_bg_anchor);
            if (bgclip && ez2_bga_clip_frames(bgclip) > 0)
                ez2_bga_clip_draw(bgclip, frames % ez2_bga_clip_period(bgclip));
            ezPopAnchor();
        }
        /* The veil that used to sit here darkened the MOVIE when no layout
         * frame covered it. With the movie gone (see above) there is nothing
         * to veil: `songselect_bg.str` is the backdrop, and it is authored
         * at the brightness the screen wants. */
        /* THE COUNTDOWN, before the draw as update2 runs before update. */
        if (!picked) {
            int confirm_now = 0;

            /* AND THE CLOCK ONLY RUNS ONCE THE SCREEN IS UP. update2
             * @0x446540 counts f_bfd5c in phase 4, and phase 2 - the fade -
             * comes first; measured, the first tick lands 60 frames after
             * the fade ends on both screens (keys 9 + 60 = 69, CV2
             * 51 + 60 = 111). Counting from frame 0 put the port's whole
             * countdown a fade ahead of the original's. */
            if (frames <= fade_in_frames(&fd))   /* the theme's, with one */
                subsec = 0;
            else
                subsec++;
            if (phase == 0) {
                if (subsec == 60) {
                    secs--;
                    subsec = 0;
                    if (secs < 10 && !expired)
                        timecount_play(root), menu_scene_event(msc, EZS_HIT_TICK);
                }
                if (secs <= 0) {
                    expired = 1;
                    secs = 0;
                    sub = 10;
                }
                if (expired && secs == 0) {
                    st->opt_page = 0;             /* f_20c6bc = 0 */
                    if (snd_decide) {
                        ezSoundStop(snd_decide);
                        ezSoundPlay(snd_decide, 0);
                    }
                    if (cv2m || straight) {
                        confirm_now = 1;          /* phase 7 outright */
                    } else if (st->chart_count > 0) {
                        phase = 1;                /* phase 5 */
                        phase_age = 0;
                    } else {
                        confirm_now = 1;
                    }
                }
            } else if (!expired) {
                if (subsec == 60) {
                    secs--;
                    subsec = 0;
                    if (secs < 6)
                        timecount_play(root), menu_scene_event(msc, EZS_HIT_TICK);
                }
                if (secs <= 0) {
                    secs = 0;
                    confirm_now = 1;
                }
            } else {
                if (subsec == 60) {
                    sub--;
                    subsec = 0;
                    if (sub < 6)
                        timecount_play(root), menu_scene_event(msc, EZS_HIT_TICK);
                }
                if (sub <= 0) {
                    sub = 0;
                    confirm_now = 1;
                }
            }
            if (confirm_now) {
                int k;

                /* phase5_out: DECIDE, then the confirm the white keys make -
                 * the thirty-tick gate does not apply to the clock. */
                if (snd_decide) {
                    ezSoundStop(snd_decide);
                    ezSoundPlay(snd_decide, 0);
                }
                if (cv2m && st->chart_count > 0) {
                    *out = st->charts[0];
                    picked = 1;
                } else {
                    for (k = 0; k < st->chart_count; k++)
                        if (st->charts[k].tier == st->tier_chart) {
                            *out = st->charts[k];
                            picked = 1;
                            break;
                        }
                }
                if (picked)
                    fade_leave(&fd, frames);
                else
                    expired = 0;                  /* nothing at this tier: stay */
            }
        }
        /* Phase 7 (the confirm's fade) shrinks the ranking slide every tick,
         * unconditionally - update2 @0x446540's own tail after the eyecatch
         * loads: f_20c69c -= 25, f_20c698 -= 0x19. The port's phase-1 arm
         * raises rank_on each tick, so the leave clears it after input and
         * before the draw, where the ease reads it. Measured on ranking5k:
         * the panel left at 25 px a frame from the confirm on the original
         * and sat at rest on the port. */
        if (fd.leave_at >= 0)
            st->rank_on = 0;
        page = select_wide(mode_name);
        if (!skinned) {
        draw_select(db, st, &wheel, mode_name, stage, rounds,
                    layout, phase, root, frames);
        /* over the option layer, under the clock; on a wide page clear of the
         * credits and the levels */
        wide_push(&page, EZ_ANCHOR_RIGHT);
        judge_code_draw(&jcode, page.on ? 420.0f : 390.0f);
        wide_pop(&page);
        if (cv2m)
            cv2_timefont_draw(st, secs);
        else {
            wide_push(&page, EZ_ANCHOR_RIGHT);
            timefont_draw((phase == 1 && expired) ? sub : secs);
            wide_pop(&page);
        }
        /* the credits sit under the disc (their art is centred on 319) */
        if (page.on)
            ezPushPlace(1.0f, page.dx + SEL_DISC_X * page.s - 319.0f, 0.0f);
        credit_plate_draw(root);
        wide_pop(&page);
        }
        if (layout && !skinned) {
            wide_push(&page, EZ_ANCHOR_LEFT);
            if (!cards_seat_draw(0, cv2m) && seat_p1 && ez2_bga_clip_frames(seat_p1) > 0)
                ez2_bga_clip_draw(seat_p1, frames % ez2_bga_clip_period(seat_p1));
            wide_pop(&page);
            wide_push(&page, EZ_ANCHOR_RIGHT);
            if (g_p2_join) {
                if (!cards_seat_draw(1, cv2m) && seat_p2 && ez2_bga_clip_frames(seat_p2) > 0)
                    ez2_bga_clip_draw(seat_p2, frames % ez2_bga_clip_period(seat_p2));
            } else if (wait_p2 && ez2_bga_clip_frames(wait_p2) > 0) {
                ez2_bga_clip_draw(wait_p2, frames % ez2_bga_clip_period(wait_p2));
            }
            wide_pop(&page);
        }
        draw_fade(fade_level(&fd, frames));
        if (mode_lead_draw()) {         /* the mode's plate is still arriving */
            ezEndFrame();
            ezPresent();
            select_up();
            menu_events(ev, 32, TT_NONE);
            frame_pace();
            continue;
        }
        if (frames == 0 && snd_outro)
            ezSoundPlay(snd_outro, 0);
        /* THE ENTRY PLATE SITS ABOVE THE FADE. update @0x443380 draws the
         * (-5,-5) fade quad with f_bfdb8 in its alpha and THEN ticks
         * m_bc674 (songselectupdate.cpp:455-459), so the Mode_Outro plate
         * the ranking's interlude left on screen stays solid while the
         * wheel fades in beneath it, and only then slides out - one
         * continuous transition. Drawn under the fade, the plate blinked
         * to black and came back: the "transition plays twice" the owner
         * saw (2026-09-03). */
        if (outro && outro_frame < ez2_bga_clip_frames(outro)) {
            if (!skinned)
                ez2_bga_clip_draw(outro, outro_frame);
            outro_frame++;
        }
        ezEndFrame();
        take_shot(shot);          /* --screen select --shot FILE --shot-skip N: any frame of the wheel */
        if (frame_limit > 0 && frames == frame_limit - 1)
            take_shot(shot);
        ezPresent();
        select_up();
        frames++;

        /* The song select's rule: limit 10 (songselectctor), the wheel's
         * threshold by its length (songselectinput), the difficulty
         * column's 10 (songselectdiffsel). The radio wheels (inputRadioMix
         * @0x43cf30 and siblings) never read the total: edge only. */
        {
            ez2_mode sm = ez2_mode_from_name(mode_name);
            int radio_wheel = (sm >= EZ2_MODE_5RADIO && sm <= EZ2_MODE_14RADIO);

            nev = menu_events(ev, 32, radio_wheel ? 0 : 10,
                              phase == 1 ? 10 : (wheel.count < 8 ? 0x14 : 0xa));
        }
        /* AND NOTHING IS READ WHILE THE SCREEN IS STILL FADING IN. update2
         * @0x446540 runs the wheel's input in phase 4 and the fade is phase
         * 2, so a press that lands during it is simply not there when the
         * handler next looks. Measured on the original's CV2 selects, where
         * the fade is 51 frames and so the window is wide enough to see: on
         * its third select a white key at frame 29 and another at 50 did
         * nothing and the one at 82 confirmed, and on its second the keys at
         * 13 and 48 did nothing where the one at 84 confirmed. The port took
         * the first of them every time and left the screen 80 frames early.
         * (Which of frames 50 and 51 is the first live one the recordings
         * cannot separate - there is no press between 51 and 82 - so the
         * gate is drawn where the countdown's is.) */
        if (frames <= fade_in_frames(&fd))
            nev = 0;
        else if (!picked)
            judge_code_tick(&jcode, root, ev, nev);   /* before the repeats: edges only */
        /* Hold-to-repeat, as an edge the arms below already handle: the
         * pager on either key with the layer down (armed at 150 ms, one
         * page every 4), FX3 on the note skin with page one up (every 5).
         * The order-option key has no repeat in input5KeyMix. */
        if (!picked && phase == 0) {
            int c;

            for (c = 0; c < 2; c++) {
                int ch = c ? EZ_IN_EFFECT3 : EZ_IN_EFFECT2;
                int *h = c ? &hold3 : &hold2;
                /* FX3 repeats on page one only where the mode's handler
                 * has `heldFor(8) >= 0x96 && g_37dcea4 != 7` - nine of
                 * them, and never at skin 7 (ez2_select_fx3_repeats). The
                 * port repeated it in every mode and past 7. */
                int allow = st->opt_page == 0 ||
                            (c && st->opt_page == 1 &&
                             ez2_select_fx3_repeats(
                                 ez2_mode_from_name(mode_name), st->opt_a4));

                if (allow && ezInputDown(ch)) {
                    int period = st->opt_page == 0 ? 4 : 5;

                    (*h)++;
                    /* THE ARM IS 150 MILLISECONDS, NOT 150 TICKS. heldFor is a
                     * millisecond count - effectorinput.cpp reads `>= 500` as
                     * half a second and ez2djupdate2 `>= 5000` as five - so
                     * `heldFor(8) >= 0x96` arms after 150 ms, nine frames at
                     * 60. The port held for 150 FRAMES, 2.5 s, which no player
                     * reached: "the FX buttons can be held to cycle in the
                     * original" (the cabinet, 2026-09-05). */
                    if (*h > EZ2_WHEEL_HOLD_ARM && ((*h - EZ2_WHEEL_HOLD_ARM) % period) == 0 &&
                        nev < (int)(sizeof ev / sizeof ev[0])) {
                        memset(&ev[nev], 0, sizeof ev[nev]);
                        ev[nev].channel = ch;
                        ev[nev].down = 1;
                        nev++;
                    }
                } else {
                    *h = 0;
                }
            }
        }

        /* EACH PLAYER'S OWN OPTION LAYER, taken before anything else looks at
         * the events - while one is open, its player's bank belongs to it.
         *
         * The layer FX1 opens is the ORIGINAL's, one for the cabinet: what it
         * steps is for both sides. ONLY WITH TWO SEATED (the owner,
         * 2026-10-01): an empty side has no options to set, and a lone player
         * has the effector row. A KEY3 without START is a white key, which
         * picks the song from either bank (update2 @0x446540's
         * `confirm_p2:`). */
        {
            int what = select_own_keys(st, mode_name, ev, nev, own_held,
                                       phase == 0 && !picked, frames);
            EzSound *v = what & SELECT_OWN_SKIN ? snd_skin
                       : what & SELECT_OWN_STEP ? snd_effsnd
                       : what & SELECT_OWN_TAB  ? snd_efftab : 0;

            if (v) {
                ezSoundStop(v);
                ezSoundPlay(v, 0);
            }
        }

        /* 2P'S DIFFICULTY, on their own black keys, and on their turntable
         * where the page has it step the column. The option layer keeps its
         * keys: with it up they step the panel skin for both. */
        if (select_two_tiers(mode_name) && !picked && st->opt_page == 0)
            for (i = 0; i < nev; i++) {
                const int ch = ev[i].channel;
                const int dir = ch == EZ_IN_P2_KEY2 ? -1 : ch == EZ_IN_P2_KEY4 ? 1
                              : phase != 1 ? 0
                              : ch == EZ_IN_P2_SCRATCH_DOWN ? -1
                              : ch == EZ_IN_P2_SCRATCH_UP ? 1 : 0;
                EzSound *v;

                if (!dir)
                    continue;
                if (ev[i].down) {
                    v = select_tier2_move(st, dir) ? snd_level : snd_nolevel;
                    if (v) {
                        ezSoundStop(v);
                        ezSoundPlay(v, 0);
                    }
                }
                ev[i].down = 0;
            }

        /* AND THE REST OF 2P'S BANK IS 1P'S, now that 2P's own panel has
         * taken what belongs to it. The wheel, the difficulty tier and the
         * confirm all answer to either side once both seats are taken, and
         * for a lone player in the wide modes - see menu_channel (core.c)
         * for the original's own per-bank blocks. */
        for (i = 0; i < nev; i++)
            ev[i].channel = menu_channel(ev[i].channel,
                                         g_p2_join || menu_wide(mode_name));

        {
            int up_edge = 0, down_edge = 0, moved;

            /* SCRATCH_UP IS FORWARD - the wheel's "down", +1. Every keys
             * handler (inputRubyMix @0x43b8d0, input5KeyMix @0x43ff00)
             * steps f84 += 1 on `accum > thr || getState(0x0f) ||
             * getState(0x1e)`, and m444ae0 @0x444ae0 raises the tier on
             * `accum > 10 || 0xd || 0x0f`; slot 0x0f is EZ_IN_SCRATCH_UP,
             * which the positive accumulator also emits (core.c). The port
             * read it as -1 on both. Measured against the original
             * (tools/oracle cv27k, five +1 spins on the CV2 wheel): the
             * original's eyecatch was o2ghost, key 6; the port's 11ambit,
             * key 95. Mode select, radio and ranking already agreed with
             * their originals. */
            for (i = 0; i < nev; i++) {
                if (ev[i].channel == EZ_IN_SCRATCH_DOWN && ev[i].down)
                    up_edge = 1;
                else if (ev[i].channel == EZ_IN_SCRATCH_UP && ev[i].down)
                    down_edge = 1;
            }

            /* The wheel: edges step at once, a held key does not repeat
             * (slots 0x1e / 0x1d are never driven), and the scroll chases at the stepped velocity
             * (ez2/selectwheel.[ch] - inputRubyMix @0x43b8d0 / update2
             * @0x446540). The port's list wraps with it, as the game's does.
             * In the DIFFICULTY phase the wheel freezes and the scratch
             * moves the tier instead - m444ae0's own wheel-past-+-10 does
             * the same; the edges stand in for its accumulator here. */
            if (phase == 1) {
                phase_age++;
                st->rank_on = 1;          /* m444ae0: g_1b2eb74 = 1 every tick */
                /* m444ae0 runs its DOWN block and then its UP block, so
                 * both in one tick come back to where they started. */
                if (up_edge && down_edge)
                    up_edge = down_edge = 0;
                /* NOT AFTER THE CONFIRM. The original leaves state 5 at the
                 * decide and its steppers return at once; the port kept
                 * stepping the tier on the blue keys and the wheel through
                 * the fade to the game (the owner, 2026-09-05). The chart
                 * was copied at the pick, so only the display moved. */
                if ((up_edge || down_edge) && !picked) {
                    /* m444ae0's turntable arms: accum BELOW -10 (or 0xb /
                       0x10) is the DOWN block, cur - 1; above +10 (or 0xd /
                       0x0f, SCRATCH_UP) the UP block, cur + 1 - NM toward
                       EX. down_edge carries SCRATCH_UP here, as it does for
                       the wheel. The ladder is the game's own
                       (ez2_select_tier_step), and over a gap. */
                    int moved_tier = select_tier_move(st, up_edge ? -1 : 1);

                    /* m444ae0 sounds EITHER WAY - LevelChange when the
                       column moved, NoLevelChange when it was already at
                       the end. The port used to play the move sound on
                       the one and nothing on the other. */
                    if (moved_tier >= 0) {
                        EzSound *v = moved_tier ? snd_level : snd_nolevel;

                        if (!moved_tier)
                            menu_scene_event(msc, EZS_HIT_TIER_REFUSED);

                        if (v) {
                            ezSoundStop(v);
                            ezSoundPlay(v, 0);
                        }
                    }
                }
                up_edge = down_edge = 0;
                moved = 0;
                /* m444ae0 @0x444ae0 bumps the preview dwell and pumps the
                 * preview itself, so a song picked before its preview
                 * started still gets it on the difficulty page. */
                ez2_select_wheel_dwell(&wheel);
            } else if (st->opt_page >= 1 && !cv2m) {
                /* THE PANEL IS UP: the keys handlers' `if (f_20c6bc == 0)`
                 * holds the wheel still (CV2's has no such gate). The
                 * turntable used to scroll the list, cut the preview and
                 * play the move sound under the panel. */
                ez2_select_wheel_gated(&wheel);
                moved = 0;
            } else {
                /* NOTHING HOLD-REPEATS. The handlers' repeat counters read
                 * slots 0x1e / 0x1d, which nothing drives (decomp 87b08bd),
                 * so a platter steps on its edge and on accumulator
                 * crossings alone - measured (tools/oracle ttprobe): a
                 * 40-unit spin stepped 4 times on the original, 12 on the
                 * port when it repeated - and a held key steps once. Keys
                 * and the virtual turntable kept a repeat until 2026-10-01. */
                moved = ez2_select_wheel_step(&wheel, up_edge, down_edge, 0);
            }
            /* And m4458d0 @0x4458d0's increment on the same tick: update2
             * calls it after the handler in state 4, and it returns at
             * once while the panel is up - two a tick with it shut. */
            if (phase != 1 && st->opt_page == 0)
                ez2_select_wheel_dwell(&wheel);
            ez2_select_wheel_chase(&wheel);
            ease_cat_strip(st);
            if (phase == 0 && !picked && select_tabs_tick(st, db, full, mode_name, 0)) {
                ez2_select_wheel_init(&wheel, db->count, st->cursor);
                ez2_select_wheel_page(&wheel);
                tab_trace(st, db);
                moved = 0;
                prev_ask = -1;
                ahead_preview_drop();
                if (prev) {
                    ezSoundStop(prev);
                    ezSoundFree(prev);
                    prev = 0;
                    prev_for = -1;
                }
            }
            if (moved != 0 && !picked) {
                st->cursor = wheel.cursor;
                prev_ask = -1;
                ahead_preview_drop();
                if (prev) {       /* a step silences the preview at once */
                    ezSoundStop(prev);
                    ezSoundFree(prev);
                    prev = 0;
                    prev_for = -1;
                }
                if (snd_move) {
                    ezSoundStop(snd_move);
                    ezSoundPlay(snd_move, 0);
                }
            }
        }

        for (i = 0; i < nev; i++) {
            if (!ev[i].down || picked)   /* nothing after the confirm: the tier and the wheel are frozen through the fade */
                continue;
            /* CV2'S EFFECTOR ROW IS ITS OPTIONS, and it has no layer to open
             * first. inputCV2Mix @0x441fa0 steps one counter per button -
             * reverse, the speed dial, the note skin, the BP readout - and
             * the readout at the bottom right shows all four; the keys
             * modes' FX1 opens a panel and FX2/FX3 page the genre strip
             * instead, which is why this is its own arm and not a case in
             * the switch below. Handled before it so neither can reach the
             * other's. */
            if (cv2m && phase != 1 &&
                ev[i].channel >= EZ_IN_EFFECT1 &&
                ev[i].channel <= EZ_IN_EFFECT4) {
                const ez2_song_entry *e =
                    (st->cursor >= 0 && st->cursor < db->count)
                        ? &db->entries[st->cursor] : 0;
                char stem[160];

                stem[0] = 0;
                if (e) {
                    snprintf(stem, sizeof stem, "%s",
                             e->name[0] ? e->name : e->key);
                    strip_variant(stem);
                }
                cv2_fx_press(st, ev[i].channel - EZ_IN_EFFECT1,
                             e ? e->kind : -1, stem);
                if (snd_effsnd) {
                    ezSoundStop(snd_effsnd);
                    ezSoundPlay(snd_effsnd, 0);
                }
                continue;
            }
            switch (ev[i].channel) {
            /* THE WHITE KEYS RUN THE FLOW, and they are cab 0x0a / 0x0c /
             * 0x0e - B1, B3, B5. On the wheel inputRubyMix @0x43b8d0 opens
             * the difficulty page on any of the three (f_bfdb4 = 5), gated
             * on FX1 and both starts being up; IN that page m444ae0
             * @0x444ae0's header names the same three as the CONFIRM,
             * "after 30 ticks with the m_sndMove2 voice". One set of keys,
             * two meanings, picked by the phase - which is why the port's
             * START-to-enter had to go. */
            case EZ_IN_KEY1: case EZ_IN_KEY3: case EZ_IN_KEY5: {
                int k;

                if (picked)
                    break;
                /* WITH THE PANEL UP THE WHITE KEYS CONFIRM THE OPTIONS, not
                 * the song: update2's `confirm:` block closes on
                 * getState(0xa|0xc|0xe), clearing f_20c6bc and g_37dced4 and
                 * sounding EffectTab - and inputRubyMix's difficulty-open is
                 * gated `f_20c6bc == 0`, so the two can never both fire. */
                if (st->opt_page >= 1) {
                    st->opt_page = 0;
                    if (snd_efftab) {
                        ezSoundStop(snd_efftab);
                        ezSoundPlay(snd_efftab, 0);
                    }
                    break;
                }
                if (phase == 0) {
                    /* CV2MIX HAS NO SECOND TAB. Its table does not use tiers
                     * at all - it names by `<song>-<variant>` and ships ONE
                     * chart per entry (ez2/songdb.h records the sweep: all 99
                     * resolve that way and the tier walk finds none of them) -
                     * so there is nothing for a difficulty page to offer and
                     * the confirm goes straight to the game. */
                    if (cv2m && st->chart_count > 0) {
                        *out = st->charts[0];
                        picked = 1;
                        fade_leave(&fd, frames);
                        if (snd_decide)
                            ezSoundPlay(snd_decide, 0);
                        break;
                    }
                    /* inputRubyMix @0x43ff00 opens the page only with FX1
                     * and both STARTs up (songselectinput.cpp:229-232). */
                    if (ezInputDown(EZ_IN_EFFECT1) || ezInputDown(EZ_IN_START) ||
                        ezInputDown(EZ_IN_P2_START))
                        break;
                    if (straight) {
                        /* the wheel's tier, played: the page's own confirm
                           without the page (or its 30-tick gate) */
                        for (k = 0; k < st->chart_count; k++)
                            if (st->charts[k].tier == st->tier_chart) {
                                *out = st->charts[k];
                                picked = 1;
                                fade_leave(&fd, frames);
                                if (snd_decide) {
                                    ezSoundStop(snd_decide);
                                    ezSoundPlay(snd_decide, 0);
                                }
                                break;
                            }
                        break;
                    }
                    if (st->chart_count > 0) {
                        phase = 1;
                        phase_age = 0;
                        /* inputRubyMix sounds m_sndMove2 - DECIDE - beside
                           `f_bfdb4 = 5`, not the move voice. Same sample the
                           confirm uses, which is why the page opens and
                           closes on the one sound. */
                        if (snd_decide) {
                            ezSoundStop(snd_decide);
                            ezSoundPlay(snd_decide, 0);
                        }
                    }
                    break;
                }
                if (phase_age < 30)
                    break;
                for (k = 0; k < st->chart_count; k++)
                    if (st->charts[k].tier == st->tier_chart) {
                        *out = st->charts[k];
                        picked = 1;
                        fade_leave(&fd, frames);
                        if (snd_decide)
                            ezSoundPlay(snd_decide, 0);
                        break;
                    }
                break;
            }
            /* THE BLACK KEYS STEP THE DIFFICULTY COLUMN - ON THE WHEEL TOO.
             * m444ae0 @0x444ae0 is the state-5 stepper and returns at once
             * unless `f_bfdb4 == 5`, which is what the port read; but
             * update2 @0x446540's state-4 arm calls its REDUCED TWIN
             * m4458d0 @0x4458d0 right after the mode's own input handler,
             * for every mode but the radio four (src/songselectupdate2.cpp:
             * `if (g_modeIndex != 6 && ... != 9) m4458d0(1);`). That twin is
             * "the same difficulty-column walk with only the two step keys
             * per side (no wheel, no back-out, no confirm)" - so on the
             * cabinet the difficulty IS chosen while browsing, and only the
             * turntable stops working for it there, because the turntable is
             * scrolling songs.
             *
             * AND THE DIRECTION IS THE OTHER WAY ROUND. Both steppers read
             * key 0x0b as the DOWN block (`cur = cur - 1`) and key 0x0d as
             * the UP block (`cur = cur + 1`), and the cabinet's P1 bank is
             * 0x0a..0x0e = B1..B5 - so 0x0b is B2 and 0x0d is B4. B2 moves
             * left toward NM, B4 right toward EX. The port had them swapped.
             *
             * Both are gated on the option layer being closed (`f_20c6bc ==
             * 0`, the first test in each function). The ladder is the
             * game's (select_tier_move): it stops BELOW a gap, so it does
             * not always land on the next column that has a chart. */
            case EZ_IN_KEY2: case EZ_IN_KEY4: {
                int k;

                if (st->opt_page >= 1) {
                    /* WITH THE LAYER UP the black keys step the panel skin:
                     * update2 @0x446540:218-330 - key 0xb `g_37dcf1c -= 1`
                     * and 0xd `+= 1`, bounded 0..f_c09e0-1 (no wrap),
                     * SkinChange when it moved and the style panel replays
                     * (SCREEN-AUDIT.md 3.4). */
                    int n = ez2_mode_style_count(ez2_mode_from_name(mode_name));
                    int nv = g_mix_style + (ev[i].channel == EZ_IN_KEY2 ? -1 : 1);

                    if (n > 0 && nv >= 0 && nv < n && nv != g_mix_style) {
                        g_mix_style = nv;
                        g_mix_style2 = -1;       /* both sides' */
                        st->stylepanel_at = frames;
                        if (snd_skin) {
                            ezSoundStop(snd_skin);
                            ezSoundPlay(snd_skin, 0);
                        }
                    }
                    break;
                }
                k = select_tier_move(st, ev[i].channel == EZ_IN_KEY2 ? -1 : 1);
                if (k < 0)
                    break;
                {
                    EzSound *v = k ? snd_level : snd_nolevel;

                    if (!k)
                        menu_scene_event(msc, EZS_HIT_TIER_REFUSED);

                    if (v) {
                        ezSoundStop(v);
                        ezSoundPlay(v, 0);
                    }
                }
                break;
            }
            case EZ_IN_EFFECT1:
                if (phase == 1)
                    break;
                /* NOT WITH A PEDAL DOWN: every FX1 arm of update2 @0x446540
                 * tests getState(0x11) and (0x19) for neither pressed nor
                 * held - a pedal held makes the buttons a code entry
                 * (@0x446440), never the layer. */
                if (ezInputDown(EZ_IN_PEDAL) || ezInputDown(EZ_IN_P2_PEDAL))
                    break;
                /* THE OPTION LAYER. update2 @0x446540 toggles f_20c6bc on
                 * cab input 6 - FX1 - with neither pedal (0x11, 0x19) down,
                 * and that one flag is what re-points FX2/FX3/FX4 from the
                 * category pager to the three player options. Pressing it
                 * again closes the layer. */
                {
                    /* RubyMix has one page and closes at 1; everything else
                       closes at 2. */
                    int last = (ez2_mode_from_name(mode_name) == EZ2_MODE_RUBY)
                                 ? 1 : 2;

                    select_opts_fx1(st, last);
                }
                if (snd_efftab) {
                    ezSoundStop(snd_efftab);
                    ezSoundPlay(snd_efftab, 0);
                }
                break;

            case EZ_IN_EFFECT4:
                if (phase == 1)
                    break;
                /* WITH THE LAYER UP FX4 steps whatever the mode's handler
                 * gives it (ez2/selectopts.h): the BGA display (g_37dced0)
                 * on the keys modes' page two and RubyMix's one page, the
                 * auto assist g_37dcee8 on page one of 7Street, Street,
                 * Club and Space (docs/PORT-DELTAS.md, song-select
                 * behaviour 2), ScratchMix's SWITCH g_1b2e7d0 on its page
                 * one (inputScratchMix @0x43ad10). The port draws the BGA
                 * off --bga and plays no switch, so those two are tracked
                 * and drawn and nothing reads them yet. */
                if (st->opt_page >= 1 &&
                    select_opt_press(st, ez2_mode_from_name(mode_name), 4)) {
                    if (snd_effsnd) {
                        ezSoundStop(snd_effsnd);
                        ezSoundPlay(snd_effsnd, 0);
                    }
                    break;
                }
                /* With the layer up on any other page the key reads nothing
                 * (input5KeyMix page 0 has no FX4 arm), and g_1b2eb74 flips
                 * only when `f_20c6bc == 0` (update2:790). */
                if (st->opt_page >= 1)
                    break;
                /* THE RANKING PANEL. With the layer DOWN cab 9 flips
                 * g_1b2eb74 (update2 @0x446540, gated on neither pedal), and
                 * that flag is what the ranking panel's slide and fade run
                 * off - "the ranking-panel ease, phases 4 and 5 only". The
                 * port had this arm empty on the reading that g_1b2eb74 was
                 * a play-field target bar; its one consumer says otherwise.
                 * The table used to be drawn unconditionally, which is why
                 * it was up before anyone pressed anything. */
                st->rank_on = !st->rank_on;
                break;
            case EZ_IN_EFFECT2:
            case EZ_IN_EFFECT3: {
                ez2_mode pm = ez2_mode_from_name(mode_name);
                int v = st->cat;

                if (phase == 1)
                    break;
                /* WITH THE LAYER UP the same two buttons are two of the
                 * three player options: cab 7 steps the note arrangement
                 * (g_37dcecc, 0..10 OFF..SP) and cab 8 the auto assist
                 * (g_37dcee8, 0..3). The order ring differs per mode
                 * (PORT-DELTAS, song-select behaviour 1) -
                 * ez2_order_option_next carries the handlers' hop tables. */
                if (st->opt_page >= 1) {
                    /* THE PAGES CARRY DIFFERENT COUNTERS, and so do the
                     * MODES: input5KeyMix @0x43ff00 steps the arrangement
                     * and the note skin on page one and the fader and the
                     * reverse on page two; RubyMix's flat page has the
                     * auto assist on FX3; ScratchMix's @0x43ad10 has the
                     * fader on FX2 and the arrangement on FX3, and 4D/5D
                     * first on page two. The port used to give ScratchMix
                     * 5KeyMix's. ez2/selectopts.h is the table. */
                    select_opt_press(st, pm,
                                     ev[i].channel == EZ_IN_EFFECT2 ? 2 : 3);
                    if (snd_effsnd) {
                        ezSoundStop(snd_effsnd);
                        ezSoundPlay(snd_effsnd, 0);
                    }
                    break;
                }
                /* THE CATEGORY PAGER - m4445c0 @0x4445c0, keys 7 (up) and
                 * 8 (down) by its own header, gated on neither pedal being
                 * down, with the per-mode skip ranges preserved (RubyMix
                 * and 5KeyMix each lack a run of banks) and the wrap at
                 * 0x2e. The port used to page on KEY6 and the pedal, from a
                 * comment that read "the game pages on its keys 7/8" and
                 * took 7/8 for play keys; src/effectorinput.cpp reads
                 * getState(6..9) as its four buttons, so they are FX2/FX3.
                 * Radio modes and CV2 have no pager. */
                if (pm >= EZ2_MODE_5RADIO && pm <= EZ2_MODE_14RADIO)
                    break;
                if (pm == EZ2_MODE_CV2)
                    break;
                st->cat = ez2_tabs_step(&st->tabs, pm, v, ev[i].channel == EZ_IN_EFFECT3 ? 1 : -1);

                /* The step's aftermath, as the pager has it: reseed the
                 * page, cursor to zero, the move sound, the preview
                 * silenced, every per-entry cache dropped (the indices
                 * changed under them). */
                seed_page(full, mode_name, st->cat, db);
                select_page_new(st, 0);
                tab_trace(st, db);
                ez2_select_wheel_init(&wheel, db->count, 0);
                ez2_select_wheel_page(&wheel);   /* m4445c0: f_20e894 = 0 */
                prev_ask = -1;
                ahead_preview_drop();
                if (prev) {
                    ezSoundStop(prev);
                    ezSoundFree(prev);
                    prev = 0;
                    prev_for = -1;
                }
                if (snd_move) {
                    ezSoundStop(snd_move);
                    ezSoundPlay(snd_move, 0);
                }
                break;
            }
            case EZ_IN_PEDAL:
                /* THE PEDAL CHANGES THE PLAY FIELD'S SKIN, and only while
                 * the option panel is up. update2 @0x446540:
                 *
                 *     getState(0x11) == 2 && getState(6) != 3 &&
                 *     f_20c6bc >= 1
                 *         -> m_bfd40 (SkinChange), g_37dcf1c += 1,
                 *            m_c05a8.reset()
                 *
                 * 0x11 is P1's pedal, and the FX1 test is "not HELD", so the
                 * two do not fight. The count is the mode's own (f_c09e0 in
                 * the ctor - ez2_mode_style_count here) and the style panel
                 * replays its clip on each step, which is what m_c05a8's
                 * reset does. */
                if (phase == 1 || st->opt_page == 0)
                    break;
                /* EZ2CATCH'S PEDAL IS THE BGA, not the field: update2's
                 * catch arm steps g_37dced0 through 0..2 (BGA on, black,
                 * BGA off - the three STYLE_EZ2CATCH plates the style
                 * panel shows) and never touches g_37dcf1c. Its field is
                 * the catcher and skin on the option panel. */
                if (ez2_mode_from_name(mode_name) == EZ2_MODE_CATCH) {
                    st->opt_bga = (st->opt_bga + 1) % 3;
                    if (st->opt_bga == 1)
                        g_catch_overlay = 1;
                    st->stylepanel_at = frames;
                } else {
                    int n = ez2_mode_style_count(ez2_mode_from_name(mode_name));

                    if (n > 0)
                        g_mix_style = (g_mix_style + 1) % n;
                    g_mix_style2 = -1;            /* both sides' */
                    st->stylepanel_at = frames;   /* the chart restarts */
                }
                if (snd_skin) {
                    ezSoundStop(snd_skin);
                    ezSoundPlay(snd_skin, 0);
                }
                break;
            /* NO JOINING HERE. The song select never seats a player: every
             * seat in the tree is taken at the TITLE (m44e680 @0x44e680,
             * src/titleseat.cpp) or at the MODE select (m44b290 and its
             * callers in src/modeselect*.cpp), and grepping the song
             * select's own sources for addPlayer / addToListA / consume
             * finds nothing at all. Its handlers read start only as a GATE -
             * inputRubyMix @0x43b8d0 refuses the difficulty-open while
             * `getState(4)` or `getState(5)` is down.
             *
             * The port let P2 toggle in here freely, so a game begun with
             * one player could grow a second one at the song wheel. Both
             * starts fall through to the back-out below, which is what
             * m444ae0's "Key 4 (P1) / key 5 (P2) backs out to state 4"
             * gives them. */
            case EZ_IN_TEST:
                /* update2 @0x446540:459: TEST leaves with code 2, the
                 * runner runs the test screen and returns to the title
                 * (SCREEN-AUDIT.md 8.10). */
                visit_test_menu(root, 0, 0, 0);
                picked = 0;
                frame_limit = frames;   /* the frame-limit exit, next frame */
                break;
            case EZ_IN_P2_START:
            case EZ_IN_START:
                /* BACK OUT, and nothing else - for EITHER side, which is
                 * why P2's start falls in here. m444ae0: "Key 4 (P1) / key 5
                 * (P2) backs out to state 4". On the wheel START is only a
                 * GATE in the original - inputRubyMix refuses the
                 * difficulty-open while it is down - so it opens nothing. */
                /* ONLY WHILE THE CLOCK HAS TIME ON IT: m444ae0 backs out
                 * `if (f_bfd48 != 0)`, and the timeout that forced this
                 * page zeroed it. The port backed out anyway, and the
                 * zeroed clock put it straight back on the page the next
                 * frame - DECIDE again, the 30-tick gate reset. */
                if (phase == 1 && !picked && secs != 0) {
                    phase = 0;
                    /* m444ae0's back-out: g_1b2eb74 = 0. A wide page has
                     * room for the ranking and shows it from the start. */
                    st->rank_on = select_wide(mode_name).on;
                }
                break;
            default:
                break;
            }
        }
        frame_pace();
    }
    lights_off();
    judge_code_free(&jcode);
    menu_scene_close(msc);
    ez2_bga_clip_free(bgclip);
    ez2_bga_clip_free(layout);
    if (prev) { ezSoundStop(prev); ezSoundFree(prev); }
    if (bgm)  { ezSoundStop(bgm);  ezSoundFree(bgm);  }
    if (snd_move)   { ezSoundStop(snd_move);   ezSoundFree(snd_move); }
    if (snd_decide) { ezSoundStop(snd_decide); ezSoundFree(snd_decide); }
    return 0;
}

/* ez2play/core.c - the helpers every screen shares: config, layout, fades, the credit plate, the frame pacer, screenshots.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 */
#include "ez2play.h"


/* ---- the canvas ----------------------------------------------------------
 * `Wide` in the operator .ini, or --wide. Zero is the default and makes every
 * anchor the identity, so the 4:3 output is unchanged by construction. */
ez2_layout g_layout = { SCREEN_W, SCREEN_H, SCREEN_W, SCREEN_H, 0,
                               EZ2_BGA_COVER };
/* Which edge the loaded play field belongs to, from its own .pvi extent. */
int        g_field_anchor = EZ2_ANCHOR_CENTER;
/* WHAT THE SCREENS THAT ARE NOT THE PLAY FIELD DO WITH A WIDER CANVAS.
 *
 * `g_ui_anchor` is the base every draw gets; `g_bg_anchor` is what the
 * BACKGROUND LAYER of a screen gets - its movie and its backdrop clip, the
 * two things drawn before any of the screen's own furniture.
 *
 *   --ui-mode bg      (default)  background COVERs, the UI stays put
 *   --ui-mode center             nothing scales; the 640 design is pillarboxed
 *   --ui-mode cover              the whole composition scales, UI included
 *
 * `bg` is the default because covering the WHOLE composition eats the rows
 * these screens keep their furniture in - the song wheel's header and its
 * entire button-hint bar, the result's TOP FIVE, the name entry's own prompt
 * (measured in ../WIDESCREEN.md 6f). The backdrop has no such furniture, so
 * it is the one layer that can take the extra width. */
int        g_ui_anchor = EZ2_ANCHOR_CENTER;
int        g_bg_anchor = EZ2_ANCHOR_COVER;

/* THE PORT'S OWN SETTINGS - ~/.config/ez2port/settings.ini, never the game's
 * EZ2AC.ini (see ../ez2/portcfg.h for why). Loaded at startup, edited on the
 * test menu's PORT SETTINGS page, and overridden by any flag that names the
 * same thing.
 *
 * TWO COPIES, because a flag overrides the file FOR ONE RUN (--help's own
 * words): g_cfg is what is in force this run, flags included; g_cfg_saved is
 * what the file says, and it is the one the settings page writes back.
 * Without the split, stepping any row while a flag was given would persist
 * every flag - a one-off `--fullscreen` becoming permanent. */
ez2_portcfg g_cfg;
ez2_portcfg g_cfg_saved;

static int g_attracting;

void ezp_volume_apply(void)
{
    int v = g_cfg.volume;

    if (g_attracting)
        v = v * g_cfg.attract_volume / 100;
    ezAudioMasterVolume(v);
}

void ezp_attract(int on)
{
    if (g_attracting == (on != 0))
        return;
    g_attracting = on != 0;
    ezp_volume_apply();
    if (g_cfg.attract_volume != 100)
        printf("audio: %s - volume %d%%\n",
               on ? "attracting" : "a START was taken",
               on ? g_cfg.volume * g_cfg.attract_volume / 100 : g_cfg.volume);
}

int ezp_loud_ini(char *out, size_t n)
{
    const char *root = ez2_usersongs_root();

    out[0] = 0;
    if (root && root[0])
        snprintf(out, n, "%s/loudness.ini", root);
    else if (ez2_cfgdir())
        snprintf(out, n, "%s/songs/loudness.ini", ez2_cfgdir());
    return out[0] != 0;
}

double ezp_loud_trim(int preview, const char *key)
{
    ez2_loud_policy p;
    char path[1100], song[EZ2_LOUD_KEY];
    const char *slash;
    size_t n;
    int imported;

    if (g_cfg.loudness == EZ2_LOUD_OFF || !key || !ezp_loud_ini(path, sizeof path))
        return 0.0;
    if (!ez2_loud_lib_sync(path))
        return 0.0;
    /* a user package is the song's key folder under the songs root - the
     * one that stands in for a shipped song of that key */
    slash = strchr(key, '/');
    n = slash ? (size_t)(slash - key) : strlen(key);
    if (n >= sizeof song)
        return 0.0;
    memcpy(song, key, n);
    song[n] = 0;
    imported = ez2_usersongs_dir(song, path, sizeof path);
    p.mode = g_cfg.loudness;
    p.target_game = g_cfg.loudness_target_game;
    p.target = g_cfg.loudness_target;
    p.max_boost = g_cfg.loudness_max_boost;
    return ez2_loud_trim_db(&p, preview, key, imported);
}
char        g_cfg_path[1024];

/* Push the layout half of the settings at the platform. Called at startup and
 * again whenever the settings page changes one, so a toggle is visible
 * immediately rather than at the next launch. */
void layout_apply(void)
{
    ez2_layout_from_wide(g_cfg.wide, g_cfg.bga_mode, &g_layout);
    switch (g_cfg.ui_mode) {
    case EZ2_UI_COVER:
        g_ui_anchor = EZ2_ANCHOR_COVER;
        g_bg_anchor = EZ2_ANCHOR_COVER;
        break;
    case EZ2_UI_CENTER:
        g_ui_anchor = EZ2_ANCHOR_CENTER;
        g_bg_anchor = EZ2_ANCHOR_CENTER;
        break;
    default:
        g_ui_anchor = EZ2_ANCHOR_CENTER;
        g_bg_anchor = EZ2_ANCHOR_COVER;
        break;
    }
    ezSetCanvas(g_layout.canvas_w, g_layout.canvas_h);
    ezSetBaseAnchor(g_ui_anchor);
    /* The mode first, then the size: SDL drops a size request made while the
     * window is fullscreen ("this request has no effect", SDL_video.h), so
     * the size has to go in AFTER leaving fullscreen or the window comes
     * back at whatever it measured before. While fullscreen stays on the
     * size request is dropped either way and the letterbox absorbs the
     * difference. Both are no-ops before there is a window, which is why
     * this can run before ezPlatformInit as well as after. */
    ezSetFullscreen(g_cfg.fullscreen);
    ezSetWindowSize(g_layout.window_w, g_layout.window_h);
}

/* A backdrop that has to reach the canvas edges rather than design space's:
 * every full-screen fill and every fade. Under EZ_ANCHOR_CANVAS a zero size
 * means the whole canvas, which is exactly what these want. */
void fill_screen(unsigned int argb)
{
    ezPushAnchor(EZ_ANCHOR_CANVAS);
    ezFillRect(0, 0, 0, 0, argb);
    ezPopAnchor();
}

/* Player 2's join, armed on the select screen with P2 Start and consumed per
 * stage by the arcade loop. It survives across rounds - a joined session
 * stays joined - and the field itself decides whether it means anything: a
 * chart with nothing in P2's key bank plays one book regardless. */
int g_p2_join;
/* THE SEAT: which START opened the credit. 1 is a one-player game on the
 * 2P side - the input module swaps the banks for the credit (ezInputSeat),
 * the play field loads the mirrored STYLE_<mode>1_1.pvi, the lights take
 * the right-hand panel. The original seats the director on the side whose
 * START it saw; the port played every credit on 1P's (title.c's comment,
 * before 2026-09-05). */
int g_seat;

/* BOTH SEATS TAKEN MEANS BOTH PANELS DRIVE THE MENUS, which is the shape
 * every menu block in the original has:
 *
 *     (a quoted block of the reconstruction is left out of this copy)
 *
 * - one block per bank, each acting when the lone seated player is on that
 * side OR when two are seated. ModeSelectDirector::update2 @0x44c860 writes
 * the wheel's four step blocks that way (the shared cursor f18 moves from
 * either turntable) and gates its diff-style pick on findListA(0) /
 * findListA(1); SongSelectDirector::input5KeyMix @0x43ff00 steps the song
 * wheel the same way (2P's turntable is 0x17/0x18); and update2 @0x446540's
 * confirm falls from `confirm:` into `confirm_p2:` when findListA(1), so 2P's
 * white keys 0x12/0x14/0x16 pick the song exactly as 1P's 0xa/0xc/0xe do.
 *
 * The port reaches this with an alias rather than a second copy of every
 * block: with two seats taken, 2P's five keys and turntable stand in for 1P's
 * wherever a menu reads them. A lone player on the 2P side is already served
 * by the seat swap (ezInputSeat), so this is only ever the both-seated case.
 *
 * AND A LONE PLAYER HAS BOTH PANELS IN THE FOUR WIDE MODES. ClubMix,
 * SpaceMix, 10RadioMix and 14RadioMix (menu_wide) are played across the whole
 * cabinet, and their handlers read both banks with no seat test: the wheel and
 * the confirm (inputClubMix @0x440af0, inputSpaceMix @0x441540, inputRadioMix's
 * two wide siblings), the difficulty page (m444ae0's second half), the panel
 * skin's keys and pedals (update2 @0x446540) and the name entry (m45aaf0
 * @0x45aaf0). `both` says which case this is.
 *
 * The pedal steps the panel skin from either side. NOT START: on the mode
 * select it is the join, and everywhere else each screen reads both. */
int menu_wide(const char *mode_name)
{
    int mi = mode_name ? game_mode_index(mode_name) : -1;

    return mi == 4 || mi == 5 || mi == 8 || mi == 9;
}

int menu_channel(int ch, int both)
{
    if (!both)
        return ch;
    switch (ch) {
    case EZ_IN_P2_KEY1: return EZ_IN_KEY1;
    case EZ_IN_P2_KEY2: return EZ_IN_KEY2;
    case EZ_IN_P2_KEY3: return EZ_IN_KEY3;
    case EZ_IN_P2_KEY4: return EZ_IN_KEY4;
    case EZ_IN_P2_KEY5: return EZ_IN_KEY5;
    case EZ_IN_P2_SCRATCH_UP:   return EZ_IN_SCRATCH_UP;
    case EZ_IN_P2_SCRATCH_DOWN: return EZ_IN_SCRATCH_DOWN;
    case EZ_IN_P2_PEDAL:        return EZ_IN_PEDAL;
    default: return ch;
    }
}
/* THE CREDIT COUNTER - Obj40C180's have/need, see ez2/credit.h. Free play
 * is need == 0, not "no counter": the title's START arm still reads it. */
ez2_credit g_credit;
/* "GameVersion" from system\title\common\version.ini (KEngineApp::
 * loadProfiles @0x401240) - the number the title's and the result's ver.str
 * spell out; 0 when the file will not load, the original's own fallback. */
int g_game_version;
/* "AdvSound" from EZ2AC.ini (readSettings @0x415a40, src/settings.cpp:78):
 * with it at 1 the title's attract song plays unconditionally; otherwise
 * only while coins are in (TitleDirector ctor @0x44e9b0 / update2
 * @0x44f4d0). The shipped value is not known; 1 is the fallback. */
int g_adv_sound = 1;

int title_sings(void)
{
    return g_adv_sound == 1 || g_credit.have != 0;
}
void credit_plate_free(void);
int run_test_menu(const char *root, const char *exe,
                         const ez2_keyconf *kc, int frame_limit,
                         const char *shot);
int run_eyecatch(const char *root, const char *mode_name,
                        const char *channel, int stage_no,
                        int frame_limit, const char *shot);
void draw_texture(EzTexture *t, float x, float y, float w, float h,
                         unsigned int color);

/* ---- THE CABINET'S LAMPS ------------------------------------------------
 *
 * The model, the bindings and the hardware live in scene/lights.h; this is the
 * glue a screen needs. `shape` is which of the original's lamp routines that
 * screen runs (blinkAlternateLamps @0x44b330 on the title and mode select,
 * SongSelectDirector::update2 @0x446540's own blink on the select screen, the
 * routed key lamps and BattleMode's pulse in game).
 *
 * THE MODE INDEX decides which lamps a player's row has - setPlayerLamps
 * @0x41bd20 gives 5KeyMix no turntable lamp and 7StreetMix two extra - and the
 * four both-bank modes are the same four the select screen's blink tests by
 * name: ClubMix, SpaceMix, 10RadioMix, 14RadioMix, which are indices 4, 5, 8
 * and 9 of the table setModeName @0x414e50 searches.
 *
 * A START lamp invites an EMPTY seat once the machine holds coins-per-credit -
 * updateStartLamps @0x44b2c0 compares Obj40C180's `have` against its `need`,
 * which is g_credit's `enough`; at need == 0 (free play) it is always on.
 *
 * Player one is always in the game; side two is g_p2_join, which the mode
 * select sets when the second START is pressed. Those are the two findListA
 * answers the original asks. */
/* THE TITLE'S SEATS. Past the title player one is always in the game, but
 * on the title nobody is until a START takes a seat (findListA answers the
 * title's own list), so both START lamps invite while credit is in - the
 * port lit only 2P's, "P1 start never lights in attract" (the cabinet,
 * 2026-10-03). The title hands its seats over each frame; -1 = not set. */
static int g_title_seats = -1;

void lights_title_seats(int p1, int p2)
{
    g_title_seats = (p1 ? 1 : 0) | (p2 ? 2 : 0);
}

void lights_frame(int shape, const char *mode_name)
{
    int mi = mode_name ? game_mode_index(mode_name) : -1;
    /* WHETHER THIS ITERATION IS A 60 Hz TICK. The lamp shapes are the
     * cabinet's own frame counters (fifteen of thirty, forty of sixty), and
     * the play loop is not paced - it runs thousands of iterations a second,
     * which would turn a one-second blink into a flicker. The paced screens
     * call this at ~60 anyway, so the gate is harmless there and correct
     * here. */
    static unsigned int last_tick;
    unsigned int nowms = ezTimeMs();
    int tick = 0;

    if (nowms - last_tick >= 1000u / 60u) {
        last_tick = nowms;
        tick = 1;
    }

    ez2_lights_screen(shape);
    ez2_lights_mode(mi, menu_wide(mode_name));
    if (shape == EZ2_LIGHTS_TITLE && g_title_seats >= 0)
        ez2_lights_players(g_title_seats & 1, (g_title_seats >> 1) & 1);
    else if (!strcmp(g_screen, "demo"))
        ez2_lights_players(1, 1);       /* nobody's, and both sides play */
    else
        ez2_lights_players(g_seat ? g_p2_join : 1, g_seat ? 1 : g_p2_join);
    ez2_lights_credit(ez2_credit_enough(&g_credit));
    ez2_lights_frame(tick);
}

/* setFlags(0) - what every screen's teardown does in the original
 * (src/directors.cpp and src/maingame.cpp, four sites each). Called on the way
 * into a screen as well as out of one, so a screen with no lamp shape of its
 * own - the result, the ranking, name entry - is dark rather than holding
 * whatever the last frame of the previous screen left lit. On the way out it is
 * the first thing done: nothing writes a lamp while the next screen loads, and
 * the keys held as the last one ended stayed lit for all of it (the cabinet,
 * 2026-12-30). */
void lights_off(void)
{
    ez2_lights_screen(EZ2_LIGHTS_DARK);
    ez2_lights_frame(1);
}

/* WHICH SCREEN THE SHOT IS FOR. `--shot-skip N` counts opportunities, which
 * means the number moves whenever a screen gains or loses one; `--screen NAME`
 * names the screen instead and does not. Each run_* sets g_screen at its top
 * and take_shot only fires on a match. Names are the run_* suffix: title,
 * mode, select, result, ranking, name, channel, course, clip, test. */
const char *g_screen_want;
int g_shot_exit;
const char *g_shot_draws;
const char *g_screen;
/* EZ2_TRACE_SCREENS=1 prints every screen as it is entered - the cheap way
 * to see a session's real order (which is how the doubled transition after
 * a result was found, 2026-09-03). */
/* The bmson importer usersongs.c calls for a folder that has charts and no
 * song.ini (bmson.h), with whatever decoders this build has. */
const char *g_import_root;
char g_exe_dir[1024];          /* the executable's folder, from argv[0] */
/* THE GAME'S OWN EXECUTABLE, once main.c has settled which one (--exe, or
 * find_game_exe's probe of the root). A screen that needs a table the
 * repository must not carry (ez2/keytable.h's rule) reads it from here at
 * run time; null when no executable was found, and every such read then
 * simply does not happen. */
const char *g_game_exe;

static void import_log(const char *line, void *user)
{
    (void)user;
    printf("import: %s\n", line);
}

/* THE CONVERSION SCREEN. A bmson folder converts on the way into the song
 * select - a thousand samples through the decoder - and the player saw a
 * frozen picture for as long as it took (the owner, at the cabinet,
 * 2026-09-05: "a loading text explaining which song is being converted and
 * how many are left"). Drawn once per folder from the importer's progress
 * hook, with the port's own face; the frame is presented and left there
 * while the folder converts, then the next replaces it. Only armed once
 * the window exists (main, after ezPlatformInit); --import on the command
 * line prints and draws nothing. */
static void text_plate_draw(const char *font, const char *text, float y,
                            float cap, int align, unsigned int color)
{
    enum { W = 640, H = 48 };
    unsigned char *rgb = (unsigned char *)calloc((size_t)W * H * 3, 1);
    unsigned char *rgba = (unsigned char *)malloc((size_t)W * H * 4);
    EzTexture *t;
    int i;

    if (!rgb || !rgba) { free(rgb); free(rgba); return; }
    if (ez2_ttf_render_at(font, text, rgb, W, H, align == 1 ? W / 2 : 24, H - 14, cap, align)) {
        for (i = 0; i < W * H; i++) {
            rgba[i * 4 + 0] = 255;
            rgba[i * 4 + 1] = 255;
            rgba[i * 4 + 2] = 255;
            rgba[i * 4 + 3] = rgb[i * 3];
        }
        t = ezTextureFromPixels(rgba, W, H);
        if (t) {
            draw_texture(t, 0.0f, y, (float)W, (float)H, color);
            ezTextureFree(t);
        }
    }
    free(rgb);
    free(rgba);
}

int g_window_up;               /* set once ezPlatformInit has returned */

void import_progress(const char *folder, int index, int total, void *user)
{
    static char font[1024];
    static int have_font = -1;
    char line[256];
    const char *shot = getenv("EZ2_IMPORT_SHOT");

    (void)user;
    printf("import: converting %d of %d: %s\n", index + 1, total, folder);
    fflush(stdout);
    if (!g_window_up)
        return;                       /* --select / --song: before the window */
    if (have_font < 0)
        have_font = ez2_ttf_find(font, sizeof font) ? 1 : 0;
    ezBeginFrame();
    if (have_font) {
        text_plate_draw(font, "ADDING NEW SONGS", 150.0f, 22.0f, 1, 0xff70e1ff);
        text_plate_draw(font, folder, 215.0f, 20.0f, 1, 0xffffffff);
        snprintf(line, sizeof line, "CONVERTING %d OF %d", index + 1, total);
        text_plate_draw(font, line, 275.0f, 16.0f, 1, 0xffc0c0c0);
        if (total - index - 1 > 0)
            snprintf(line, sizeof line, "%d MORE TO GO", total - index - 1);
        else
            snprintf(line, sizeof line, "LAST ONE");
        text_plate_draw(font, line, 310.0f, 16.0f, 1, 0xffc0c0c0);
    }
    ezEndFrame();
    if (shot && shot[0])
        ezScreenShot(shot);
    ezPresent();
}

int import_bmson(const char *folder, const char *out_root, char *key, size_t n)
{
    ez2_bmson_decoders dec;

    memset(&dec, 0, sizeof dec);
#ifdef EZ2_HAVE_VIDEO
    dec.audio = ez2_audio_decode;
    dec.image = ez2_image_decode_file;
#endif
    return ez2_bmson_import(folder, g_import_root, out_root, 0, &dec, import_log, 0, key, n);
}

/* FAITHFUL MODE - every deliberate departure from the original switched
 * off at once: the build number on the title and result, the native text
 * plates, the HD pack, the port's own readouts on the play field. It is
 * what the screen oracle (tools/oracle) compares under, so a difference it
 * reports is a defect and not a choice. EZ2_FAITHFUL=1 asks for it by
 * hand; a recording run (EZ2_ORACLE_OUT) implies it. */
int ez2_faithful(void)
{
    static int on = -1;
    if (on < 0) {
        const char *f = getenv("EZ2_FAITHFUL");
        on = (f && f[0] && f[0] != '0') || getenv("EZ2_ORACLE_OUT") != 0;
    }
    return on;
}

void trace_screen(void)
{
    static int on = -1;
    if (on < 0)
        on = getenv("EZ2_TRACE_SCREENS") != 0;
    if (on) {
        /* With the wall clock, so a gap between two screens - a load, not
         * a frame the oracle would count - shows as the number it is. */
        static unsigned int t0;
        unsigned int now = ezTimeMs();

        if (!t0)
            t0 = now;
        printf("screen: %s (t=%u ms)\n", g_screen, now - t0);
        for (int c = 0, lit = 0; c <= EZ2_LAMP_CHANNELS; c++) {
            if (c < EZ2_LAMP_CHANNELS)
                lit += ez2_lamps_get(ez2_lights_model(), c) != 0;
            else if (lit)
                printf("lamps: %d left lit by the last screen\n", lit);
        }
        fflush(stdout);
    }
    phones_screen(g_screen);
    ez2_scenetrace_screen(g_screen);  /* the scene tracer (ez2/scenetrace.h) */
    ezOracleScreen(g_screen);     /* the screen oracle keys its frames by this */
    transition_screen();          /* the theme's way between screens */
    ezSoundHold(1);               /* until its first frame shows */
}

void take_shot(const char *shot)
{
    if (!shot || g_shot_taken)
        return;
    if (g_screen_want && (!g_screen || strcmp(g_screen, g_screen_want) != 0))
        return;
    if (g_shot_skip > 0) {
        g_shot_skip--;
        return;
    }
    g_shot_taken = 1;
    printf("screenshot: %s\n", ezScreenShot(shot) ? "written" : "FAILED");
    if (g_shot_draws)
        ezDrawListWrite(g_shot_draws);
    if (g_shot_exit) {
        /* --shot-exit: a headless caller (review.py, the theme editor) has
         * what it came for; the screen may otherwise wait for START */
        fflush(stdout);
        exit(0);
    }
}

/* ---- screen transitions ---------------------------------------------------
 *
 * The game fades whole screens through KGraphics::setFade @0x40b080 - a
 * full-screen rect under ZERO/SRCALPHA, so the frame is MULTIPLIED by
 * level/255: 255 is untouched, 0 is black. Drawn with the seam's own
 * pieces, last, over everything the frame holds. (FADE_IN_FRAMES is in
 * ez2play.h: the way between screens arrives over it too.) */

/* THE FRAME PACER, from Obj401780::run @0x401930 (src/screenrun.cpp:104-121).
 *
 * Every director counts FRAMES - `f95dc == 60` is one second on the mode
 * select, 0x78 frames on the ending, 1599 on the result - and the engine
 * makes a frame a sixtieth of a second in windowed mode by sleeping the
 * REMAINDER of a budget after the frame's own work:
 *
 *     (a quoted block of the reconstruction is left out of this copy)
 *
 * (the walk is 0, 2, 1: 17, 16, 17 - fifty milliseconds every three
 * frames, 60.0 Hz). In full screen it does not sleep at all and the flip
 * is the pace. The port's screens used to sleep a flat 8 or 16 ms AFTER
 * rendering with no subtraction, so a screen's "frames" ran at 125 or at
 * "60 minus the render time" a second and every tick count it carried
 * (the mode select's 40 s, the result's hold) drifted with the machine.
 * The port keeps both arms: a ~60 Hz screen under vsync is paced by its
 * flip as the full-screen original was, any other on a 60.0 Hz timeline
 * (frame_pace below says why the old copy of the budget walk had to go).
 * One static pacer serves every passive screen in turn; the play loop is
 * deliberately unpaced (see play_chart) and does not call this. --fast
 * keeps every frame and skips the wait, as the title already did. */
int g_pace_fast;
const char *g_bga_out, *g_bga_ffmpeg, *g_bga_encode;
int g_bga_out_fps = 15, g_bga_full;

/* THE MENUS' TURNTABLE ACCUMULATOR. The original steps a wheel on the key
 * edge OR on the encoder's running total passing a threshold
 * (`accum[0] > 10 || getState(0xf) == 2`, src/effectorinput.cpp; the song
 * wheel's m444ae0 the same), so a spin scrolls for as long as it turns. The
 * port's menus saw only the edge - the one press a spin produces - and
 * then waited on the 150-tick hold-repeat, which is what "the turntable
 * behaves strangely when spun fast" was on the cabinet (2026-09-05). This
 * wraps ezInputEvents for the menus: a real turntable's movement since the
 * last call joins a per-side total, and the total passing the screen's
 * threshold puts a scratch PRESS on the list, the same direction the pad's
 * own edge went (positive units are the UP channel there). The virtual
 * wheel is left out - its movement is the keys already on the list. A
 * pile-up from a screen that never asked (play consumes nothing here) is
 * dropped, not spent. The play loop does not use this: there a press is a
 * note hit.
 *
 * THE TOTAL IS THE ORIGINAL'S OWN, AND ITS LIMIT IS THE SCREEN'S. m40c4b0
 * @0x40c4b0 (src/analogread.cpp) runs once a tick: a total PAST `limit` is
 * thrown away, THEN the tick's movement is added, and six still ticks zero
 * it (ez2_tt_accum_tick - the port missed that last rule, U1); the handlers
 * test the total against their threshold every tick and never reset it. Each screen
 * sets the limit in its ctor - the mode select 0x14 (modeselectctor), the
 * song select 10 (songselectctor, and the in-game speed dial inherits it),
 * the name entry 5 (rankingctor) - and tests: the song wheel `> 0x14` with
 * fewer than eight entries and `> 0xa` otherwise (songselectinput), the
 * difficulty column and the effector panel `> 10`, the mode select `> 0x14`,
 * the name entry `> 5`. With the threshold at or above the limit the test
 * holds for ONE tick - the tick the total crosses - and the next tick's
 * m40c4b0 discards it, so a spin is one step per crossing at any speed.
 *
 * The port applied the mode select's 20 to every menu with a `> 10` test,
 * which on the song select was two things the cabinet called out
 * (2026-09-05): "way too sensitive" - a total that sat between 11 and 20
 * passed the test on EVERY tick, ten steps for twenty counts - and "a
 * locked movement if swiped too much" - a swipe that stopped with the
 * total in that band, and no further movement to push it past 20, stepped
 * the wheel forever. A screen that does not read the accumulator at all
 * (the title, the result, the radio wheels - nothing in the original tests
 * `accum` there) passes 0 for both and gets the pad's digital edge only,
 * which is what its getState(0xf) == 2 saw. */
int menu_events(EzInputEvent *ev, int cap, int limit, int thresh)
{
    static ez2_tt_accum acc[EZ_TT_COUNT];
    int n = cards_starts(ev, ezInputEvents(ev, cap));
    int tt;

    for (tt = 0; tt < EZ_TT_COUNT; tt++) {
        int d = ezAnalogDelta(tt);
        int ch = 0, total;

        if (!ezAnalogBound(tt) || ezAnalogVirtual(tt))
            continue;
        if (limit <= 0 || thresh <= 0) {
            ez2_tt_accum_tick(&acc[tt], 0, 0);
            continue;
        }
        if (d > 64 || d < -64)
            d = 0;
        /* m40c4b0's own order, the idle clear included (U1): six still
         * ticks zero the total - ez2_tt_accum_tick */
        total = ez2_tt_accum_tick(&acc[tt], d, limit);
        if (total > thresh)
            ch = tt == EZ_TT_P2 ? EZ_IN_P2_SCRATCH_UP : EZ_IN_SCRATCH_UP;
        else if (total < -thresh)
            ch = tt == EZ_TT_P2 ? EZ_IN_P2_SCRATCH_DOWN : EZ_IN_SCRATCH_DOWN;
        if (ch) {
            if (n < cap) {
                ev[n].channel = ch;
                ev[n].down    = 1;
                ev[n].time_ms = ezTimeMs();
                ev[n].time_ns = (unsigned long long)(ezTimeMsF() * 1e6);
                n++;
            }
        }
    }
    credit_pump(ev, n);
    return n;
}
#define TT_SONG_SELECT   10, 10

void frame_pace(void)
{
    static double next;                 /* the 60 Hz timeline's next frame */
    static double last_end;             /* when the last frame was let go */
    double now, hz;

    screen_spec_tick();                 /* the manifest hot reload (screens.c) */
    cards_tick();
    if (g_pace_fast)
        return;
    now = ezTimeMsF();
    hz = ezVsyncActive() ? ezDisplayRefreshHz() : 0.0;

    /* A ~60 HZ SCREEN UNDER VSYNC IS ITS OWN PACE. When the swap (with
     * HardSync's wait after it) came back on a refresh - a whole refresh
     * since the last frame was let go - the next frame starts at once: one
     * frame a refresh, the game at the screen's own rate as the original's
     * full-screen flip was on the CRT. A sleep of our own on top only lands
     * a frame past its refresh: this pacer used to sleep whole milliseconds
     * from the end of the last sleep, every overshoot added to the next
     * frame, and on the cabinet (whose swap returned at once, before
     * HardSync covered the menus) they ran at 58 fps on a 60 Hz CRT - a
     * frame shown twice once or twice a second (the trace of 2026-10-04,
     * 17.2 ms frames). A swap that came back early (vsync not honoured, a
     * driver that queues) falls to the timeline below instead. */
    if (hz > 50.0 && hz < 61.5 && last_end > 0.0 &&
        now - last_end >= 1000.0 / hz - 1.5) {
        next = 0.0;
        last_end = now;
        return;
    }
    /* ANY OTHER SCREEN, or no vsync: the game's 60 on a timeline of its own,
     * to the fraction of a millisecond, an overshoot taken off the next frame
     * rather than added to it. On a 240 Hz screen the swap lands each frame
     * on the first refresh after its time (exactly every fourth). The pacer
     * runs under vsync here too: it stood down for one build, and a 240 Hz
     * screen then ran every paced screen four times too fast (the owner, at
     * home, 2026-09-05). A frame more than two late starts the timeline
     * again from now (a load, a stall) instead of racing to catch up. */
    if (next <= 0.0 || now > next + 2.0 * (1000.0 / 60.0))
        next = now;
    else if (now < next)
        ezSleepPreciseMs(next - now);
    next += 1000.0 / 60.0;
    last_end = ezTimeMsF();
}

/* THE CREDIT PLATE - ShowCredit, which every non-game screen's OnCreateGame
 * builds beside its director (src/ezscreens.cpp: s5 @0x44dc80 for the title,
 * and the same shape on the mode select, song select, result, ranking, game
 * over, ending and intro). Assets from the ctor @0x44fc30, in System\Common:
 * Credits_mask.bmp, then Freeplay.bmp (need == 0) or Credits.bmp plus the
 * ten Credits_%d digits and the two eleven-step series Credits_S / Credits_Sb;
 * coin0.wav for a coin that does not complete a credit, coin1.wav for one
 * that does (update2 @0x44fb40). Placement is setPos @0x44fa50 with
 * (-1, 435): x centred on the sprite, y = 435 + 5. The draw is update
 * @0x450040: the mask additively (blend 1,3), the sprite (2,2), then in
 * coin mode the credit count at x+130 / y+8 (two digits at +3 and -6),
 * the coin remainder from the S series at x+150-2.5 / y+9 and the
 * coins-per-credit from the Sb series at x+168-1 / y+9. The CV2 skin
 * variant (g_1b2eb6c) is not drawn here. Drawn LAST on each screen - the
 * child order that puts it over the director's backdrop is not in
 * reconstructed code, and the plate is visibly on top on a cabinet. */
typedef struct CreditPlate {
    EzTexture *mask, *sprite, *digit[10], *s[11], *sb[11];
    EzSound *coin0, *coin1;
    float x, y;
    int loaded, need;
} CreditPlate;
static CreditPlate g_plate;
/* A screen's own row for the plate (ShowCredit::setPos): 0 = the usual
 * 440. The catch director parks it off the bottom (measured: credits_mask
 * and freeplay at y 668 on every EZ2CATCH play frame). */
static float g_credit_plate_y;

void credit_plate_set_y(float y)
{
    if (g_credit_plate_y != y) {
        g_credit_plate_y = y;
        credit_plate_free();          /* re-place on the next draw */
    }
}

static void credit_plate_load(const char *root)
{
    CreditPlate *p = &g_plate;
    char path[2048], name[64];
    int i, w = 0, h = 0;

    memset(p, 0, sizeof *p);
    p->loaded = 1;
    p->need = g_credit.need;
    p->mask = ezTextureLoad("system\\Common\\Credits_mask.bmp");
    p->sprite = ezTextureLoad(p->need == 0 ? "system\\Common\\Freeplay.bmp"
                                           : "system\\Common\\Credits.bmp");
    for (i = 0; i < 10; i++) {
        snprintf(name, sizeof name, "system\\Common\\Credits_%d.bmp", i);
        p->digit[i] = ezTextureLoad(name);
    }
    if (p->need != 0) {
        for (i = 0; i < 11; i++) {
            snprintf(name, sizeof name, "system\\Common\\Credits_S%d.bmp", i);
            p->s[i] = ezTextureLoad(name);
            snprintf(name, sizeof name, "system\\Common\\Credits_Sb%d.bmp", i);
            p->sb[i] = ezTextureLoad(name);
        }
    }
    if (p->sprite)
        ezTextureSize(p->sprite, &w, &h);
    p->x = (640.0f - (float)w) * 0.5f;
    p->y = 435.0f + 5.0f;
    if (g_credit_plate_y > 0.0f)
        p->y = g_credit_plate_y;
    if (ez2_vfs_resolve(root, "system\\Common\\coin0.ssf", path, sizeof path))
        p->coin0 = ezSoundLoad(path);
    if (ez2_vfs_resolve(root, "system\\Common\\coin1.ssf", path, sizeof path))
        p->coin1 = ezSoundLoad(path);
}

void credit_plate_free(void)
{
    CreditPlate *p = &g_plate;
    int i;

    if (!p->loaded)
        return;
    if (p->mask) ezTextureFree(p->mask);
    if (p->sprite) ezTextureFree(p->sprite);
    for (i = 0; i < 10; i++) if (p->digit[i]) ezTextureFree(p->digit[i]);
    for (i = 0; i < 11; i++) {
        if (p->s[i]) ezTextureFree(p->s[i]);
        if (p->sb[i]) ezTextureFree(p->sb[i]);
    }
    if (p->coin0) ezSoundFree(p->coin0);
    if (p->coin1) ezSoundFree(p->coin1);
    memset(p, 0, sizeof *p);
}

void credit_plate_draw(const char *root)
{
    CreditPlate *p = &g_plate;
    int cr, rem, nd;

    if (!p->loaded || p->need != g_credit.need) {
        credit_plate_free();
        credit_plate_load(root);
    }
    ezSetCombiner(0);
    if (p->mask) {
        ezSetBlend(1, 3);
        draw_texture(p->mask, p->x, p->y, 0.0f, 0.0f, 0xffffffff);
    }
    ezSetBlend(2, 2);
    if (p->sprite)
        draw_texture(p->sprite, p->x, p->y, 0.0f, 0.0f, 0xffffffff);
    if (g_credit.need == 0)
        return;
    cr  = g_credit.have / g_credit.need;
    rem = g_credit.have % g_credit.need;
    nd  = g_credit.need;
    if (nd > 10) nd = 10;
    if (rem > 10) rem = 10;
    if (cr >= 100) cr = 99;
    if (cr >= 10) {
        if (p->digit[cr % 10])
            draw_texture(p->digit[cr % 10], p->x + 130.0f + 3.0f, p->y + 8.0f,
                         0.0f, 0.0f, 0xffffffff);
        cr /= 10;
        if (p->digit[cr % 10])
            draw_texture(p->digit[cr % 10], p->x + 130.0f - 6.0f, p->y + 8.0f,
                         0.0f, 0.0f, 0xffffffff);
    } else if (p->digit[cr % 10]) {
        draw_texture(p->digit[cr % 10], p->x + 130.0f, p->y + 8.0f,
                     0.0f, 0.0f, 0xffffffff);
    }
    if (p->s[rem])
        draw_texture(p->s[rem], p->x + 150.0f - 2.5f, p->y + 9.0f,
                     0.0f, 0.0f, 0xffffffff);
    if (p->sb[nd])
        draw_texture(p->sb[nd], p->x + 168.0f - 1.0f, p->y + 9.0f,
                     0.0f, 0.0f, 0xffffffff);
}

/* serviceCoins @0x418760 runs in the engine tick on every screen: the coin
 * input and SERVICE bump the counter, and ShowCredit::update2 @0x44fb40
 * turns the bump into coin0/coin1. menu_events calls it for every menu
 * screen and the play loop for itself, so no screen can forget to: a coin
 * dropped on the song select used to vanish. */
void credit_pump(const EzInputEvent *ev, int nev)
{
    int k, snd, was = g_credit.have;

    for (k = 0; k < nev; k++) {
        if (!ev[k].down)
            continue;
        if (ev[k].channel == EZ_IN_COIN)
            ez2_credit_coin(&g_credit);
        else if (ev[k].channel == EZ_IN_SERVICE)
            ez2_credit_service(&g_credit);
    }
    if (g_credit.have != was && getenv("EZ2_TRACE_SCREENS"))
        printf("coins: %d on %s\n", g_credit.have, g_screen ? g_screen : "?");
    snd = ez2_credit_tick(&g_credit);
    if (snd == 1 && g_plate.coin0) {
        ezSoundStop(g_plate.coin0);
        ezSoundPlay(g_plate.coin0, 0);
    } else if (snd == 2 && g_plate.coin1) {
        ezSoundStop(g_plate.coin1);
        ezSoundPlay(g_plate.coin1, 0);
    }
}

/* readBookkeeping @0x415070: GetPrivateProfileIntA("GAMEASSIGNMENTS",
 * "Coins", 0, ".\\EZ2DJ1st\\bookkeeping.ini") - a plain Win32 profile,
 * not a KProfile, so it is not encrypted. Missing file or key: 0. */
int read_bookkeeping_coins(const char *root)
{
    char path[2048], line[256];
    FILE *f;
    int in_section = 0, coins = 0;

    snprintf(path, sizeof path, "%s/EZ2DJ1st/bookkeeping.ini", root);
    f = fopen(path, "r");
    if (!f)
        return 0;
    while (fgets(line, sizeof line, f)) {
        char *p = line;

        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '[') {
            in_section = strncmp(p, "[GAMEASSIGNMENTS]", 17) == 0;
        } else if (in_section && strncmp(p, "Coins", 5) == 0) {
            char *eq = strchr(p, '=');

            if (eq)
                coins = atoi(eq + 1);
        }
    }
    fclose(f);
    return coins;
}

void draw_fade(int level)
{
    /* a theme's way between screens draws the fade (transition.c) */
    if (transition_fade(level))
        return;
    if (level >= 255)
        return;
    if (level < 0)
        level = 0;
    /* The same darken as the original's ZERO/SRCALPHA, expressed as black
     * over the ordinary SRCALPHA/INVSRCALPHA instead: out = (1-a)*dst with
     * a = 1 - level/255. The literal pair decays the FRAMEBUFFER's alpha
     * on this backend, and a frame whose alpha has decayed washes out at
     * present - found as a fade that brightened instead of darkening. */
    ezSetCombiner(0);
    ezSetBlend(5, 6);
    /* Over the whole CANVAS: a fade that stops at the design width leaves the
     * 16:9 gutters lit while the middle goes dark. */
    ezPushAnchor(EZ_ANCHOR_CANVAS);
    {
        int cw = SCREEN_W, ch = SCREEN_H;
        ezGetCanvas(&cw, &ch);
        ezDrawRect(0.0f, 0.0f, (float)cw, (float)ch,
                   (unsigned int)(255 - level) << 24);
    }
    ezPopAnchor();
}

void fade_reset(Fade *f) { f->leave_at = -1; f->in_frames = 0; f->out_frames = 0; }
/* in_frames < 0 = no fade-in at all: the screen's first frame is lit.
 * A theme's way between screens sets both lengths (transition.c): the
 * screen's fades run as long as its transitions, and a screen gone out
 * waits the gap's hold before it is gone. */
static int fade_in_len(const Fade *f)
{
    return transition_frames(0, f->in_frames < 0 ? 0 : f->in_frames > 0 ? f->in_frames : FADE_IN_FRAMES);
}
static int fade_out_len(const Fade *f)
{
    return transition_frames(1, f->out_frames > 0 ? f->out_frames : FADE_OUT_FRAMES);
}

int fade_in_frames(const Fade *f) { return fade_in_len(f); }
int fade_out_frames(const Fade *f) { return fade_out_len(f) + transition_hold_frames(); }

void fade_leave(Fade *f, int frame)
{
    if (f->leave_at < 0)
        f->leave_at = frame;
}

int fade_gone(const Fade *f, int frame)
{
    return f->leave_at >= 0 && frame - f->leave_at >= fade_out_frames(f);
}

int fade_level(const Fade *f, int frame)
{
    int lv = 255;

    if (frame < fade_in_len(f))
        lv = 255 * frame / fade_in_len(f);
    if (f->leave_at >= 0) {
        int out = 255 - 255 * (frame - f->leave_at) / fade_out_len(f);

        if (out < lv)
            lv = out;
    }
    return lv < 0 ? 0 : lv;             /* the gap's hold: down, and held there */
}

/* One textured blit with the state the seam needs around it. Mode 0 is
 * texture MODULATE diffuse on both colour and alpha - the plain blit, and
 * the one that honours the colour key .abm uses in place of an alpha
 * channel. The seam's state is persistent, so the bind is undone or the
 * next ezDrawText paints with it. */
void draw_texture(EzTexture *t, float x, float y, float w, float h,
                         unsigned int color)
{
    float ox, oy;

    ezTextureOffset(t, &ox, &oy);       /* a theme's position for the role */
    x += ox;
    y += oy;
    ezSetCombiner(0);
    ezBindTexture(0, t);
    ezDrawTex(t, x, y, w, h, color);
    ezBindTexture(0, 0);
}

/* draw_texture with the LEFT corners in `left` and the RIGHT corners in
 * `right` - the song select's name rail (m438d30 @0x438d30 through drawOne):
 * measured on the original, every plate's left vertices are ffffffff and its
 * right ones the row's band. No rotation; the plate is axis-aligned. */
void draw_texture_hgrad(EzTexture *t, float x, float y, float w, float h,
                        unsigned int left, unsigned int right)
{
    { float ox, oy; ezTextureOffset(t, &ox, &oy); x += ox; y += oy; }
    float xy[8];
    unsigned int c4[4];
    static const float uv[4] = { 0.0f, 0.0f, 1.0f, 1.0f };

    if (!t)
        return;
    if (w == 0.0f || h == 0.0f) {
        int tw = 0, th = 0;
        ezTextureSize(t, &tw, &th);
        if (w == 0.0f) w = (float)tw;
        if (h == 0.0f) h = (float)th;
    }
    xy[0] = x;     xy[1] = y;
    xy[2] = x + w; xy[3] = y;
    xy[4] = x + w; xy[5] = y + h;
    xy[6] = x;     xy[7] = y + h;
    c4[0] = left; c4[1] = right; c4[2] = right; c4[3] = left;
    ezSetCombiner(0);
    ezBindTexture(0, t);
    ezDrawQuadColors(xy, uv, c4);
    ezBindTexture(0, 0);
}

/* KGraphics::m404250 @0x404250 (wip/rotdraw.cpp, decoded): the draw family's
 * rotated member - the quad turns about its own CENTRE, the angle in
 * DEGREES, corners (+-w/2, +-h/2) through the standard rotation. The
 * original emits a strip v0..v3 = BL, TL, BR, TR; ezDrawQuad wants the round
 * order TL, TR, BR, BL, so the same corners are handed over re-ordered. */
void draw_texture_rot(EzTexture *t, float x, float y, float w, float h,
                             float angle, unsigned int color)
{
    { float ox, oy; ezTextureOffset(t, &ox, &oy); x += ox; y += oy; }
    float hw, hh, cx, cy, c, s;
    float xy[8];
    static const float uv[4] = { 0.0f, 0.0f, 1.0f, 1.0f };

    if (!t)
        return;
    if (w == 0.0f || h == 0.0f) {
        int tw = 0, th = 0;
        ezTextureSize(t, &tw, &th);
        if (w == 0.0f) w = (float)tw;
        if (h == 0.0f) h = (float)th;
    }
    hw = w * 0.5f;
    hh = h * 0.5f;
    cx = x + hw;
    cy = y + hh;
    c = cosf(angle * 0.017453292f);
    s = sinf(angle * 0.017453292f);
    /* TL = (-hw,-hh), TR = (+hw,-hh), BR = (+hw,+hh), BL = (-hw,+hh),
     * each through x' = xc - ys, y' = xs + yc - the original's own
     * arithmetic, corner for corner. */
    xy[0] = -hw * c + hh * s + cx;  xy[1] = -hw * s - hh * c + cy;
    xy[2] =  hw * c + hh * s + cx;  xy[3] =  hw * s - hh * c + cy;
    xy[4] =  hw * c - hh * s + cx;  xy[5] =  hw * s + hh * c + cy;
    xy[6] = -hw * c - hh * s + cx;  xy[7] = -hw * s + hh * c + cy;
    ezSetCombiner(0);
    ezBindTexture(0, t);
    ezDrawQuad(xy, uv, color);
    ezBindTexture(0, 0);
}

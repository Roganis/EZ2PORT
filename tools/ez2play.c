/* ez2play - a playable chart: scrolling notes, keysounds, judgement, score.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 *   ez2play --exe UNPACKED.exe CHART.ez [--root ASSETS] [--auto]
 *           [--speed N] [--frames N] [--shot PATH]
 *
 * This is the first thing in the port that is a GAME rather than a tool. It
 * puts together everything the previous milestones built and adds only the
 * loop between them:
 *
 *   crypt + chart + songini   what to play, and by what rules
 *   ezi + ssf                 what it sounds like
 *   mode                      which tracks are lanes and which are backing
 *   score                     what a press is worth
 *   platform/gl               the window, the audio and the input
 *
 * Keys: S D F J K (+ L ; on 7-lane layouts), A/Q scratch, SPACE pedal, ESC
 * quits. --auto plays it perfectly, which is what makes the loop testable
 * without a person.
 *
 * TIME COMES FROM THE AUDIO DEVICE, not from the frame loop. A rhythm game's
 * "now" has to be what the player hears; see ezAudioTimeMs.
 *
 * NOTHING IT READS MAY BE COMMITTED - it is the user's game data.
 */
#include <math.h>

#include "../ez2/chart.h"
#include "../ez2/crypt.h"
#include "../ez2/ezi.h"
#include "../ez2/usersongs.h"
#include "../ez2/textspec.h"
#include "../ez2/bmson.h"
#include "../ez2/ttf.h"
#include "../ez2/abm.h"
#ifdef EZ2_HAVE_VIDEO
#include "../media/audio.h"
#include "../media/image.h"
#endif
#include "../ez2/cfgdir.h"
#include "../ez2/vfs.h"
#include "../ez2/cfgdir.h"
#include "../ez2/pluginmsg.h"
#include "../ez2/playeropts.h"
#include "../ez2/font.h"
#include "../ez2/gds.h"
#include "../ez2/bindspec.h"
#include "../ez2/keyconf.h"
#include "../ez2/credit.h"
#include "../ez2/keytable.h"
#include "../ez2/layout.h"
#include "../ez2/portcfg.h"
#include "../ez2/mixparam.h"
#include "../ez2/mode.h"
#include "../ez2/noteorder.h"
#include "../ez2/opini.h"
#include "../ez2/ranking.h"
#include "../ez2/score.h"
#include "ez2_version.h"           /* generated: EZ2PORT_BUILD, the commit count */
#include "../ez2/scroll.h"
#include "../ez2/selectwheel.h"
#include "../ez2/songdb.h"
#include "../ez2/songini.h"
#include "../ez2/testmenu.h"
#include "../ez2/speed.h"
#include "../ez2/file.h"
#include "../ez2/session.h"
#include "../ez2/stageini.h"
#include "../ez2/rng.h"
#include "../scene/bga.h"
#include "../scene/skin.h"
#include "../scene/lights.h"
#include "../platform/platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>

/* THE TWO CHANNEL ENUMS HAVE TO AGREE, and this is the only file that sees
 * both - ez2core must not depend on the seam, so keyconf.h repeats the list
 * rather than including platform.h. Checked here so a channel added to one and
 * not the other is a compile error rather than a silently mis-routed key.
 * (A negative-size typedef, not _Static_assert: the port builds as C99.) */
typedef char ez2_channel_enums_agree[
    ((int)EZ2_KEY_CHANNELS == (int)EZ_IN_COUNT) ? 1 : -1];

/* From the platform layer; the audio five moved into the seam itself once
 * there were two implementations of the exclusive path to describe. */
void         ezSetTextScale(int scale);

/* WHAT `--audio-exclusive` WITH NO ARGUMENT MEANS, and what AUTO is on the
 * settings page. The two platforms name a device differently (platform.h says
 * how), so the bare default differs too:
 *
 *   Linux    `hw:0,0` - card zero, device zero. A real guess, and wrong on
 *            most machines with more than one card, which is why
 *            `--audio-devices` exists.
 *   Windows  "default" - the endpoint Windows itself is already using, which
 *            is not a guess at all: it is whatever the user chose in Sound
 *            settings, and on a cabinet that is the one thing that is right.
 *
 * It cannot be the EMPTY string on Windows: empty means "do not take a card"
 * to ezAudioExclusiveDevice, so a bare --audio-exclusive would silently do
 * nothing. ezwasapi.c's pick_device treats "default" as the default endpoint. */
#ifdef _WIN32
#define EZ_EXCL_DEFAULT  "default"
#define EZ_DEVICE_WORD   "playback endpoint"
#define EZ_AUDIO_ROWS    3          /* SHARED, EXCLUSIVE, ASIO */
#else
#define EZ_EXCL_DEFAULT  "hw:0,0"
#define EZ_DEVICE_WORD   "ALSA playback device"
#define EZ_AUDIO_ROWS    2          /* no ASIO outside Windows */
#endif

/* DESIGN SPACE. Every coordinate below is in it and stays in it, whatever the
 * canvas is - see ../WIDESCREEN.md. The canvas is only how wide the presented
 * frame is; the platform layer's anchors hand out the difference. */
#define SCREEN_W      640
#define SCREEN_H      480
#define JUDGE_LINE    400.0f     /* where notes are hit */
/* NO LEAD-IN. start() @0x41fa10 stops the READY overlay, starts the player
 * and stamps the clock; the chart runs from its own zero and its first
 * record lands at its own tick (SCREEN-AUDIT.md 5.5). The port used to add
 * three seconds of empty field after the count. */
#define LEAD_IN_MS    0
/* HOW LONG A STRUM STAYS LIVE. m45d200 @0x45d200 counts the latch up while
 * the scratch is held and drops it past SIX - `if (bx[0] > 6) { pick = 0;
 * bx[0] = 0; }` - so the window is six frames of the cabinet's 60 Hz. In
 * milliseconds because the play loop is not paced (see the READY count). */
#define STRUM_WINDOW_MS (6.0 * 1000.0 / 60.0)
#define MAX_NOTES     32768

/* ---- the canvas ----------------------------------------------------------
 * `Wide` in the operator .ini, or --wide. Zero is the default and makes every
 * anchor the identity, so the 4:3 output is unchanged by construction. */
static ez2_layout g_layout = { SCREEN_W, SCREEN_H, SCREEN_W, SCREEN_H, 0,
                               EZ2_BGA_COVER };
/* Which edge the loaded play field belongs to, from its own .pvi extent. */
static int        g_field_anchor = EZ2_ANCHOR_CENTER;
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
static int        g_ui_anchor = EZ2_ANCHOR_CENTER;
static int        g_bg_anchor = EZ2_ANCHOR_COVER;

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
static ez2_portcfg g_cfg;
static ez2_portcfg g_cfg_saved;
static char        g_cfg_path[1024];

/* Push the layout half of the settings at the platform. Called at startup and
 * again whenever the settings page changes one, so a toggle is visible
 * immediately rather than at the next launch. */
static void layout_apply(void)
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
static void fill_screen(unsigned int argb)
{
    ezPushAnchor(EZ_ANCHOR_CANVAS);
    ezFillRect(0, 0, 0, 0, argb);
    ezPopAnchor();
}

typedef struct {
    double   time_ms;
    int      lane;               /* index into the mode's lane list */
    int      track;
    unsigned key_index;
    unsigned char velocity, pan;
    unsigned tick;               /* the note's own time, in chart ticks */
    unsigned hold_ticks;
    double   hold_ms;
    unsigned char kind;          /* the record's kind byte - picks the hold's
                                    instalment step, see ez2/score.h */
    /* Milliseconds per JUDGE tick (1/192 beat) at this note's position. The
     * windows are beat-relative, so every note carries its own conversion -
     * see ez2_tick_ms() and ../../docs/judge-timing.md. */
    double   tick_ms_size;
    int      judged;
} PlayNote;

typedef struct {
    double   time_ms;
    unsigned key_index;
    unsigned char velocity, pan;
    int      fired;
} AutoNote;

static PlayNote  g_notes[MAX_NOTES];
static int       g_note_count;
static AutoNote  g_auto[MAX_NOTES];
static int       g_auto_count;
static EzSound  *g_samples[EZ2_EZI_SLOTS];
/* ONE VOICE PER LANE, which is what the engine has: a CHANNEL, with a sample
 * bound into it (m40fbf0 @0x40fbf0) and its own level and pan (setVolume
 * @0x40f4a0 / setPan @0x40f550). Playing the shared sample object instead
 * made two lanes fight over one voice - see platform.h's note on
 * 11stargazer, where the same sample is deliberately placed on two lanes at
 * opposite pans so that holding both restores the stereo image. */
static EzSound  *g_lane_voice[EZ2_MAX_LANES];

/* ---- loading ------------------------------------------------------------ */


/* Load the key tables ONCE, up front, and fail loudly there.
 *
 * Doing it per file made every failure look like a bad file: a mistyped or
 * relative --exe reported "cannot read CHART.ez as a chart", which points at
 * the one thing that was fine. Diagnostics should name the thing that broke. */
/* The tables themselves are ez2_file_read_decrypted's business - it caches one
 * per kind. This only proves, once and early, that they CAN be had. */
static int load_keys(const char *exe)
{
    ez2_keytable probe;
    int k, rc;

    for (k = 0; k < EZ2_KEY_COUNT; k++) {
        rc = ez2_keytable_from_exe(exe, (ez2_keykind)k, &probe);
        if (rc != EZ2_KT_OK) {
            ezLogErrf("ez2play: --exe %s: %s\n"
                      "  It must point at your own UNPACKED EZ2AC executable, "
                      "and\n"
                      "  a relative path resolves against the CURRENT "
                      "directory,\n"
                      "  not the chart's.\n",
                      exe, ez2_keytable_strerror(rc));
            return 0;
        }
    }
    return 1;
}


/* THE OTHER HALF OF THE DROP-IN: finding the executable the key tables live
 * in, when nobody passed `--exe`.
 *
 * The tables are 512 bytes of the original's `.rdata` and this repository
 * neither carries them nor may (ez2/keytable.h), so one file in the folder has
 * to be the user's own copy of the game. Which one cannot be guessed from the
 * name: a real data folder holds several `.exe` files, the shipped `EZ2AC.exe`
 * is Themida-packed and will NOT work, and the unpacked copy a person makes
 * gets whatever name they felt like. So this does not guess - it TRIES each
 * one, and the key tables coming out cleanly is the test.
 *
 * When none works but exes were seen, saying so is the whole value: "there is
 * an EZ2AC.exe here but it is packed" is a fixable message, and "cannot read
 * CHART.ez as a chart" - which is what the old path produced - is not. */
static const char *find_game_exe(const char *root)
{
    enum { MAX_EXES = 32 };
    /* Static, and the winner is returned by POINTER rather than copied out:
     * the caller holds `exe` for the whole run anyway, and copying meant
     * naming a size twice. */
    static char paths[MAX_EXES][512];
    ez2_keytable probe;
    int n, i, k, ok;

    if (!root)
        return 0;

    n = ez2_vfs_children_ext(root, ".exe", &paths[0][0], sizeof paths[0],
                             MAX_EXES);
    for (i = 0; i < n; i++) {
        ok = 1;
        for (k = 0; k < EZ2_KEY_COUNT && ok; k++)
            ok = ez2_keytable_from_exe(paths[i], (ez2_keykind)k, &probe)
                 == EZ2_KT_OK;
        if (ok)
            return paths[i];
    }

    if (n > 0) {
        ezLogErrf("ez2play: %d executable%s in %s, and none of them holds "
                  "the\n"
                  "  key tables. The shipped EZ2AC.exe is packed - put your "
                  "own\n"
                  "  UNPACKED copy in this folder, or name one with --exe.\n",
                  n, n == 1 ? "" : "s", root);
    }
    return 0;
}


/* The tempo map, same shape as ez2render's. */
/* The tempo map lives in ez2/chart.c - it was three copies, one per tool, and
 * two returned milliseconds where the third returned seconds. */
static ez2_tempo g_tempo;
static unsigned  g_tpm;        /* ticks per measure, for the measure lines */

static int gds_key_for_channel(int ch)
{
    switch (ch) {
    case EZ_IN_KEY1: return EZ2_GDS_KEY_1;
    case EZ_IN_KEY2: return EZ2_GDS_KEY_2;
    case EZ_IN_KEY3: return EZ2_GDS_KEY_3;
    case EZ_IN_KEY4: return EZ2_GDS_KEY_4;
    case EZ_IN_KEY5: return EZ2_GDS_KEY_5;
    case EZ_IN_KEY6: return EZ2_GDS_KEY_6;
    case EZ_IN_KEY7: return EZ2_GDS_KEY_7;
    case EZ_IN_SCRATCH_UP:   return EZ2_GDS_SCRATCH_UP;
    case EZ_IN_SCRATCH_DOWN: return EZ2_GDS_SCRATCH_DOWN;
    case EZ_IN_PEDAL:        return EZ2_GDS_PEDAL;
    /* Player 2's bank, as the shipped descriptors spell it: 18..22 for the
     * five keys, 8/9 for keys six and seven (spacemix.gds), 23/24 for the
     * scratch pair, 25 for the pedal. One ClubMix/SpaceMix slot spans both
     * banks, so these route P2's hands onto the right half of the shared
     * field with no other change. */
    case EZ_IN_P2_KEY1: return 18;
    case EZ_IN_P2_KEY2: return 19;
    case EZ_IN_P2_KEY3: return 20;
    case EZ_IN_P2_KEY4: return 21;
    case EZ_IN_P2_KEY5: return 22;
    case EZ_IN_P2_KEY6: return 8;
    case EZ_IN_P2_KEY7: return 9;
    case EZ_IN_P2_SCRATCH_UP:   return 23;
    case EZ_IN_P2_SCRATCH_DOWN: return 24;
    case EZ_IN_P2_PEDAL:        return 25;
    default: return -1;
    }
}

static int cmp_note(const void *a, const void *b)
{
    double x = ((const PlayNote *)a)->time_ms, y = ((const PlayNote *)b)->time_ms;
    return x < y ? -1 : (x > y ? 1 : 0);
}

/* THE KEYSOUND - KEZPlayer::reseedLane @0x40ffa0, vtable slot 32.
 *
 * A playable lane's notes are NOT sounded by the song clock. The stage setup
 * gives every one of the player's track handles kind 1
 * (`setKind(h, (g_1b5f2e0 != 0) + 1)`, ../../src/stagesetup.cpp:132) and
 * applyEvent @0x40fc50's note arm is gated `if (a->field_0x00 != 1)` - so the
 * event walk skips them. `g_1b5f2e0` is the AUTOPLAY option (include/judge.h
 * settles it), and it makes them kind 2 instead, which is exactly what makes
 * autoplay audible. The sound is fired on demand by reseedLane, which given a
 * lane finds the record nearest the clock - `findAfter`, then `findPrev` from
 * it, and whichever is closer when both exist - and re-runs its bind, volume,
 * pan and level.
 *
 * TWO CONSEQUENCES THE PORT HAD BACKWARDS. A missed note is SILENT: nothing
 * sounds it, because the walk skipped it and no press reseeded it. And a
 * press ALWAYS sounds something - there is no window on reseedLane's search,
 * so hitting a key between notes plays the nearer neighbour. The port
 * sounded every note at its scheduled time, missed ones included, and never
 * on a hit, which is the opposite arrangement.
 *
 * Returns the index of the record reseedLane would pick, or -1 when the lane
 * has none at all. */
static int keysound_pick(int lane, double now_ms)
{
    int before = -1, after = -1;
    int j;

    for (j = 0; j < g_note_count; j++) {
        if (g_notes[j].lane != lane)
            continue;
        if (g_notes[j].time_ms <= now_ms)
            before = j;                 /* the list is time-ordered */
        else { after = j; break; }
    }
    if (before < 0)
        return after;
    if (after < 0)
        return before;
    /* "pick whichever is closer": the original compares the clock against
     * the midpoint of the two record times. */
    return (now_ms <= (g_notes[before].time_ms + g_notes[after].time_ms) * 0.5)
           ? before : after;
}

static int cmp_auto(const void *a, const void *b)
{
    double x = ((const AutoNote *)a)->time_ms, y = ((const AutoNote *)b)->time_ms;
    return x < y ? -1 : (x > y ? 1 : 0);
}

/* ---- drawing ------------------------------------------------------------ */

static const unsigned int kLaneColour[] = {
    0xff40a0ff, 0xffffffff, 0xff40a0ff, 0xffffffff, 0xff40a0ff,
    0xffffc040, 0xffffc040, 0xffff4040, 0xff40ff80, 0xffc080ff,
    0xff40a0ff, 0xffffffff, 0xff40a0ff, 0xffffffff, 0xff40a0ff, 0xffffc040
};

/* The game's own font, when the tree has it - see the adapter below. Declared
 * here because draw_playfield sizes its rows by it. */
static ez2_font g_font;
static int      g_font_ok;

/* The play field's skin - the game's own .pvi and textures (scene/skin.h).
 * NULL when the mode has none in this tree, in which case draw_playfield
 * falls back to the port's own bars. */
static ez2_skin *g_skin;

/* THE SCROLL - the game's own placement, in chart TICKS (ez2/scroll.h). The
 * port scrolled in milliseconds until 2026-08-30; the two agree on a
 * constant-BPM chart and diverge on every chart with a tempo change. */
/* ONE SCROLL PER PLAYER, and a map from lane to player so the file-scope draw
 * helpers can pick - `lane_player[]` is a local in play_chart and they cannot
 * see it.
 *
 * `g_scroll_split` is the fidelity switch. It is set only when the two sides'
 * options actually differ (ez2/playeropts.h); until then index 0 is used for
 * everything and every path is the one that ran when there was a single
 * `g_scroll`, so one-player runs and matched duo runs are unchanged. */
static ez2_scroll    g_scroll[EZ2_PLAYERS];
static unsigned char g_lane_player[EZ2_MAX_LANES];
static int           g_scroll_split;

/* ---- the per-player settings panel --------------------------------------
 *
 * WHY EACH SIDE NEEDS ITS OWN. The options that matter mid-song - the note
 * speed, the note skin - are now per player (ez2/playeropts.h), so the way to
 * change them has to be per player too. The game's own in-play gesture is
 * START plus another button (update2 @0x41e620: START arms the speed section,
 * START + turntable is the 0.01 dial), and it is the natural place to hang
 * this: `START + KEY3` on your own bank opens your own panel.
 *
 * KEY3 because it is free and symmetric. START + keys 2 and 4 and START +
 * the turntable are already the game's own dial, and 1P and 2P have exactly
 * the same five keys - unlike the effector row, which only 1P's side of the
 * cabinet has.
 *
 * IT DOES NOT PAUSE. The song keeps playing and the other player keeps
 * playing, because on a cabinet there is nothing to pause TO - the audio is
 * the clock. Opening your panel mid-song costs you the notes you miss while
 * it is open, exactly as fiddling with the speed dial already does.
 *
 * IT SLIDES IN FROM ITS OWN PLAYER'S EDGE - 1P from the left, 2P from the
 * right - because that is the side that player is standing on, and it is the
 * side their field is already anchored to (two-player modes put 1P hard
 * against the left edge and 2P against the right; see ../WIDESCREEN.md). */


/* WHERE EffectPanel.str PUTS ITSELF, measured rather than assumed: two shots
 * of the same frame at slides 511 and 411 differ only where the panel is, and
 * the union of the two positions runs from logical x 277 to the right edge.
 * So the art is authored at x = 277 and is about 363 wide - three fifths of
 * a 640 screen.
 *
 * THAT IS WHY ONLY ONE PANEL IS UP AT A TIME. Two of them side by side would
 * be 726 px on a 640 px screen; whoever opens theirs closes the other's,
 * which is also how a person would expect a full-screen-ish option page to
 * behave. Each still enters from its own player's edge. */
#define OPTPANEL_X  277.0f

/* The style preview sits 322 px right of the option panel - the original's
 * own 833 against the panel's 511, both measured from the same slide. Kept as
 * the DIFFERENCE rather than as an absolute so the two move together whatever
 * offset the panel is given. */
#define STYLE_PREVIEW_LEAD  322.0f

/* THE ORIGINAL'S OPTION PANEL, drawn for ONE player.
 *
 * EffectPanel.str with its four value cells bound to that player's counters.
 * Hoisted out of draw_select so the same panel can serve 2P beside 1P - it
 * was inline, which is why the port's first per-player panel was a drawn
 * rectangle instead of this.
 *
 * The layer numbers, the two pages and which counter each cell shows are the
 * original's (input5KeyMix @0x43ff00 switches on g_37dced4); only the fact
 * that the values arrive as arguments is new. `dx` places it: 0 is where the
 * art is authored, which is the right-hand side.
 *
 * THIS IS THE SONG SELECT'S PANEL AND IT BELONGS THERE. The in-play options
 * are a different, smaller asset - system\InGameEffector\ - which the port
 * draws as FxPanel. Putting this one over the play field, which the port did
 * briefly, covers the notes with a 363 px page of pre-song choices. */
static void optpanel_draw(ez2_bga_clip *panel, int *keycache, int page,
                          int order, int a4, int c8, int ee4, int bga,
                          float dx, int frames)
{
    static const char *const kOptIcon[] = {   /* f_bfee8, 0..10 */
        "RANDOM_OFF", "RANDOM", "SRANDOM", "PS", "FR", "MRANDOM",
        "HRANDOM", "MIRROR", "MIRROR_A", "KEY", "SP"
    };
    static const char *const kFadeIcon[] = {  /* f_bfed4, 0..3 */
        "FADEOUT_OFF", "FADEOUT", "FADEIN", "BLINK"
    };
    static const char *const kBgIcon[] = {    /* f_bff58, 0..2 */
        "BG_ON", "BLACK", "BG_OFF"
    };
    /* f_bfe5c, 0..3 - the ctor spells these three in mixed case. */
    static const char *const kRevIcon[] = {
        "Reverse_off", "Reverse_on", "4D_on", "5D_on"
    };
    char ip[256];
    int r4, r5, r6, key;

    if (!panel)
        return;

    if (page == 1) {
        r4 = (order >= 0 && order < 11) ? order : 0;
        r5 = a4 % 12;
        r6 = 0;
    } else {
        r4 = c8 & 3;
        r5 = ee4 & 3;
        r6 = bga % 3;
    }
    /* One key over the page and all three indices - a cell is only re-set
     * when something it shows MOVED, because set_texture reloads the image
     * from disk. */
    key = (page << 24) | (r4 << 16) | (r5 << 8) | r6;
    if (*keycache != key) {
        snprintf(ip, sizeof ip,
                 "system\\SongSelect\\Effector\\EFFECTOR_CATE_%d.bmp", page);
        ez2_bga_clip_set_texture(panel, 3, 0, ip);

        snprintf(ip, sizeof ip,
                 "system\\SongSelect\\Effector\\EFFECTOR_%s.bmp",
                 page == 1 ? kOptIcon[r4] : kFadeIcon[r4]);
        ez2_bga_clip_set_texture(panel, 4, 0, ip);

        if (page == 1)
            snprintf(ip, sizeof ip,
                     "system\\SongSelect\\Effector\\EFFECTOR_NOTE_%02d.bmp",
                     r5 + 1);          /* the ctor loads i+1 */
        else
            snprintf(ip, sizeof ip,
                     "system\\SongSelect\\Effector\\Effector_%s.bmp",
                     kRevIcon[r5]);
        ez2_bga_clip_set_texture(panel, 5, 0, ip);

        if (page == 1)
            snprintf(ip, sizeof ip,
                     "system\\SongSelect\\Effector\\EFFECTOR_AUTO_DISABLE.bmp");
        else
            snprintf(ip, sizeof ip,
                     "system\\SongSelect\\Effector\\EFFECTOR_%s.bmp",
                     kBgIcon[r6]);
        ez2_bga_clip_set_texture(panel, 6, 0, ip);

        *keycache = key;
    }
    if (ez2_bga_clip_frames(panel) > 0)
        ez2_bga_clip_draw_at(panel, frames % ez2_bga_clip_frames(panel),
                             dx, 0.0f);
}

/* A MODE THAT USES PLAYER 2'S KEY BANK IS A ONE-PLAYER MODE - see the long
 * note at the `duo` decision for the evidence. Keys 8/9 and 18..25 are the
 * second half of the cabinet, and a mode whose own descriptor reaches for
 * them is a wide layout for one person, not a field two people share. */
static int mode_is_one_player(const ez2_gds *g, int lane_count)
{
    int li;

    if (!g)
        return 0;
    for (li = 0; li < lane_count && li < EZ2_GDS_MAX_TRACKS; li++) {
        int k = g->slots[0].lanes[li].key;

        if (k == 8 || k == 9 || (k >= 18 && k <= 25))
            return 1;
    }
    return 0;
}

/* The x range one player's lanes cover, for clipping the measure line to it.
 * Returns 0 when that side owns no enabled lane, which is every unsplit run's
 * player 2 and also a mode whose second bank is empty. */
static int lane_span(int player, float *x, float *w)
{
    float lo = 0.0f, hi = 0.0f;
    int lane, any = 0;

    for (lane = 0; lane < EZ2_MAX_LANES; lane++) {
        float lx, lw;

        if (g_lane_player[lane] != (unsigned char)player)
            continue;
        if (!ez2_skin_lane_enabled(g_skin, lane))
            continue;
        lx = ez2_skin_lane_x(g_skin, lane);
        lw = ez2_skin_lane_w(g_skin, lane);
        if (!any || lx < lo)        lo = lx;
        if (!any || lx + lw > hi)   hi = lx + lw;
        any = 1;
    }
    if (!any)
        return 0;
    *x = lo;
    *w = hi - lo;
    return 1;
}

/* Which scroll a lane is drawn with. Unsplit, always the first - that is what
 * keeps the common path identical rather than merely equivalent. */
static const ez2_scroll *scroll_for_lane(int lane)
{
    if (!g_scroll_split || lane < 0 || lane >= EZ2_MAX_LANES)
        return &g_scroll[0];
    return &g_scroll[g_lane_player[lane]];
}
/* EZ2CATCH's paddle, published for the draw - draw_playfield is handed the
 * field's state rather than the play loop's locals, and this is the one
 * thing it needs that predates that split. */
static int   g_catch_paddle;
static float g_paddle_x, g_paddle_half;
static int   g_paddle_open[EZ2_MAX_LANES];
/* The chart's own scroll multiplier, from on-disk record type 6 - event kind
 * 7, `g_1b2e708 = ev->v.fvalue` (../../src/kezplayer.cpp:175). 6333 of these
 * appear across 24 of the 12,359 shipped charts, in a smooth ramp; the rest
 * of the library never leaves 1.0. Held as a tick-ordered list and walked by
 * the cursor, the way the event queue walks it. */
typedef struct { unsigned int tick; float mult; } ScrollPoint;
static ScrollPoint g_scrollpts[4096];
static int         g_scrollpt_count;
static int         g_scrollpt_at;      /* how many are already in force */
static float       g_chart_mult = 1.0f;

static int cmp_scrollpt(const void *a, const void *b)
{
    unsigned int x = ((const ScrollPoint *)a)->tick;
    unsigned int y = ((const ScrollPoint *)b)->tick;
    return x < y ? -1 : (x > y ? 1 : 0);
}

/* Advance the multiplier to the cursor. Rewinds cleanly because the caller
 * only ever moves forward, and a seek would reset the pair. */
static void scroll_mult_advance(double now_tick)
{
    while (g_scrollpt_at < g_scrollpt_count &&
           (double)g_scrollpts[g_scrollpt_at].tick <= now_tick)
        g_chart_mult = g_scrollpts[g_scrollpt_at++].mult;
}

static void draw_playfield(int lane_count, double now_ms, double now_tick,
                           const int *lane_down, const ez2_score *sc,
                           const ez2_song_ini *ini, long total_notes,
                           const char *last_judge, double last_judge_at)
{
    float field_w = 44.0f * lane_count;
    float x0 = (SCREEN_W - field_w) * 0.5f;
    char line[96];
    int i, lh;

    if (g_skin) {
        /* THE GAME'S OWN FIELD: geometry, art and effects all come from the
         * skin; this function only places the notes on it. */
        float jy = ez2_skin_judge_y(g_skin);
        float top = ez2_skin_field_top(g_skin);

        /* THE FIELD IS ONE RIGID GROUP and it moves as one - lanes, notes,
         * key panel, gauge, score, combo, bombs. Every coordinate below stays
         * in design space; the anchor puts the group against the canvas edge
         * the .pvi says it belongs to. */
        ezPushAnchor(g_field_anchor);

        ez2_skin_tick(g_skin, now_ms, lane_down, lane_count);
        /* The groove light pulses on the beat - one period per quarter at
         * the tempo under the needle. */
        {
            unsigned tk = ez2_tempo_tick_at_ms(&g_tempo, now_ms - LEAD_IN_MS,
                                               g_tpm);
            float bpm = ez2_tempo_bpm_at(&g_tempo, tk);

            if (bpm > 1.0f)
                ez2_skin_set_beat(g_skin, 60000.0 / (double)bpm);
        }
        ez2_skin_draw_bed(g_skin);
        /* EVERYTHING BELOW IS PLACED IN TICKS, not milliseconds - the game's
         * own metric (ez2/scroll.h). A note's distance from the line is
         * `(note.tick - now_tick) * 1.6 * speed`, and the tempo never enters
         * it: that is what keeps a beat the same height in a fast section and
         * a slow one. The cull is by SCREEN POSITION for the same reason -
         * a time window would cull a different set at every tempo. */
        /* The measure grid, under the notes (the panel draw @0x42dab0's
         * order): every boundary whose scrolled y is on the field. */
        if (g_tpm > 0) {
            /* THE GRID IS PER PLAYER ONCE THE SPEEDS DIFFER. A boundary is at
             * a different height for each side, so one full-width line would
             * be at the wrong height for one of them. Split, it is drawn once
             * per side and clipped to that side's lanes; unsplit, it is the
             * single full-width draw it has always been. */
            int pass, passes = g_scroll_split ? EZ2_PLAYERS : 1;

            for (pass = 0; pass < passes; pass++) {
                const ez2_scroll *sc = &g_scroll[pass];
                float span_x = 0.0f, span_w = 0.0f;
                long m = (long)(now_tick / (double)g_tpm) - 1;

                if (g_scroll_split && !lane_span(pass, &span_x, &span_w))
                    continue;                  /* this side owns no lanes */

                for (; ; m++) {
                    float y;

                    if (m < 0)
                        continue;
                    y = ez2_scroll_y(sc, jy, (double)m * (double)g_tpm,
                                     now_tick, 1.0f, 1.0f);
                    if (y < top - 200.0f)
                        break;                   /* past the top, and rising */
                    if (y >= top && y <= jy) {
                        if (g_scroll_split)
                            ez2_skin_draw_measure_span(g_skin, y,
                                                       span_x, span_w);
                        else
                            ez2_skin_draw_measure(g_skin, y);
                    }
                }
            }
        }
        for (i = 0; i < g_note_count; i++) {
            PlayNote *n = &g_notes[i];
            float y, hold_top;

            if (n->judged && n->hold_ticks == 0)
                continue;
            if (!ez2_skin_lane_enabled(g_skin, n->lane))
                continue;
            {
                const ez2_scroll *sc = scroll_for_lane(n->lane);

                y = ez2_scroll_y(sc, jy, (double)n->tick, now_tick,
                                 1.0f, 1.0f);
                hold_top = n->hold_ticks
                         ? ez2_scroll_y(sc, jy,
                                        (double)(n->tick + n->hold_ticks),
                                        now_tick, 1.0f, 1.0f)
                         : y;
            }
            /* CULL BY THE TAIL, not by the head. m42a630 @0x42a630 tests the
             * TOP of the bar against the field's bottom (`if (yTop >= bottom)
             * return 0;`) and its own top against the window above - so a
             * long note stays on screen for as long as any part of it is,
             * which is what a hold IS. The port tested the head's y, so a
             * hold vanished the moment its head passed the line however much
             * of its body was still coming: "they disappear sooner than
             * their actual range". */
            if (hold_top > jy + 40.0f || y < top - 40.0f)
                continue;
            /* NO TOP CLAMP. This used to pull the tail down to the field's
             * top edge, and a long note's tail is above that for most of its
             * life - so `hold_top` came out BELOW `y` (measured: y -39.9,
             * hold_top clamped to 0.0), the drawer's `hold_top < y` test
             * failed, and the whole hold fell through to the single-quad TAP
             * path. That is the rest of "long notes behave strangely": not
             * one bug but two, this and the head-based cull above.
             *
             * m42a630 @0x42a630 clamps only the BOTTOM - `if (capEnd >=
             * bottom) { h = bottom - capY; q3gate = 0; }`, shortening the
             * body and dropping the tail cap - and lets the top run off the
             * field. Clamping the head to the line is that same shortening. */
            if (y > jy) y = jy;                 /* the head stops on the line */
            ez2_skin_draw_note(g_skin, n->lane, y, hold_top, n->judged);
        }
        if (g_catch_paddle)
            ez2_skin_draw_paddle(g_skin, g_paddle_x, g_paddle_half,
                                 lane_count, g_paddle_open);
        else
            ez2_skin_draw_press(g_skin, lane_down);
        ez2_skin_draw_front(g_skin, sc->score, sc->max_combo, sc->combo,
                            (float)(sc->gauge / sc->gauge_max));

        ezPopAnchor();

        /* THE PANELS, over everything and outside the field anchor - each
         * slides from its own player's screen edge, so they take the canvas
         * edges rather than the field's. */
        /* The port's own readouts, kept small and out of the field: the
         * grade and rate, and the windows. This one is pinned to the screen's
         * right edge rather than the field's, so it takes the canvas edge. */
        ezPushAnchor(EZ_ANCHOR_RIGHT);
        ezSetTextScale(g_font_ok ? 1 : 2);
        snprintf(line, sizeof line, "%s %d.%02d%%",
                 ez2_score_grade_name(sc, ez2_score_grade(sc, total_notes)),
                 (int)ez2_score_rate(sc, total_notes),
                 (int)(ez2_score_rate(sc, total_notes) * 100) % 100);
        ezDrawText(SCREEN_W - 16 - (int)strlen(line) * (g_font_ok ? 9 : 8),
                   SCREEN_H - 28, line, 0xffffc040);
        ezPopAnchor();
        (void)last_judge; (void)last_judge_at; (void)ini;
        return;
    }

    /* The bare field is the port's own debug view, not the game's art, so it
     * stays in design space and centred whatever --ui-mode says. */
    ezPushAnchor(EZ_ANCHOR_CENTER);

    /* The lane bed. */
    ezSetBlend(2, 1);                          /* ONE / ZERO */
    ezFillRect((int)x0, 0, (int)field_w, SCREEN_H, 0xff101018);

    ezSetBlend(5, 6);                          /* SRCALPHA / INVSRCALPHA */
    for (i = 0; i < lane_count; i++) {
        float lx = x0 + 44.0f * i;
        /* A pressed lane lights up - the only feedback that says the port
         * heard the key even when no note was there. */
        if (lane_down[i])
            ezDrawRect(lx + 1, 0, lx + 43, SCREEN_H, 0x18ffffff);
        ezDrawRect(lx + 43, 0, lx + 44, SCREEN_H, 0x30ffffff);
    }

    /* The judgement line. */
    ezDrawRect(x0, JUDGE_LINE - 2, x0 + field_w, JUDGE_LINE + 2, 0xc0ff4040);

    /* Notes, nearest first so an overlap reads correctly. The bare field
     * places them the same way the skinned one does - by tick. */
    for (i = 0; i < g_note_count; i++) {
        PlayNote *n = &g_notes[i];
        float y, lx, hold_top;

        if (n->judged && n->hold_ticks == 0)
            continue;

        y  = ez2_scroll_y(scroll_for_lane(n->lane), (float)JUDGE_LINE,
                          (double)n->tick,
                          now_tick, 1.0f, 1.0f);
        lx = x0 + 44.0f * n->lane;
        if (y < -40.0f || y > SCREEN_H + 40.0f)
            continue;

        if (n->hold_ticks) {
            hold_top = ez2_scroll_y(scroll_for_lane(n->lane),
                                    (float)JUDGE_LINE,
                                    (double)(n->tick + n->hold_ticks),
                                    now_tick, 1.0f, 1.0f);
            ezDrawRect(lx + 14, hold_top, lx + 30, y,
                       n->judged ? 0x60ffffff : 0x80ffffff);
        }
        ezDrawRect(lx + 3, y - 6, lx + 41, y + 6,
                   n->judged ? 0x40ffffff : kLaneColour[n->lane % 16]);
    }

    /* HUD. */
    /* THE ROW PITCH FOLLOWS THE FONT. The 3x5 fallback is 10px tall at scale
     * 2; the game font is 16 at scale 1, and drawing it at 2 on a 16px pitch
     * is what put SCORE through COMBO. */
    ezSetTextScale(g_font_ok ? 1 : 2);
    lh = g_font_ok ? 20 : 16;
    snprintf(line, sizeof line, "COMBO %ld", sc->combo);
    ezDrawText(16, 16, line, 0xffffffff);
    snprintf(line, sizeof line, "SCORE %ld", sc->score);
    ezDrawText(16, 16 + lh, line, 0xffffffff);
    snprintf(line, sizeof line, "%s %d.%02d%%",
             ez2_score_grade_name(sc, ez2_score_grade(sc, total_notes)),
             (int)ez2_score_rate(sc, total_notes),
             (int)(ez2_score_rate(sc, total_notes) * 100) % 100);
    ezDrawText(16, 16 + 2 * lh, line, 0xffffc040);

    snprintf(line, sizeof line, "K %ld C %ld G %ld M %ld",
             sc->counts[EZ2_J_KOOL], sc->counts[EZ2_J_COOL],
             sc->counts[EZ2_J_GOOD], sc->counts[EZ2_J_MISS]);
    ezDrawText(16, 440, line, 0xffa0a0a0);

    /* The gauge, down the right edge. */
    {
        float h = (float)(sc->gauge / sc->gauge_max) * 400.0f;
        ezDrawRect(600, 40, 624, 440, 0x40ffffff);
        ezDrawRect(600, 440 - h, 624, 440,
                   sc->gauge < 30.0f ? 0xffff4040 : 0xff40ff80);
        snprintf(line, sizeof line, "%d", (int)sc->gauge);
        ezDrawText(600, 20, line, 0xffffffff);
    }

    /* The last judgement, fading. */
    if (last_judge && now_ms - last_judge_at < 400.0) {
        ezSetTextScale(g_font_ok ? 2 : 3);
        ezDrawText(SCREEN_W / 2 - 30, 300, last_judge, 0xffffffff);
        ezSetTextScale(g_font_ok ? 1 : 2);
    }

    snprintf(line, sizeof line, "WINDOW %d %d %d %d T",
             ini->kool_ticks, ini->cool_ticks, ini->good_ticks, ini->miss_ticks);
    ezDrawText(400, 16, line, 0xff808080);

    ezPopAnchor();
}

/* ---- main --------------------------------------------------------------- */
/* ---- the game's own font ------------------------------------------------- */

/* The seam takes a DECODER, not a path: reading game data is not the
 * platform's job (platform.h). This is the whole adapter - ez2/font.c already
 * has the shape the seam asked for, because both were read off the same four
 * blitters under KGraphics::drawText @0x406f50. */

static int font_decode(void *ctx, const char **s, EzTextGlyph *g)
{
    ez2_glyph e;

    if (!ez2_font_next((const ez2_font *)ctx, s, &e))
        return 0;
    g->bits    = e.bits;
    g->stride  = e.stride;
    g->w       = e.w;
    g->h       = e.h;
    g->advance = e.advance;
    return 1;
}

/* ---- what one chart is told, and what it reports back -------------------- */

/* Everything a run of one chart is told, and everything it reports back. They
 * exist because a SESSION plays more than one chart: main used to be the whole
 * program, and a select screen cannot call a program. */
typedef struct {
    const char *exe, *root, *chart_path, *shot, *player;
    /* The name the ranking file is keyed by. The song TABLE's key is the
     * authority - it is what the game formats the path with, and it is
     * lower case where the chart filename is not - so select passes it. A
     * bare chart path has no table, and falls back to the filename's stem. */
    const char *rank_key;
    int    auto_play, fast, save, frame_limit, bga;
    /* In a session the per-chart file is written ONCE, by the ranking
     * director at its fade's end (m456b20 @0x456b20), under the entered
     * name - never at the result. Set by the arcade loop; a bare chart run
     * with --save still writes here, having no name entry to wait for. */
    int    defer_rank;
    /* The gauge the stage STARTS with. m42e000 @0x42e000 (src/stagesetup.
     * cpp:262-267) refills to 100 at every stage of the keys modes, but in
     * modes 6..9 only when the previous stage FAILED (`g_1b2ea28 != 0`) -
     * a radio course carries its gauge from stage to stage. -1 = full. */
    float  gauge_in;
    /* WHAT EACH PLAYER CHOSE. The dial, the arrangement and its seed, the
     * note skin, the black panel - one set per side (ez2/playeropts.h), which
     * is where the argument for that lives.
     *
     * `opts[0]` is a full, valid set: it is what the CLI and the song
     * select fill in, and on a one-player credit it is the whole story.
     * `opts[1]` arrives UNSET - every field the sentinel - and play_chart
     * resolves it against 1P's before reading either, so a side that chose
     * nothing is byte-identical to 1P and `ez2_player_opts_equal` says so.
     * That equality is what puts the run back on the single-skin,
     * single-scroll path that predates any of this. */
    ez2_player_opts opts[EZ2_PLAYERS];
    /* 2 = a two-player credit was asked for. Whether one is possible is the
     * mode's business (mode_is_one_player) and whether it is DRAWN is the
     * port's - see the block in play_chart. 0/1 = one player. */
    int      players;
    /* --mode on a BARE CHART PATH. Normally the mode comes out of the
     * filename, but two conventions in the library do not carry it that way
     * (see the lane-set error in play_chart), so the flag has to be able to
     * say. NULL means "infer from the filename", which is every other run. */
    const char *mode_name;
} PlayOpts;

typedef struct {
    ez2_score    sc;
    ez2_chart_id id;
    long         total_notes;
    int          quit;          /* the window closed or ESC was pressed */
    int          test;          /* TEST pressed: runMainGame's code 6 */
    /* The stage ended because the GAUGE ran out, not because the chart did -
     * update2 @0x4249e0's 120-tick ramp fired. `sc.failed` says the gauge
     * touched zero at some point; this says the stage was cut short for it. */
    int          stage_failed;
    int          played;        /* the loop ran at all */
    int          place;         /* ranking slot 0..4, or -1 for none */
    ez2_ranking  table;
    int          have_table;
    /* Which file the placement above went into, so the session's name-entry
     * screen can put the entered name on it afterwards - the game's own
     * order: the result places the score, the ranking screen names it. */
    char         rank_key[EZ2_STAGE_NAME];
    int          rank_tier;
    int          level;         /* the .ini's [General] Level - the LV plate */
    int          order;         /* the note-order option, for Result_Eff's cell 1 */
    int          auto_assist;   /* g_37dcee8 / g_1b5f178 - see playeropts.h */
    /* The duo's second book: valid only when `duo` is set. `t1`/`t2` split
     * total_notes into the two halves' own counts. */
    int          duo;
    ez2_score    sc2;
    long         t1, t2;
} PlayResult;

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
/* The window cache. Sized for the NAME RAIL, which is the widest reader:
 * m438d30 admits fifteen slots, and on a list under 30 songs those slots
 * repeat the same rows, so fifteen distinct entries is the ceiling. A few
 * spare slots mean a one-step scroll evicts one row instead of all of them.
 * It is ASSOCIATIVE - a slot is found by the entry it holds, not by
 * `idx % SELECT_CACHE`: the rail's window wraps the ring, so its indices
 * are two runs (`count-6..count-1` and `0..8`) and a modulo key collides
 * between them for most list sizes, silently losing a plate. */
#define SELECT_CACHE  48    /* rows kept: a category's worth either side, so a switch back is free */

/* --shot writes ONCE per process. A session draws three screens and they
 * would otherwise take turns overwriting the file; first-to-its-budget wins,
 * which is the one the run was aimed at. */
static int g_shot_taken;
/* --shot-skip N: let N screens hit their shot point before taking the one
 * screenshot. A session shows several screens back to back and --shot alone
 * always catches the first; this is how a test aims at the third. */
static int g_shot_skip;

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
static int g_title_probe;

/* g_37dcf1c / g_1b2e7c8 - THE PLAY FIELD'S STYLE, 0-based here as the game
 * has it and 1-based in the STYLE_<mode><n>_<player>.pvi filename. The song
 * select's PEDAL cycles it while the option panel is up; the ctor @0x435390
 * publishes it to g_1b2e7c8 for the panel loader, which is what this global
 * stands in for. A mode's count is ez2_mode_style_count. */
static int g_mix_style;

/* The game's own mode index - the 13-entry table @0x488ce0 that setModeName
 * @0x414e50 searches. The effector panel's asset picks and cell layouts key
 * on this index, not on the port's enum. -1 = not the game's name. */
static int game_mode_index(const char *name)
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

/* ---- THE EFFECTOR PANEL - Effector6thStyle, the keys-mix path ------------
 *
 * The ctor @0x41dcc0 picks the panel .str by mode index, update @0x41d920
 * stamps bass/treble/speed cells into it, updateSpeedDigits @0x41d1d0 stamps
 * the three number readouts into the point chart, and update2 @0x41e620 is
 * the input: effector keys 6/7 toggle the boosts, START held + the turntable
 * steps the speed, and every action resets the charts so the panel replays
 * its pop-up; while START is held the charts park at frame 60. The CV2 style
 * path is a separate world and is not built here. */
typedef struct {
    ez2_bga_clip *main;      /* chart0 / chart2 / chart3 by mode */
    ez2_bga_clip *point;     /* chart4 - the number readouts */
    int mi;                  /* game_mode_index */
    int frame;               /* the shared chart frame (f8) */
    float x, y;              /* the ctor's f214/f218 for this mode */
    int bass_on, treble_on;  /* the two boosts - stamped, no DSP yet */
} FxPanel;

static const char *fx_digit(char *buf, size_t n, const char *font, int d)
{
    snprintf(buf, n, "system\\InGameEffector\\TT\\%s_%d.bmp", font, d);
    return buf;
}

/* Stamp every cell the two update functions write - called on load and after
 * any effector action, not per frame (set_texture reloads its image). */
static void fx_stamp(FxPanel *fx, int song_bpm, int pct, int scroll_bpm)
{
    char p[128];
    int mi = fx->mi;
    int sh = (mi >= 6 && mi <= 9) ? 2 : 0;   /* the radio modes' layouts */

    if (!fx->main)
        return;
    /* update @0x41d920: bass at cell 4, treble at 5; the non-space modes
     * add the three percent digits at 6/7/8 out of Speedfont. */
    ez2_bga_clip_set_texture(fx->main, 4, 0, fx->bass_on
        ? "system\\InGameEffector\\TT\\effect_on.bmp"
        : "system\\InGameEffector\\TT\\effect_off.bmp");
    ez2_bga_clip_set_texture(fx->main, 5, 0, fx->treble_on
        ? "system\\InGameEffector\\TT\\effect_on.bmp"
        : "system\\InGameEffector\\TT\\effect_off.bmp");
    if (mi != 5 && mi != 9) {
        ez2_bga_clip_set_texture(fx->main, 6, 0,
            fx_digit(p, sizeof p, "Speedfont", pct % 10));
        ez2_bga_clip_set_texture(fx->main, 7, 0,
            fx_digit(p, sizeof p, "Speedfont", pct / 10 % 10));
        ez2_bga_clip_set_texture(fx->main, 8, 0,
            fx_digit(p, sizeof p, "Speedfont", pct / 100 % 10));
    }
    /* updateSpeedDigits @0x41d1d0: song bpm (M+W), percent (M+W), scroll
     * bpm (M+G), the radio modes shifted two layers up. */
    if (fx->point) {
        static const char *kM = "speedfontm", *kW = "speedfontw",
                          *kG = "speedfontG";
        int base = 7 + sh;

        ez2_bga_clip_set_texture(fx->point, base + 0, 0,
            fx_digit(p, sizeof p, kM, song_bpm / 100 % 10));
        ez2_bga_clip_set_texture(fx->point, base + 2, 0,
            fx_digit(p, sizeof p, kM, song_bpm / 10 % 10));
        ez2_bga_clip_set_texture(fx->point, base + 4, 0,
            fx_digit(p, sizeof p, kM, song_bpm % 10));
        ez2_bga_clip_set_texture(fx->point, base + 1, 0,
            fx_digit(p, sizeof p, kW, song_bpm / 100 % 10));
        ez2_bga_clip_set_texture(fx->point, base + 3, 0,
            fx_digit(p, sizeof p, kW, song_bpm / 10 % 10));
        ez2_bga_clip_set_texture(fx->point, base + 5, 0,
            fx_digit(p, sizeof p, kW, song_bpm % 10));
        ez2_bga_clip_set_texture(fx->point, base + 6, 0,
            fx_digit(p, sizeof p, kM, pct / 100 % 10));
        ez2_bga_clip_set_texture(fx->point, base + 8, 0,
            fx_digit(p, sizeof p, kM, pct / 10 % 10));
        ez2_bga_clip_set_texture(fx->point, base + 10, 0,
            fx_digit(p, sizeof p, kM, pct % 10));
        ez2_bga_clip_set_texture(fx->point, base + 7, 0,
            fx_digit(p, sizeof p, kW, pct / 100 % 10));
        ez2_bga_clip_set_texture(fx->point, base + 9, 0,
            fx_digit(p, sizeof p, kW, pct / 10 % 10));
        ez2_bga_clip_set_texture(fx->point, base + 11, 0,
            fx_digit(p, sizeof p, kW, pct % 10));
        ez2_bga_clip_set_texture(fx->point, base + 12, 0,
            fx_digit(p, sizeof p, kM, scroll_bpm / 1000 % 10));
        ez2_bga_clip_set_texture(fx->point, base + 14, 0,
            fx_digit(p, sizeof p, kM, scroll_bpm / 100 % 10));
        ez2_bga_clip_set_texture(fx->point, base + 16, 0,
            fx_digit(p, sizeof p, kM, scroll_bpm / 10 % 10));
        ez2_bga_clip_set_texture(fx->point, base + 18, 0,
            fx_digit(p, sizeof p, kM, scroll_bpm % 10));
        ez2_bga_clip_set_texture(fx->point, base + 13, 0,
            fx_digit(p, sizeof p, kG, scroll_bpm / 1000 % 10));
        ez2_bga_clip_set_texture(fx->point, base + 15, 0,
            fx_digit(p, sizeof p, kG, scroll_bpm / 100 % 10));
        ez2_bga_clip_set_texture(fx->point, base + 17, 0,
            fx_digit(p, sizeof p, kG, scroll_bpm / 10 % 10));
        ez2_bga_clip_set_texture(fx->point, base + 19, 0,
            fx_digit(p, sizeof p, kG, scroll_bpm % 10));
    }
}

/* The ctor's asset table @0x41dcc0, keys-mix half. */
static void fx_load(FxPanel *fx, const char *root, const char *mode_name)
{
    int mi = game_mode_index(mode_name);
    const char *main_s, *point_s;
    char full[2048];

    memset(fx, 0, sizeof *fx);
    fx->mi = mi;
    if (!root || mi < 0 || mi == 12)  /* no tree, not the game's name, or
                                       * CV2Mix's world */
        return;
    if (mi == 3 || mi == 7) {
        main_s  = "system\\InGameEffector\\TT\\7k_effect.str";
        point_s = mi == 3 ? "system\\InGameEffector\\TT\\7k_effect_point.str"
                          : "system\\InGameEffector\\TT\\7k_effect_point_c.str";
    } else if (mi == 5 || mi == 9) {
        main_s  = "system\\InGameEffector\\TT\\spacemix_effect.str";
        point_s = mi == 5 ? "system\\InGameEffector\\TT\\14k_effect_point.str"
                          : "system\\InGameEffector\\TT\\14k_effect_point_c.str";
    } else {
        main_s  = "system\\InGameEffector\\TT\\normal_effect.str";
        point_s = mi == 4 ? "system\\InGameEffector\\TT\\10k_effect_point.str"
                : mi == 8 ? "system\\InGameEffector\\TT\\10k_effect_point_c.str"
                : mi == 6 ? "system\\InGameEffector\\TT\\normal_effect_point_c.str"
                          : "system\\InGameEffector\\TT\\normal_effect_point.str";
    }
    if (ez2_vfs_resolve(root, main_s, full, sizeof full))
        fx->main = ez2_bga_clip_open(full);
    if (ez2_vfs_resolve(root, point_s, full, sizeof full))
        fx->point = ez2_bga_clip_open(full);
    /* The ctor's per-mode chart origin: RubyMix sits 55 down, the 10K
     * panels 239 left. */
    if (mi == 1)              { fx->x = 0.0f;    fx->y = 55.0f; }
    else if (mi == 4 || mi == 8) { fx->x = -239.0f; fx->y = 0.0f; }
    /* The charts start at frame 0, so the panel plays its pop-up once at
     * stage start - the cabinet's own behaviour. */
    fx->frame = 0;
}

static void fx_free(FxPanel *fx)
{
    ez2_bga_clip_free(fx->main);
    ez2_bga_clip_free(fx->point);
    fx->main = fx->point = 0;
}

/* Player 2's join, armed on the select screen with P2 Start and consumed per
 * stage by the arcade loop. It survives across rounds - a joined session
 * stays joined - and the field itself decides whether it means anything: a
 * chart with nothing in P2's key bank plays one book regardless. */
static int g_p2_join;
/* THE SEAT: which START opened the credit. 1 is a one-player game on the
 * 2P side - the input module swaps the banks for the credit (ezInputSeat),
 * the play field loads the mirrored STYLE_<mode>1_1.pvi, the lights take
 * the right-hand panel. The original seats the director on the side whose
 * START it saw; the port played every credit on 1P's (title.c's comment,
 * before 2026-09-05). */
static int g_seat;
/* THE CREDIT COUNTER - Obj40C180's have/need, see ez2/credit.h. Free play
 * is need == 0, not "no counter": the title's START arm still reads it. */
static ez2_credit g_credit;
/* "GameVersion" from system\title\common\version.ini (KEngineApp::
 * loadProfiles @0x401240) - the number the title's and the result's ver.str
 * spell out; 0 when the file will not load, the original's own fallback. */
static int g_game_version;
/* "AdvSound" from EZ2AC.ini (readSettings @0x415a40, src/settings.cpp:78):
 * with it at 1 the title's attract song plays unconditionally; otherwise
 * only while coins are in (TitleDirector ctor @0x44e9b0 / update2
 * @0x44f4d0). The shipped value is not known; 1 is the fallback. */
static int g_adv_sound = 1;
static void credit_plate_free(void);
static int run_test_menu(const char *root, const char *exe,
                         const ez2_keyconf *kc, int frame_limit,
                         const char *shot);
static int run_eyecatch(const char *root, const char *mode_name,
                        const char *channel, int stage_no,
                        int frame_limit, const char *shot);
static void draw_texture(EzTexture *t, float x, float y, float w, float h,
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
static void lights_frame(int shape, const char *mode_name)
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
    ez2_lights_mode(mi, mi == 4 || mi == 5 || mi == 8 || mi == 9);
    ez2_lights_players(g_seat ? g_p2_join : 1, g_seat ? 1 : g_p2_join);
    ez2_lights_credit(ez2_credit_enough(&g_credit));
    ez2_lights_frame(tick);
}

/* setFlags(0) - what every screen's teardown does in the original
 * (src/directors.cpp and src/maingame.cpp, four sites each). Called on the way
 * into a screen as well as out of one, so a screen with no lamp shape of its
 * own - the result, the ranking, name entry - is dark rather than holding
 * whatever the last frame of the previous screen left lit. */
static void lights_off(void)
{
    ez2_lights_screen(EZ2_LIGHTS_DARK);
    ez2_lights_frame(1);
}

/* WHICH SCREEN THE SHOT IS FOR. `--shot-skip N` counts opportunities, which
 * means the number moves whenever a screen gains or loses one; `--screen NAME`
 * names the screen instead and does not. Each run_* sets g_screen at its top
 * and take_shot only fires on a match. Names are the run_* suffix: title,
 * mode, select, result, ranking, name, channel, course, clip, test. */
static const char *g_screen_want;
static const char *g_screen;
/* EZ2_TRACE_SCREENS=1 prints every screen as it is entered - the cheap way
 * to see a session's real order (which is how the doubled transition after
 * a result was found, 2026-09-03). */
/* The bmson importer usersongs.c calls for a folder that has charts and no
 * song.ini (bmson.h), with whatever decoders this build has. */
static const char *g_import_root;
static char g_exe_dir[1024];          /* the executable's folder, from argv[0] */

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

static int g_window_up;               /* set once ezPlatformInit has returned */

static void import_progress(const char *folder, int index, int total, void *user)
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

static int import_bmson(const char *folder, const char *out_root, char *key, size_t n)
{
    ez2_bmson_decoders dec;

    memset(&dec, 0, sizeof dec);
#ifdef EZ2_HAVE_VIDEO
    dec.audio = ez2_audio_decode;
    dec.image = ez2_image_decode_file;
#endif
    return ez2_bmson_import(folder, g_import_root, out_root, 0, &dec, import_log, 0, key, n);
}

static void trace_screen(void)
{
    static int on = -1;
    if (on < 0)
        on = getenv("EZ2_TRACE_SCREENS") != 0;
    if (on)
        printf("screen: %s\n", g_screen);
}

static void take_shot(const char *shot)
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
}

/* One wheel row's assets. `idx` is the db entry the slot currently holds
 * (-1 empty); a NULL texture with idx set means the load failed once and is
 * not retried every frame. */
typedef struct {
    int        idx;
    EzTexture *title;
    EzTexture *disc;
} SelectRowTex;

typedef struct {
    int             cursor;                  /* index into db->entries */
    int             tier;                    /* the tier the cursor sits on */
    /* The note-order option, cycled IN SELECT the way the game's first-page
     * option is (the per-mode rings absorbed from the thirteen input
     * handlers - ez2_order_option_next). Travels with the select state so a
     * session keeps the player's choice from stage to stage, exactly as the
     * game's global does. */
    int             order;                   /* ez2_order_option */
    /* THE CATEGORY STRIP (drawGenreStrip @0x432200 / the pager m4445c0).
     * `cat` is the game's f_bc57c, `strip_scroll` its eased f_bc584 - a
     * 4700-unit ring of 47 banks, art Sortimage\category_01..47. Stepping a
     * category reseeds the page from song.bin's own group lists
     * (ez2_songdb_category_view - m435070's rule). */
    int             cat;
    float           strip_scroll;
    /* 47 banks from the table, plus the port's own CUSTOM bank after them
     * when user songs are on (usersongs.h): a label rendered in the strip's
     * style, since there is no 48th Sortimage. `ncat` is the ring's size. */
    EzTexture      *catart[EZ2_SONGDB_GROUPS];
    int             ncat;
    int             cat_tried;
    /* THE VERSION BADGE under the focused song's name - ani_Version.str
     * (m_be8d8), its cell 1 the 128x16 Version\version_%02d plate the row's
     * version index picks (songselectpage.cpp:77, m439f00), re-armed per
     * wheel step and held from frame 0x78 once done. The index is the
     * song.bin record's kind byte (0..18 = 1ST TRAX .. FINAL EX). A user
     * song wears a "CUSTOM SONG" plate rendered in the same style. */
    ez2_bga_clip   *verbadge;
    int             verbadge_for;
    int             verbadge_frame;
    /* THE TEXT LIST IS A TOGGLE, OFF BY DEFAULT ON THE GAME'S PAGE. The
     * keys modes' own select page has no text list at all - the disc art
     * carries the song's name, and the only list overlay in the original
     * is the RADIO stage list (@0x433980, keys 4/5, f_dc). The port's list
     * is kept as a convenience behind KEY3 - a port convention, flagged as
     * such - and stays always-on when the native layout is absent. */

    /* The list panel's cursor bar, eased the way drawListPanel @0x432f00
     * eases f_e8: a third of the gap per frame, snapping inside half a
     * pixel. Negative = not placed yet (snap on the first draw). */
    float           bar_y;
    ez2_song_chart  charts[EZ2_SONGDB_STEPS];
    int             chart_count;
    int             charts_for;              /* which cursor `charts` describes */

    /* THE TITLE IS A PICTURE, NOT A STRING. Twelve of the thirteen song.bin
     * tables leave the name field empty, and the reason is that song select
     * never reads it: its preload loop @0x4361a0 formats the table KEY into
     * `system\songname\%s.bmp` (@0x48cfb8) and loads that. The same key also
     * feeds the disc art (`system\discsmall\%s.bmp`, @0x48cfd0) and the
     * ranking reader (@0x430cf0), which is what proves all three are keyed
     * alike.
     *
     * The original loads all of them up front - it has a cabinet's worth of
     * memory and one screen to fill. This caches the visible WINDOW keyed by
     * entry index, so the wheel shows every row's picture while a scroll
     * step costs one load, not ten. */
    SelectRowTex    rowtex[SELECT_CACHE];

    /* THE BIG DISC. The layout's ring at (454,230) - TT_DiscCur.str's own
     * position - frames the cursor song's `system\disc\<key>[-tier]`
     * artwork, 256x256, with the cursor clip animating over it. */
    EzTexture      *bigdisc;
    int             bigdisc_for;             /* which cursor / tier it shows */
    int             bigdisc_tier;
    /* The suffixless (NM) disc art - the face the swing shows below 180
     * degrees (m431ae0's f_104[0]); NULL when the tier IS NM and bigdisc
     * already is that face. */
    EzTexture      *bigdisc_nm;
    /* THE FOCUSED DISC'S SWING (m431ae0 @0x431ae0): reaching full scale on a
     * new entry latches it with angle 0 and step -30; changing the
     * difficulty retargets a spring that rests at 0 / 360 / 720 / 1080 full
     * turns for NM / HD / SHD / EX (step = rest gap / 6 per frame, art
     * flipping to the tier's own past 180). sw_diff is the game's f_f4 art
     * index: NM 0, HD 1, SHD 3, EX 4. */
    int             sw_for;                  /* f_f0 - the latched entry */
    int             sw_diff;                 /* f_f4 */
    float           sw_angle;                /* f_fc, degrees */
    float           sw_step;                 /* f_100 */
    /* The carousel's shared art (m431ae0 @0x431ae0): the disc base under
     * every entry, and the ring drawn 3px larger over it. Loaded lazily. */
    EzTexture      *discmask;                /* system\disc\disc-mask.bmp */
    EzTexture      *shapemask;               /* system\disc\shape_mask.bmp */
    /* The scroll cursor pair (m4394e0's tail): o_scrollcusor + _m shadow,
     * riding the wheel fraction at x=12, y = frac*3 + 110. */
    EzTexture      *scrollcur, *scrollcur_m;
    /* THE SONG-NAME RAIL (m438d30 @0x438d30): the backing strip it draws at
     * (0,64) stretched to 490 tall, and the Selectcursor.str highlight it
     * ticks over it. The plates themselves are the rowtex cache's titles. */
    /* CV2MIX'S OWN PAGE (m4391b0 @0x4391b0 through m4324b0 @0x4324b0): the
     * BackPanel pair every entry sits on, and the ten level digits. */
    EzTexture      *cv2_panel, *cv2_panel_m;
    EzTexture      *cv2_lv[10];
    int             cv2_tried;
    /* The "uses keys" panel's mask and its three per-mode plates. */
    EzTexture      *ukey_mask, *ukey[3];
    int             ukey_tried, ukey_fade;
    EzTexture      *railstrip;               /* SongSelect\VF\b_mask_2.bmp */
    ez2_bga_clip   *railcursor;              /* SongSelect\VF\Selectcursor.str */
    /* THE DIFFICULTY PANEL - drawLevels @0x4343b0 (src/songselect.cpp).
     * It is drawn on EVERY tick and parked 512px above the screen until a
     * song is taken; `lv_slide` is its f_c0470, eased toward 512 in state 5
     * and 0 on the wheel, and `lv_curx` its f_c0474, the cursor's column at
     * (g_4abd14 - 1) * 80. */
    EzTexture      *lvgrad;                  /* largeLvFont\level_sel_Grad */
    EzTexture      *lvtop;                   /* largeLvFont\Level_top_font */
    EzTexture      *lvbig[24];               /* LargeLvFont\Level_%02d.bmp */
    ez2_bga_clip   *lvcursor;                /* LargeLvFont\levelcursor.str */
    /* And m4394e0's own small cursor over the four 64x32 plates, whose
     * column is (g_4abd14 - 1) * 46 - the f_c047c ease. */
    ez2_bga_clip   *lvcursor2;               /* Lvfont\levelcursor2.str */
    float           lv_slide;
    float           lv_curx;
    float           lv_curx2;
    int             carousel_tried;
    /* The BPM readout's glyphs (m434080 @0x434080): digits 0..9, the point
     * at [10], the range dash at [11] - bpm_00..bpm_11. */
    EzTexture      *bpmglyph[12];
    int             bpm_tried;
    /* The difficulty plates (drawDifficulty @0x432930): the 64x32 level bar
     * ALV_00..ALV_20 with its _m shadow pair, and the single alv_23 pair
     * for any level at or past 0x15. */
    EzTexture      *lv_bar[21], *lv_shadow[21];
    EzTexture      *lv23_bar, *lv23_shadow;
    int             lv_tried;
    /* The in-select RANKING TABLE (drawRankTable @0x432bb0): the Rank panel
     * pair, the 48 srf glyph sheets - the order is the sheet set's own,
     * A..Z, 0..9, then the punctuation row (verifiable against the table at
     * 0x4abd18) - so letters sit at [0..25] and a score digit d at [26+d],
     * which is exactly why the original's score loop indexes its second
     * carved window with the bare digit.
     *
     * TWO TABLES, ONE PER PAGE KIND. The radio wheel's drawRankTable(120,
     * 89) shows `ranktab`: loadRankingFile @0x431420 reads
     * `system\ranking\ranking_<mode>_<channel>.bin` (1188 bytes, eight rows
     * shown), which the ranking screen writes at a course's end (m4570a0
     * @0x4570a0, only when g_1b2f024 == 0). The keys pages'
     * drawCourseRankTable(577, 152) shows `songrank`: the chart's own
     * five-row `sound\rank_<mode>_<song><tier>.bin`, read per row and tier
     * by the ctor (songselectctor.cpp:843 -> m430cf0 @0x430cf0) and WRITTEN
     * BY THE NAME ENTRY (m456b20 @0x456b20). The port used to show the
     * first table on both page kinds, and nothing ever writes it for a keys
     * song - so a score you had just entered never appeared (the owner,
     * 2026-09-03). */
    EzTexture      *rankpanel, *rankpanel_m;
    EzTexture      *rankglyph[48];
    signed char     rankmap[128];
    int             rank_tried;
    ez2_mode_ranking ranktab;
    int             rank_for;                /* which cursor it holds; -1 */
    ez2_ranking     songrank;                /* the keys pages' five rows */
    int             songrank_for;            /* cursor it holds; -1 */
    int             songrank_tier;           /* and the tier */
    /* THE OPTION LAYER - f_20c6bc @0x20c6bc, toggled by FX1. While it is up
     * FX2/FX3/FX4 are the three player options instead of the category
     * pager; the counters are the game's own (cardreader/03). */
    /* f_20c6bc: 0 CLOSED, 1 category one, 2 category two. FX1 steps it and
       the THIRD press closes - update2 @0x446540's non-Ruby arm is
       `if (f_20c6bc == 2) f_20c6bc = 0; else f_20c6bc++`, and RubyMix's own
       arm closes at 1 instead, so that mode has a single page. The same
       press also flips g_37dced4 in the per-mode handler
       (`if (getState(6) == 2 && f_20c6bc >= 1) { g_37dced4++; if (== 2) =
       0; }`), which is the READOUT page - so page = opt_page - 1 and the two
       counters move together. This was modelled as a bool, which is why
       category two could not be reached. */
    int             opt_page;
    /* The five counters the panel's four rows read, named for the globals
       songselectinput.cpp:638 seeds them from. One per row per page, plus
       the note arrangement which is `order`. */
    int             opt_a4;    /* g_37dcea4, 0..0xb - page one, row 5 */
    int             opt_c8;    /* g_37dcec8, 0..3   - page two, row 4 */
    int             opt_ee4;   /* g_37dcee4, 0..3   - page two, row 5 */
    int             opt_auto;  /* g_37dcee8, 0..3   - the auto assist */
    int             opt_bga;   /* g_37dced0, 0..2   - page two, row 6 */
    /* THE PANEL ITSELF and the slide that brings it on. update2 @0x446540
       moves f_20c6c0 by +-50 a frame, clamped to [0, 511], toward 511 while
       the layer is up; update @0x443380 then draws the effector panel at
       (511 - slide, 0) and the style panel at (833 - slide, 317) through
       their charts' own f214/f218 origin. At slide 0 both sit off the right
       edge of a 640-wide screen, which is what makes it a slide-in. */
    ez2_bga_clip   *optpanel;                /* m_20cb10, EffectPanel.str */
    ez2_bga_clip   *stylepanel;              /* m_c05a8, STYLE_SELECT.str */
    int             optpanel_tried;
    int             optpanel_key;            /* page + all three indices */
    int             stylepanel_at;           /* frame the style chart restarted */
    int             stylepanel_style;        /* which style its row 2 shows */
    /* THE RANKING PANEL'S OWN EASE - g_1b2eb74 toggles it (FX4), and
       update2 @0x446540 runs the slide and the fade off that flag. */
    /* 2P'S OWN OPTIONS, and why they are not the same fields as 1P's above.
     *
     * The option layer above is the ORIGINAL's, reconstructed: FX1 toggles
     * it and FX2/FX3/FX4 step the counters (update2 @0x446540,
     * input5KeyMix @0x43ff00). The effector row is 1P's hardware - the
     * cabinet has one, on 1P's side - so as faithfully reconstructed, that
     * layer is reachable by 1P and nobody else, and in a two-player credit
     * both sides then play on 1P's choices.
     *
     * These are the port's addition, not a correction of the original: 2P
     * gets their own set through the panel, opened with the same
     * START + KEY3 on their own bank that opens the in-play one. 1P's path
     * is untouched. */
    int             p2_joined;      /* 2P has touched their panel */
    /* THE TWO SETS THE SCREEN IS FILLING IN. `opts[0]` starts as the command
     * line's and takes 1P's panel choices; `opts[1]` starts UNSET and takes
     * 2P's, so every field 2P never touched still says "follow 1P" when
     * play_chart resolves the pair. The counters below are what the panel
     * DRAWS - the game's own g_37dc* - and these are what a stage is told. */
    ez2_player_opts opts[EZ2_PLAYERS];
    /* 2P's own copy of the ORIGINAL's panel: a second EffectPanel.str with
     * 2P's counters bound to its four cells. A second clip rather than one
     * drawn twice, because the cell textures are bound INTO the clip - one
     * clip cannot show two players' values in the same frame. */
    ez2_bga_clip   *optpanel2;
    int             optpanel2_key;
    float           p2_opt_slide;
    int             p2_opt_page;
    int             p2_order;
    int             p2_a4, p2_c8, p2_ee4, p2_bga;

    int             rank_on;      /* g_1b2eb74 */
    float           rank_slide;   /* f_20c69c, 0 .. 213 */
    float           rank_ramp;    /* f_20c6a0, 0 .. 300 - shapes the slide */
    int             rank_bright;  /* f_20c698, 0 .. 255 */
    float           opt_slide;               /* f_20c6c0 */
    ez2_bga_clip   *disccur;                 /* system\SongSelect\TT_DiscCur.str */
    unsigned        disccur_frame;
} SelectState;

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
static void strip_variant(char *sw)
{
    size_t n = strlen(sw);
    size_t k;

    for (k = 3; k <= 5; k++)
        if (n >= k && sw[n - k] == '-') {
            sw[n - k] = 0;
            return;
        }
}

static void select_title_path(const char *mode_name, const ez2_song_entry *e,
                              char *out, size_t n)
{
    /* A user-song package carries its own plate (usersongs.h); the loader
     * takes the literal path. */
    if (ez2_usersongs_asset(e->key, "Songname", out, n))
        return;
    if (mode_name && strncmp(mode_name, "CV2", 3) == 0) {
        char stem[160];

        snprintf(stem, sizeof stem, "%s", e->name[0] ? e->name : e->key);
        strip_variant(stem);
        snprintf(out, n, "system\\CV2Mix\\SongName\\%s.bmp", stem);
        return;
    }
    snprintf(out, n, "system\\songname\\%s.bmp", e->key);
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
    snprintf(out, n, "system\\discsmall\\%s.bmp", e->key);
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

static void select_free(SelectState *st)
{
    int i;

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
        for (cv = 0; cv < 10; cv++)
            if (st->cv2_lv[cv]) { ezTextureFree(st->cv2_lv[cv]); st->cv2_lv[cv] = 0; }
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
        for (k = 0; k < EZ2_SONGDB_GROUPS; k++)
            if (st->catart[k]) {
                ezTextureFree(st->catart[k]);
                st->catart[k] = 0;
            }
        if (st->verbadge) { ez2_bga_clip_free(st->verbadge); st->verbadge = 0; }
        st->verbadge_for = -1;
        for (k = 0; k < 48; k++)
            if (st->rankglyph[k]) {
                ezTextureFree(st->rankglyph[k]);
                st->rankglyph[k] = 0;
            }
        if (st->rankpanel)   { ezTextureFree(st->rankpanel);   st->rankpanel = 0; }
        if (st->rankpanel_m) { ezTextureFree(st->rankpanel_m); st->rankpanel_m = 0; }
    }
    st->bpm_tried = 0;
    st->lv_tried = 0;
    st->cat_tried = 0;
    st->rank_tried = 0;
    st->rank_for = -1;
    st->songrank_for = -1;
    ez2_bga_clip_free(st->disccur);
    st->disccur = 0;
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
 * clip can take it as a texture path like any other. 0 for a shipped song. */
static int custom_version_plate(const char *key, char *out, size_t n)
{
    static int made;                 /* 0 untried, 1 written, -1 cannot */
    static char path[2048];
    char font[1024], dir[2048];

    if (!ez2_usersongs_dir(key, dir, sizeof dir))
        return 0;
    /* the manifest's own plate first: version_19, rendered at the window's
     * scale like the nineteen before it (text/manifest.ini) */
    if (ez2_textspec_has("system/SongSelect/Version/version_19.abm")) {
        snprintf(out, n, "system\\SongSelect\\Version\\version_19.bmp");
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

static void select_refresh(SelectState *st, const ez2_songdb *db,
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
    /* NEAREST THE CURSOR FIRST, AND THREE ROWS A FRAME. A page fill - the
     * screen's entry, every category switch - used to load every wanted
     * row in one frame: two textures each, ten or more rows, sixty
     * milliseconds with the HD pack, a hitch a player feels on every
     * switch (the owner, 2026-09-05). The rows load over a few frames now,
     * the ones the eye is on first; a row still to come draws its art a
     * frame or two late on a wheel that is sliding anyway. */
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
        int loaded = 0;

    /* ONE ROW A FRAME. Three a frame was fine at a millisecond a load; on
     * the cabinet a plate is rasterised and a disc decoded at several
     * milliseconds each inside a 16.7 ms frame that already spends four,
     * and a category change - every visible row new at once - dropped
     * frames "for a second or so" (the owner, 2026-09-05). The rows load
     * nearest the cursor first, so the centre fills within a few frames. */
    for (k = 0; k < nwant && loaded < 1; k++) {
        SelectRowTex *r;
        char path[512];

        if (select_row_find(st, want[k]))
            continue;
        r = select_row_find(st, -1);
        if (r == 0)
            break;            /* unreachable: the eviction freed the room */
        loaded++;
        r->idx = want[k];
        select_title_path(mode_name, &db->entries[want[k]], path, sizeof path);
        r->title = ezTextureLoad(path);
        if (select_disc_path(mode_name, &db->entries[want[k]], path,
                             sizeof path))
            r->disc = ezTextureLoad(path);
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
        static const char *const kSuffix[] = { "", "-hd", "-shd", "-ex" };
        char rel[300], full[2048];
        int t = st->tier >= 0 && st->tier < 4 ? st->tier : 0;

        if (st->bigdisc) { ezTextureFree(st->bigdisc); st->bigdisc = 0; }
        snprintf(rel, sizeof rel, "system\\disc\\%s%s.abm",
                 db->entries[st->cursor].key, kSuffix[t]);
        if (ez2_usersongs_asset(db->entries[st->cursor].key, "Disc", full, sizeof full)) {
            /* one disc for every tier of a package */
        } else if (!ez2_vfs_resolve(root, rel, full, sizeof full)) {
            snprintf(rel, sizeof rel, "system\\disc\\%s.abm",
                     db->entries[st->cursor].key);
            if (!ez2_vfs_resolve(root, rel, full, sizeof full))
                full[0] = 0;
        }
        if (full[0])
            st->bigdisc = ezTextureLoad(full);
        /* And the NM face for the swing's under-180 half, when the selected
         * tier is not already it. */
        if (st->bigdisc_nm) { ezTextureFree(st->bigdisc_nm); st->bigdisc_nm = 0; }
        if (t != 0) {
            snprintf(rel, sizeof rel, "system\\disc\\%s.abm",
                     db->entries[st->cursor].key);
            if (ez2_usersongs_asset(db->entries[st->cursor].key, "Disc", full, sizeof full) ||
                ez2_vfs_resolve(root, rel, full, sizeof full))
                st->bigdisc_nm = ezTextureLoad(full);
        }
        st->bigdisc_for = st->cursor;
        st->bigdisc_tier = st->tier;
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
    if (!st->disccur) {
        char full[2048];
        if (ez2_vfs_resolve(root, "system\\SongSelect\\TT_DiscCur.str", full, sizeof full))
            st->disccur = ez2_bga_clip_open(full);
    }
    if (!st->verbadge) {
        char full[2048];
        if (ez2_vfs_resolve(root, "system\\SongSelect\\Version\\ani_Version.str", full, sizeof full))
            st->verbadge = ez2_bga_clip_open(full);
        st->verbadge_for = -1;
    }
    if (st->verbadge && st->cursor >= 0 && st->cursor < db->count &&
        st->verbadge_for != st->cursor) {
        const ez2_song_entry *e = &db->entries[st->cursor];
        char plate[2048];
        int kind = e->kind >= 0 && e->kind <= 18 ? e->kind : 0;

        if (!custom_version_plate(e->key, plate, sizeof plate))
            snprintf(plate, sizeof plate,
                     "System\\SongSelect\\Version\\version_%02d.bmp", kind);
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

    /* Keep the cursor on a tier this song actually has. */
    for (i = 0; i < st->chart_count; i++)
        if (st->charts[i].tier == st->tier)
            return;
    st->tier = st->chart_count ? st->charts[0].tier : 0;
}

/* ---- screen transitions ---------------------------------------------------
 *
 * The game fades whole screens through KGraphics::setFade @0x40b080 - a
 * full-screen rect under ZERO/SRCALPHA, so the frame is MULTIPLIED by
 * level/255: 255 is untouched, 0 is black. Drawn with the seam's own
 * pieces, last, over everything the frame holds. */
#define FADE_IN_FRAMES  12
#define FADE_OUT_FRAMES 10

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
 * One static pacer serves every passive screen in turn; the play loop is
 * deliberately unpaced (see play_chart) and does not call this. --fast
 * keeps every frame and skips the wait, as the title already did. */
static int g_pace_fast;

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
 * thrown away, THEN the tick's movement is added; the handlers test the
 * total against their threshold every tick and never reset it. Each screen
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
static int menu_events(EzInputEvent *ev, int cap, int limit, int thresh)
{
    static int acc[EZ_TT_COUNT];
    int n = ezInputEvents(ev, cap);
    int tt;

    for (tt = 0; tt < EZ_TT_COUNT; tt++) {
        int d = ezAnalogDelta(tt);
        int ch = 0;

        if (!ezAnalogBound(tt) || ezAnalogVirtual(tt))
            continue;
        if (limit <= 0 || thresh <= 0) {
            acc[tt] = 0;
            continue;
        }
        if (d > 64 || d < -64)
            d = 0;
        if (acc[tt] > limit || acc[tt] < -limit)
            acc[tt] = 0;
        acc[tt] += d;
        if (acc[tt] > thresh)
            ch = tt == EZ_TT_P2 ? EZ_IN_P2_SCRATCH_UP : EZ_IN_SCRATCH_UP;
        else if (acc[tt] < -thresh)
            ch = tt == EZ_TT_P2 ? EZ_IN_P2_SCRATCH_DOWN : EZ_IN_SCRATCH_DOWN;
        if (ch) {
            if (n < cap) {
                ev[n].channel = ch;
                ev[n].down    = 1;
                ev[n].time_ms = ezTimeMs();
                n++;
            }
        }
    }
    return n;
}

/* The screens' limits and thresholds, from the ctors and handlers named
 * above. TT_NONE is a screen the original never reads the total on. */
#define TT_NONE          0, 0
#define TT_MODE_SELECT   0x14, 0x14
#define TT_SONG_SELECT   10, 10
#define TT_NAME_ENTRY    5, 5

static void frame_pace(void)
{
    static const unsigned int budget[3] = { 17, 17, 16 };
    static unsigned int last_end;
    static int slot;
    unsigned int now;

    /* The pacer runs UNDER VSYNC TOO. It stood down for one build on the
     * thought that a sleep on top of a blocking swap could cost a refresh -
     * and on a 240 Hz screen every paced screen then ran at 240, four times
     * too fast (the owner, at home, 2026-09-05). The swap paces to the
     * screen's rate; this paces to the game's 60; both must hold. On a 60 Hz
     * screen the two agree: `last_end` is taken after the sleep, so the
     * swap's wait is inside the measured frame and the next sleep is
     * nothing. */
    if (!g_pace_fast) {
        now = ezTimeMs();
        if (last_end != 0 && now - last_end < budget[slot])
            ezSleepMs(budget[slot] - (now - last_end));
        last_end = ezTimeMs();
    }
    slot = (slot + 2) % 3;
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
    if (ez2_vfs_resolve(root, "system\\Common\\coin0.ssf", path, sizeof path))
        p->coin0 = ezSoundLoad(path);
    if (ez2_vfs_resolve(root, "system\\Common\\coin1.ssf", path, sizeof path))
        p->coin1 = ezSoundLoad(path);
}

static void credit_plate_free(void)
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

static void credit_plate_draw(const char *root)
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
 * turns the bump into coin0/coin1. Screens call this on their events. */
static void credit_pump(const EzInputEvent *ev, int nev)
{
    int k, snd;

    for (k = 0; k < nev; k++) {
        if (!ev[k].down)
            continue;
        if (ev[k].channel == EZ_IN_COIN)
            ez2_credit_coin(&g_credit);
        else if (ev[k].channel == EZ_IN_SERVICE)
            ez2_credit_service(&g_credit);
    }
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
static int read_bookkeeping_coins(const char *root)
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

static void draw_fade(int level)
{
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

/* One screen's fade state: entering for the first FADE_IN_FRAMES, leaving
 * for FADE_OUT_FRAMES once something called fade_leave. */
typedef struct {
    int leave_at;                  /* frame the screen decided to end, or -1 */
    int in_frames, out_frames;     /* 0 = the defaults above; a ScrFader's own
                                      step is 256/step frames (@0x450420) */
} Fade;

static void fade_reset(Fade *f) { f->leave_at = -1; f->in_frames = 0; f->out_frames = 0; }
static int fade_in_len(const Fade *f) { return f->in_frames > 0 ? f->in_frames : FADE_IN_FRAMES; }
static int fade_out_len(const Fade *f) { return f->out_frames > 0 ? f->out_frames : FADE_OUT_FRAMES; }

static void fade_leave(Fade *f, int frame)
{
    if (f->leave_at < 0)
        f->leave_at = frame;
}

static int fade_gone(const Fade *f, int frame)
{
    return f->leave_at >= 0 && frame - f->leave_at >= fade_out_len(f);
}

static int fade_level(const Fade *f, int frame)
{
    int lv = 255;

    if (frame < fade_in_len(f))
        lv = 255 * frame / fade_in_len(f);
    if (f->leave_at >= 0) {
        int out = 255 - 255 * (frame - f->leave_at) / fade_out_len(f);

        if (out < lv)
            lv = out;
    }
    return lv;
}

/* One textured blit with the state the seam needs around it. Mode 0 is
 * texture MODULATE diffuse on both colour and alpha - the plain blit, and
 * the one that honours the colour key .abm uses in place of an alpha
 * channel. The seam's state is persistent, so the bind is undone or the
 * next ezDrawText paints with it. */
static void draw_texture(EzTexture *t, float x, float y, float w, float h,
                         unsigned int color)
{
    ezSetCombiner(0);
    ezBindTexture(0, t);
    ezDrawTex(t, x, y, w, h, color);
    ezBindTexture(0, 0);
}

/* KGraphics::m404250 @0x404250 (wip/rotdraw.cpp, decoded): the draw family's
 * rotated member - the quad turns about its own CENTRE, the angle in
 * DEGREES, corners (+-w/2, +-h/2) through the standard rotation. The
 * original emits a strip v0..v3 = BL, TL, BR, TR; ezDrawQuad wants the round
 * order TL, TR, BR, BL, so the same corners are handed over re-ordered. */
static void draw_texture_rot(EzTexture *t, float x, float y, float w, float h,
                             float angle, unsigned int color)
{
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
            snprintf(p, sizeof p, "System\\SongSelect\\bpm\\bpm_%02d.bmp", k);
            st->bpmglyph[k] = ezTextureLoad(p);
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
static void order_by_allsong(const char *root, const char *mode_name,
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
static void seed_page(const ez2_songdb *full, int cat, ez2_songdb *page)
{
    int *view = 0;
    int n = 0, i;

    free(page->entries);
    memset(page, 0, sizeof *page);
    if (full->count <= 0)
        return;
    view = (int *)malloc((size_t)full->count * sizeof *view);
    if (view)
        n = ez2_songdb_category_view(full, cat, view, full->count);
    page->entries = (ez2_song_entry *)
        calloc((size_t)(n > 0 ? n : full->count), sizeof *page->entries);
    if (!page->entries) { free(view); return; }
    if (n > 0) {
        for (i = 0; i < n; i++)
            page->entries[i] = full->entries[view[i]];
        page->count = n;
    } else if (cat < 0 || cat >= EZ2_SONGDB_GROUPS) {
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

/* The category strip - drawGenreStrip @0x432200: the 47 banks on a
 * 4700-unit ring, each at x = pos*0.45 + 10, y = 58, natural size under
 * blend 2,2 - the current one in the select's own bright cyan, the rest in
 * the dim blue. */
static void draw_cat_strip(SelectState *st)
{
    int i;

    if (!st->cat_tried) {
        char p[64];

        st->cat_tried = 1;
        st->ncat = ez2_usersongs_root() ? EZ2_SONGDB_GROUPS : EZ2_SONGDB_CATEGORIES;
        for (i = 0; i < EZ2_SONGDB_CATEGORIES; i++) {
            snprintf(p, sizeof p,
                     "System\\SongSelect\\Sortimage\\category_%02d.bmp", i + 1);
            st->catart[i] = ezTextureLoad(p);
        }
        /* the CUSTOM bank's label, in the Sortimage style - measured off the
         * shipped ones: 128x16, a LIGHT geometric sans, centred on x=62,
         * eleven-pixel capitals sitting on row 13, white for the strip's
         * tint (ttf.h's light face: Fira Sans Light) */
        /* ...and no wider than the widest shipped label ("1.5-2.0", 35 px),
         * condensed to fit as those are, so it keeps its neighbours' room */
        if (st->ncat > EZ2_SONGDB_CATEGORIES) {
            /* the manifest's own plate first (text/manifest.ini,
             * category_48 - rendered at the window's scale like the 47
             * before it); the once-rendered bitmap only without a manifest */
            st->catart[EZ2_SONGDB_CATEGORIES] =
                ezTextureLoad("System\\SongSelect\\Sortimage\\category_48.bmp");
            if (!st->catart[EZ2_SONGDB_CATEGORIES])
                st->catart[EZ2_SONGDB_CATEGORIES] =
                    label_texture("CUSTOM", 128, 16, 62, 13, 11.0f, 1, 0xffffff, 1, 35);
        }
    }
    ezSetBlend(2, 2);
    for (i = 0; i < st->ncat; i++) {
        float ring = (float)st->ncat * 100.0f;
        float pos = (float)i * 100.0f - st->strip_scroll;

        if (pos > ring / 2)
            pos -= ring;
        if (-ring / 2 > pos)
            pos += ring;
        if (2500.0f > pos && pos > -1500.0f && st->catart[i])
            draw_texture(st->catart[i], pos * 0.45f + 10.0f, 58.0f,
                         0.0f, 0.0f,
                         i == st->cat ? 0xff46e1ffu : 0xff1e4678u);
    }
    ezSetBlend(5, 6);
}

/* The strip's ease - m4445c0's tail: a third of the ring-shortest way per
 * tick, snapping in the one-unit bands at zero and at the seam, then the
 * rewrap into [0, 4700]. */
static void ease_cat_strip(SelectState *st)
{
    float ring = (float)(st->ncat ? st->ncat : EZ2_SONGDB_CATEGORIES) * 100.0f;
    float target = (float)st->cat * 100.0f;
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
                             int phase, int frames)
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
        draw_texture(st->lvgrad, -5.0f, 157.0f - off, 645.0f, 0.0f, 0xffffffff);
    }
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
                     k == st->tier ? 0xff46e1ff : 0xffffffff);
    }

    if (st->lvcursor && ez2_bga_clip_frames(st->lvcursor) > 0)
        ez2_bga_clip_draw_at(st->lvcursor,
                             frames % ez2_bga_clip_frames(st->lvcursor),
                             st->lv_curx + 193.0f, 257.0f - off);
    ezSetBlend(5, 6);
}

static void draw_difficulty_plate(SelectState *st, int level, float x, float y,
                                  int lit)
{
    EzTexture *bar, *shadow;
    unsigned tint = lit ? 0xff46e1ffu : 0xdcdcdcdcu;

    if (!st->lv_tried) {
        char p[64];
        int  k;

        st->lv_tried = 1;
        for (k = 0; k < 21; k++) {
            snprintf(p, sizeof p, "System\\SongSelect\\lvfont\\ALV_%02d.bmp", k);
            st->lv_bar[k] = ezTextureLoad(p);
            snprintf(p, sizeof p, "System\\SongSelect\\lvfont\\ALV_%02d_m.bmp", k);
            st->lv_shadow[k] = ezTextureLoad(p);
        }
        st->lv23_bar = ezTextureLoad("system\\songselect\\lvfont\\alv_23.bmp");
        st->lv23_shadow =
            ezTextureLoad("system\\songselect\\lvfont\\alv_23_m.bmp");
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
static void select_songrank(SelectState *st, const char *root)
{
    int i;

    if (st->songrank_for == st->cursor && st->songrank_tier == st->tier)
        return;
    ez2_ranking_defaults(&st->songrank);
    for (i = 0; i < st->chart_count; i++) {
        if (st->charts[i].tier == st->tier) {
            ez2_chart_id id;

            if (ez2_chart_id_parse(st->charts[i].path, &id) && id.stem[0]) {
                ez2_ranking_load(root, ez2_mode_name(id.mode), id.stem,
                                 (int)id.tier, &st->songrank);
                ez2_ranking_sort(&st->songrank);
            }
            break;
        }
    }
    st->songrank_for = st->cursor;
    st->songrank_tier = st->tier;
}

/* `five` is the keys pages' table (five rows, ez2_ranking); NULL draws
 * `st->ranktab`, the radio wheel's. */
static void draw_rank_table(SelectState *st, float x, float y,
                            float dx, int bright, int rows,
                            const ez2_ranking *five)
{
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
            ezTextureLoad("System\\SongSelect\\Rank\\p_Rank_panel_mask.bmp");
        st->rankpanel =
            ezTextureLoad("System\\SongSelect\\Rank\\p_Rank_panel.bmp");
        for (i = 0; i < 128; i++)
            st->rankmap[i] = -1;
        for (i = 0; i < 48 && order[i]; i++) {
            snprintf(p, sizeof p,
                     "System\\SongSelect\\rank\\font\\srf_%02d.bmp", i);
            st->rankglyph[i] = ezTextureLoad(p);
            st->rankmap[(unsigned char)order[i]] = (signed char)i;
        }
    }

    ezSetBlend(9, 6);
    if (st->rankpanel_m)
        draw_texture(st->rankpanel_m, x - 72.0f - 41.0f + dx, y - 21.0f,
                     0.0f, 0.0f, col);
    ezSetBlend(2, 2);
    if (st->rankpanel)
        draw_texture(st->rankpanel, x - 72.0f - 41.0f + dx, y - 21.0f,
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
                             wx - 41.0f + dx, ry + 17.0f, 16.0f, 16.0f,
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
                                 (wx - 55.0f) - 41.0f + dx, y + 31.0f,
                                 16.0f, 16.0f, col);
                wx += 8.0f;
                div = div / 10;
            }
        }
        wx = cx;
        y += 37.0f;
    }
    ezSetBlend(5, 6);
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
    float p1_opt_dx;   /* 1P's whole option layer, panel and preview */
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
            st->cv2_panel = ezTextureLoad(
                "system\\CV2Mix\\Targetname\\0-BackPanel.bmp");
            st->cv2_panel_m = ezTextureLoad(
                "system\\CV2Mix\\Targetname\\0-BackPanel_mask.bmp");
            for (lv = 0; lv < 10; lv++) {
                char lp[256];

                snprintf(lp, sizeof lp,
                         "System\\CV2Mix\\modeselect\\Lvfont\\lv_%02d.bmp",
                         lv);
                st->cv2_lv[lv] = ezTextureLoad(lp);
            }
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
        if (layout && ez2_bga_clip_frames(layout) > 0)
            ez2_bga_clip_draw(layout, frames % ez2_bga_clip_frames(layout));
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

        /* THE OPTION PANEL'S SLIDE - update2 @0x446540's own step: +-50 a
         * frame toward 511 while the layer is up and toward 0 while it is
         * down, clamped at both ends. Nothing eases it; the game moves it
         * in flat 50-pixel jumps, which is ten frames end to end. */
        if (st->opt_page >= 1) {
            st->opt_slide += 50.0f;
            if (st->opt_slide >= 511.0f)
                st->opt_slide = 511.0f;
        } else {
            st->opt_slide -= 50.0f;
            if (st->opt_slide <= 0.0f)
                st->opt_slide = 0.0f;
        }
        /* 2P's layer eases exactly as 1P's does above - the same 50 a frame
         * to the same 511. */
        if (st->p2_opt_page >= 1) {
            st->p2_opt_slide += 50.0f;
            if (st->p2_opt_slide >= 511.0f)
                {
            const char *sl = getenv("EZ2_PANEL_SLIDE");
            st->p2_opt_slide = sl ? (float)atof(sl) : 511.0f;
        }
        } else {
            st->p2_opt_slide -= 50.0f;
            if (st->p2_opt_slide <= 0.0f)
                st->p2_opt_slide = 0.0f;
        }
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
                                  ? "system\\SongSelect\\Effector\\EffectPanel_catch.str"
                                : ez2_mode_from_name(mode_name) == EZ2_MODE_RUBY
                                  ? "system\\SongSelect\\Effector\\EffectPanel_Ruby.str"
                                  : "system\\SongSelect\\Effector\\EffectPanel.str",
                                op, sizeof op))
                st->optpanel = ez2_bga_clip_open(op);
            /* The same file again for 2P - see the struct's note on why it
             * cannot be the same clip. */
            if (ez2_vfs_resolve(root,
                                ez2_mode_from_name(mode_name) == EZ2_MODE_CATCH
                                  ? "system\\SongSelect\\Effector\\EffectPanel_catch.str"
                                : ez2_mode_from_name(mode_name) == EZ2_MODE_RUBY
                                  ? "system\\SongSelect\\Effector\\EffectPanel_Ruby.str"
                                  : "system\\SongSelect\\Effector\\EffectPanel.str",
                                op, sizeof op))
                st->optpanel2 = ez2_bga_clip_open(op);
            if (ez2_vfs_resolve(root,
                                "system\\SongSelect\\StyleSelect\\STYLE_SELECT.str",
                                op, sizeof op))
                st->stylepanel = ez2_bga_clip_open(op);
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

        if (!st->carousel_tried) {
            st->carousel_tried = 1;
            st->discmask  = ezTextureLoad("system\\disc\\disc-mask.bmp");
            st->shapemask = ezTextureLoad("system\\disc\\shape_mask.bmp");
            st->scrollcur =
                ezTextureLoad("system\\SongSelect\\VF\\o_scrollcusor.bmp");
            st->scrollcur_m =
                ezTextureLoad("system\\SongSelect\\VF\\o_scrollcusor_m.bmp");
            /* The rail's backing strip (512x32, stretched to 490 tall) and
             * the highlight clip that marks the focused row - m438d30's
             * first two draws. */
            st->railstrip =
                ezTextureLoad("system\\SongSelect\\VF\\b_mask_2.bmp");
            {
                char rp[2048];
                int  lvi;

                if (ez2_vfs_resolve(root,
                                    "system\\SongSelect\\VF\\Selectcursor.str",
                                    rp, sizeof rp))
                    st->railcursor = ez2_bga_clip_open(rp);

                /* The difficulty panel's art, from the ctor's own manifest
                 * (@0x435390): an 8x128 gradient the draw stretches 645
                 * wide, the 512x64 NM/HD/SHD/EX caption, twenty-two 64x64
                 * level glyphs and the two cursor charts. The ctor loads
                 * Level_00..Level_21 in its loop and then OVERWRITES slot
                 * 21 with Level_23 - reproduced, because a level of 21
                 * draws the 23 glyph in the original too. */
                st->lvgrad = ezTextureLoad(
                    "system\\songselect\\largeLvFont\\level_sel_Grad.bmp");
                st->lvtop = ezTextureLoad(
                    "system\\songselect\\largeLvFont\\Level_top_font.bmp");
                for (lvi = 0; lvi < 22; lvi++) {
                    snprintf(rp, sizeof rp,
                             "System\\SongSelect\\LargeLvFont\\Level_%02d.bmp",
                             lvi);
                    st->lvbig[lvi] = ezTextureLoad(rp);
                }
                if (st->lvbig[21])
                    ezTextureFree(st->lvbig[21]);
                st->lvbig[21] = ezTextureLoad(
                    "system\\songselect\\LargeLvFont\\Level_23.bmp");
                if (ez2_vfs_resolve(root,
                        "system\\songselect\\LargeLvFont\\levelcursor.str",
                        rp, sizeof rp))
                    st->lvcursor = ez2_bga_clip_open(rp);
                if (ez2_vfs_resolve(root,
                        "system\\songselect\\Lvfont\\levelcursor2.str",
                        rp, sizeof rp))
                    st->lvcursor2 = ez2_bga_clip_open(rp);
            }
        }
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
            int k;

            if (st->railstrip) {
                ezSetBlend(9, 6);
                draw_texture(st->railstrip, 0.0f, 64.0f, 0.0f, 490.0f,
                             0xffffffff);
            }
            if (st->railcursor && ez2_bga_clip_frames(st->railcursor) > 0)
                ez2_bga_clip_draw(st->railcursor,
                                  frames % ez2_bga_clip_frames(st->railcursor));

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
                col = ((unsigned)r.bright << 24) | ((unsigned)r.bright << 16) |
                      ((unsigned)r.bright << 8) | (unsigned)r.bright;
                /* drawOne's own placement: the plate's top is the drawer's
                 * y plus half the texture's height plus 41. */
                draw_texture(rt->title, r.x,
                             r.y + (float)th * 0.5f + EZ2_SELECT_RAIL_DY,
                             (float)tw, (float)th, col);
            }
        }
        if (layout && ez2_bga_clip_frames(layout) > 0)
            ez2_bga_clip_draw(layout, frames % ez2_bga_clip_frames(layout));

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
                         "System\\SongSelect\\Stage\\TT_Stage_%d.bmp",
                         stage - 1);
                plate = ezTextureLoad(rel);
                plate_for = stage - 1;
            }
            if (plate) {
                ezSetCombiner(0);
                ezSetBlend(5, 6);
                draw_texture(plate, 138.0f, 35.0f, 0.0f, 0.0f, 0xffffffff);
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
                st->ukey_mask = ezTextureLoad(
                    "system\\SongSelect\\TT_UseKey2_panel_m.bmp");
                st->ukey[0] = ezTextureLoad(
                    "system\\SongSelect\\TT_UseKey2_panel.bmp");
                st->ukey[1] = ezTextureLoad(
                    "system\\SongSelect\\TT_UseKey_ruby_panel.bmp");
                st->ukey[2] = ezTextureLoad(
                    "system\\SongSelect\\TT_UseKey_catch_panel.bmp");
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

        /* The BPM readout, at the update tick's own coordinates - every
         * page arm calls m434080(235, 250, f84, ...). */
        if (st->cursor >= 0 && st->cursor < db->count) {
            const ez2_song_entry *ce = &db->entries[st->cursor];
            float lo = 0.0f, hi = 0.0f;
            int k;

            for (k = 0; k < EZ2_SONGDB_STEPS; k++)
                if (ce->steps[k].level > 0) {
                    lo = ce->steps[k].a;
                    hi = ce->steps[k].b;
                    break;
                }
            draw_bpm_readout(st, 235.0f, 250.0f, lo, hi);

            /* update @0x443380's cluster order is m434080, drawLevels,
             * drawCourseRankTable, m4394e0 - so the panel goes here, over
             * the BPM readout and UNDER the rank table and the plates. */
            draw_level_panel(st, ce, phase, frames);

            /* The four difficulty plates (m4394e0's row): one column per
             * tier with a chart, at the game's own 371/417/463/509 and
             * y = 362, the selected column lit. The layout clip carries the
             * NM/HD/SHD/EX captions these sit under. */
            {
                static const float kPlateX[4] =
                    { 371.0f, 417.0f, 463.0f, 509.0f };
                float t2 = (float)st->tier * 46.0f;   /* (g_4abd14 - 1) * 46 */

                for (k = 0; k < 4 && k < EZ2_SONGDB_STEPS; k++)
                    if (ce->steps[k].level > 0)
                        draw_difficulty_plate(st, ce->steps[k].level,
                                              kPlateX[k], 362.0f,
                                              k == st->tier);

                /* AND ITS CURSOR. m4394e0 eases f_c047c toward the column a
                 * third of the way per tick and puts levelcursor2.str at
                 * (f_c047c + 394, 387) - the marker that says which column
                 * B2/B4 are on while the wheel still has the focus. */
                st->lv_curx2 += (t2 - st->lv_curx2) * 0.33333334f;
                if (t2 - st->lv_curx2 < 0.5f && t2 - st->lv_curx2 > -0.5f)
                    st->lv_curx2 = t2;
                if (st->lvcursor2 && ez2_bga_clip_frames(st->lvcursor2) > 0)
                    ez2_bga_clip_draw_at(st->lvcursor2,
                        frames % ez2_bga_clip_frames(st->lvcursor2),
                        st->lv_curx2 + 394.0f, 387.0f);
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
        if (st->rank_bright > 0) {
            int radio = (ez2_mode_from_name(mode_name) >= EZ2_MODE_5RADIO &&
                         ez2_mode_from_name(mode_name) <= EZ2_MODE_14RADIO);

            if (radio)
                draw_rank_table(st, 120.0f, 89.0f,
                                st->rank_slide - 213.0f, st->rank_bright, 8,
                                0);
            else {
                select_songrank(st, root);
                draw_rank_table(st, 577.0f, 152.0f,
                                213.0f - st->rank_slide, st->rank_bright, 5,
                                &st->songrank);
            }
        }

        /* The scroll cursor on the layout's left rail track (m4394e0's
         * tail): the wheel fraction 0..100 - capped to 100 from 99.8 -
         * rides x=12, y = frac*3 + 110, the _m shadow under 9,6 and the
         * cursor under 2,2, both at natural size and angle 0. */
        {
            float frac = wheel->scroll / (float)wheel->count;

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
    /* 1P's panel is the ORIGINAL's, at the original's place - until a second
     * player exists, at which point the two need different edges and 1P's
     * takes the left. One player sees the reconstruction untouched; that is
     * the same rule the split scroll follows.
     *
     * THE STYLE PREVIEW MOVES WITH IT. STYLE_SELECT.str is part of this
     * layer - it is gated on the same `opt_slide` - but it is positioned
     * independently, at 833 - slide against the panel's 511 - slide. Shifting
     * only the panel left me a panel on the left with its skin preview still
     * over on the right, which is what `p1_opt_dx` now prevents: one offset,
     * computed once, and the preview keeps its authored 322 px lead. */
    p1_opt_dx = st->p2_joined
                  ? -OPTPANEL_X - (511.0f - st->opt_slide)
                  :               (511.0f - st->opt_slide);
    if (st->optpanel && st->opt_slide > 0.0f)
        optpanel_draw(st->optpanel, &st->optpanel_key, st->opt_page,
                      st->order, st->opt_a4, st->opt_c8, st->opt_ee4,
                      st->opt_bga, p1_opt_dx, frames);
    /* AND 2P'S, at the authored place - the art is drawn for the right-hand
     * side, which is 2P's own, so it is 1P's that has to move. */
    if (st->optpanel2 && st->p2_opt_slide > 0.0f)
        optpanel_draw(st->optpanel2, &st->optpanel2_key, st->p2_opt_page,
                      st->p2_order, st->p2_a4, st->p2_c8, st->p2_ee4,
                      st->p2_bga, 511.0f - st->p2_opt_slide, frames);
    if (st->stylepanel && st->opt_slide > 0.0f &&
        ez2_bga_clip_frames(st->stylepanel) > 0) {
        /* Its row 2 is the style's own name plate - the ctor seeds it
         * `setCell(2, 0, f_c04b8[g_37dcf1c * 2])` over
         * StyleSelect\STYLE_<mode><n>.bmp, numbered from 1. */
        if (st->stylepanel_style != g_mix_style) {
            char sp[256];

            snprintf(sp, sizeof sp,
                     "system\\SongSelect\\StyleSelect\\STYLE_%s%d.bmp",
                     mode_name, g_mix_style + 1);
            ez2_bga_clip_set_texture(st->stylepanel, 2, 0, sp);
            st->stylepanel_style = g_mix_style;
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
        int n = ez2_bga_clip_frames(st->stylepanel);
        int sf = frames - st->stylepanel_at;

        if (sf >= n)
            sf = n > 16 ? 16 + (sf - n) % (n - 16) : n - 1;
        if (sf >= 0)
            ez2_bga_clip_draw_at(st->stylepanel, sf,
                                 p1_opt_dx + STYLE_PREVIEW_LEAD, 317.0f);
    }

    /* NO "SELECT DIFFICULTY" CAPTION. The game has no such text: what
     * appears on the selection is drawLevels' PANEL (draw_level_panel
     * above), which slides down from off screen carrying the gradient
     * banner, the NM/HD/SHD/EX caption strip and the four big level
     * glyphs. The port drew a line of its own font in its place. */
    /* And no key legend at the bottom either - the keys are in README.md
     * and in ez2port.sh's header. */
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

static void timefont_draw(int value)
{
    int i;

    if (!g_timefont_tried) {
        char path[96];

        g_timefont_tried = 1;
        for (i = 0; i < 10; i++) {
            snprintf(path, sizeof path,
                     "system\\SongSelect\\VF\\TimeFont\\Time_%d.bmp", i);
            g_timefont[i] = ezTextureLoad(path);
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

static void timecount_play(const char *root)
{
    if (!g_snd_timecount) {
        char path[2048];

        if (ez2_vfs_resolve(root, "system\\ModeSelect\\timecount.ssf", path,
                            sizeof path))
            g_snd_timecount = ezSoundLoad(path);
        if (!g_snd_timecount)
            return;
    }
    ezSoundStop(g_snd_timecount);
    ezSoundPlay(g_snd_timecount, 0);
}

static void timefont_free(void)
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
 * for stage 1 instead. */
static void select_eyecatch(const char *root, const char *song_key,
                            int frame_limit, const char *shot)
{
    char rel[300];
    EzTexture *pic, *mask, *plate;
    int level = 0, hold = 0, frames = 0;

    (void)root;
    if (!ez2_usersongs_asset(song_key, "Eyecatch", rel, sizeof rel))
        snprintf(rel, sizeof rel, "system\\eyecatch\\%s.bmp", song_key);
    pic = ezTextureLoad(rel);
    mask = ezTextureLoad("system\\Channel_Eyecatch\\common\\Stage_Mask.bmp");
    plate = ezTextureLoad("system\\Channel_Eyecatch\\common\\Stage_1.bmp");
    if (!pic && !mask && !plate)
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
        (void)ezInputEvents(ev, 16);          /* no input is read */
        if (level < 255) {
            level += 10;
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

static int run_select(ez2_songdb *db, const ez2_songdb *full,
                      const char *root,
                      const char *mode_name, SelectState *st,
                      ez2_song_chart *out, int frame_limit, const char *shot,
                      int auto_pick, int stage, int rounds)
{
    g_screen = "select"; trace_screen();
    lights_off();
    int frames = 0, picked = 0;
    /* CV2Mix differs from every other mode on this screen in three ways -
     * its music, its confirm, and its panel. See the three blocks below. */
    const int cv2m = (ez2_mode_from_name(mode_name) == EZ2_MODE_CV2);
    /* THE DIFFICULTY PHASE - m444ae0 @0x444ae0's state 5, the port's shape:
     * START on a song opens the tier pick instead of playing at once. The
     * wheel freezes, the scratch and level keys move the TIER - the disc's
     * swing and the lit plate are the game's own feedback for it - the
     * confirm is refused for the first 30 ticks exactly as the original
     * gates its white keys, and F backs out (the original's key 4). */
    int phase = 0, phase_age = 0;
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
    int outro_frame = 0;
    int p2_start_held = 0;   /* for 2P's START + KEY3 panel gesture */
    /* Closed on entry. play_chart clears the same struct on ITS entry, so
     * neither screen can inherit the other's panel. */
    if (getenv("EZ2_PANEL_DEMO")) {          /* see play_chart's hook */
        st->p2_opt_page = 1;
        st->p2_opt_slide = 511.0f;
        st->p2_a4 = 2;                       /* a visibly different note skin */
        st->p2_order = 7;                    /* MIRROR, so the cell differs */
        st->p2_joined = 1;
        /* The hook is "as if 2P had stepped these", so it records the CHOICE
         * as the panel keys do - otherwise a demo run draws 2P's values and
         * tells the stage they chose nothing. */
        st->opts[1].note_style = st->p2_a4 % 12;
        st->opts[1].order      = st->p2_order;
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
            st->order = 7;
            st->opt_a4 = 2;
        }
    }
    Fade fd;
    ez2_bga_video *bg = 0;
    ez2_bga_clip *bgclip = 0, *layout = 0;
    /* The wheel model - the game's step thresholds, hold-repeat and chase
     * (ez2/selectwheel.[ch]). The scratch channels feed it; held state is
     * tracked from the down/up event pairs. */
    ez2_select_wheel wheel;
    int up_held = 0, down_held = 0;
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
    EzSound *prev = 0;
    int prev_for = -1;
    {
        char op[2048], img[96];
        ez2_mode om = ez2_mode_from_name(mode_name);

        if (ez2_vfs_resolve(root, "system\\modeselect\\VF_ModeInout\\Mode_Outro.str",
                            op, sizeof op))
            outro = ez2_bga_clip_open(op);
        if (outro && (int)om >= 0 && (int)om < 12) {
            snprintf(img, sizeof img,
                     "system\\modeselect\\VF_ModeInOut\\modetext%02d_m.bmp", (int)om + 1);
            ez2_bga_clip_set_texture(outro, 4, 0, img);
            snprintf(img, sizeof img,
                     "system\\modeselect\\VF_ModeInOut\\modetext%02d.bmp", (int)om + 1);
            ez2_bga_clip_set_texture(outro, 5, 0, img);
        }
        if (ez2_vfs_resolve(root, "system\\modeselect\\modeoutro.ssf", op, sizeof op))
            snd_outro = ezSoundLoad(op);
        if (snd_outro)
            ezSoundPlay(snd_outro, 0);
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
                                "system\\CV2Mix\\ModeSelect\\BG\\tgbg.str",
                                vp, sizeof vp))
                bgclip = ez2_bga_clip_open(vp);
        } else {
            if (ez2_vfs_resolve(root,
                                "system\\SongSelect\\bg\\SongSelect_BG.spv",
                                vp, sizeof vp))
                bg = ez2_bga_video_open(vp);
            if (ez2_vfs_resolve(root,
                                "system\\SongSelect\\bg\\default\\songselect_bg.str",
                                vp, sizeof vp))
                bgclip = ez2_bga_clip_open(vp);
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
                                ? "system\\CV2Mix\\ModeSelect\\tgselect.str"
                                : "system\\SongSelect\\VF\\songselect_layout.str",
                            vp, sizeof vp))
            layout = ez2_bga_clip_open(vp);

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
            const char *mv = cv2 ? "system\\CV2Mix\\Common\\select.ssf"
                           : (m >= EZ2_MODE_5RADIO && m <= EZ2_MODE_14RADIO)
                                 ? "system\\SongSelect\\select.ssf"
                                 : "system\\SongSelect\\select2.ssf";
            const char *dc = cv2 ? "system\\CV2Mix\\Common\\decide.ssf"
                                 : "system\\SongSelect\\Decide.ssf";

            if (ez2_vfs_resolve(root, mv, vp, sizeof vp))
                snd_move = ezSoundLoad(vp);
            if (ez2_vfs_resolve(root, dc, vp, sizeof vp))
                snd_decide = ezSoundLoad(vp);
            /* LevelChange when the difficulty column MOVED and NoLevelChange
               when it could not - m444ae0 @0x444ae0 picks between them on
               `if (g_4abd14 != prev)`, which is the pair's whole point. */
            if (ez2_vfs_resolve(root, "system\\SongSelect\\LevelChange.ssf",
                                vp, sizeof vp))
                snd_level = ezSoundLoad(vp);
            if (ez2_vfs_resolve(root, "system\\SongSelect\\NoLevelChange.ssf",
                                vp, sizeof vp))
                snd_nolevel = ezSoundLoad(vp);
            /* EffectTab on the option layer's own toggle, EffectSound on a
               step inside it - update2 @0x446540, the m_bfd18 site beside
               `f_ec = (f_ec == 0)` and the m_bfd1c one gated on
               `f_20c6bc >= 1 && (getState(7)|| (8) || (9))`. */
            if (ez2_vfs_resolve(root, "system\\SongSelect\\EffectTab.ssf",
                                vp, sizeof vp))
                snd_efftab = ezSoundLoad(vp);
            if (ez2_vfs_resolve(root, "system\\SongSelect\\EffectSound.ssf",
                                vp, sizeof vp))
                snd_effsnd = ezSoundLoad(vp);
            /* The PEDAL's own voice - update2 @0x446540 sounds m_bfd40 on
               the skin step. */
            if (ez2_vfs_resolve(root, "system\\SongSelect\\SkinChange.ssf",
                                vp, sizeof vp))
                snd_skin = ezSoundLoad(vp);
        }
    }

    ez2_select_wheel_init(&wheel, db->count, st->cursor);
    fade_reset(&fd);
    fd.in_frames = 9;      /* phase 2: f_bfdb8 += 0x1e */
    fd.out_frames = 51;    /* phase 7: f_bfdb8 -= 5, TT_DiscCloseUp over it */

    while (ezPlatformPump()) {
        EzInputEvent ev[32];
        int nev, i;

        ez2_lights_select_keys(ezInputDown(EZ_IN_KEY2), ezInputDown(EZ_IN_KEY4),
                               ezInputDown(EZ_IN_P2_KEY2), ezInputDown(EZ_IN_P2_KEY4));
        lights_frame(EZ2_LIGHTS_SELECT, mode_name);
        /* Phase 7 ramps the preview down with the picture:
         * `m_sndPreview->q8((f_bfdb8 - 0xff) * 10000 / 300)`. */
        if (picked && prev && fd.leave_at >= 0)
            ezSoundVolume(prev, (fade_level(&fd, frames) - 255) * 10000 / 300);
        if (picked && fade_gone(&fd, frames)) {
            if (prev) { ezSoundStop(prev); ezSoundFree(prev); prev = 0; }
            if (!cv2m)
                select_eyecatch(root, db->entries[st->cursor].key,
                                frame_limit, shot);
            ez2_bga_clip_free(outro);
            if (snd_outro) { ezSoundStop(snd_outro); ezSoundFree(snd_outro); }
            ez2_bga_video_free(bg);
            ez2_bga_clip_free(bgclip);
            ez2_bga_clip_free(layout);
            if (prev) { ezSoundStop(prev); ezSoundFree(prev); }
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
            for (k = 0; k < st->chart_count; k++)
                if (st->charts[k].tier == st->tier) {
                    *out = st->charts[k];
                    picked = 1;
                    fade_leave(&fd, frames);
                    break;
                }
            if (!picked) {
                ez2_bga_video_free(bg);
                ez2_bga_clip_free(bgclip);
                ez2_bga_clip_free(layout);
                if (prev) { ezSoundStop(prev); ezSoundFree(prev); }
                if (snd_move)   { ezSoundStop(snd_move);   ezSoundFree(snd_move); }
                if (snd_decide) { ezSoundStop(snd_decide); ezSoundFree(snd_decide); }
                return 0;          /* the cursor's song has no such tier */
            }
        }
        if (frame_limit >= 0 && frames >= frame_limit) {
            ez2_bga_video_free(bg);
            ez2_bga_clip_free(bgclip);
            ez2_bga_clip_free(layout);
            if (prev) { ezSoundStop(prev); ezSoundFree(prev); }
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
         * Loaded into `prev` deliberately: it is the same handle the preview
         * uses, so every teardown on this screen already stops and frees it. */
        if (cv2m && prev_for != -2) {
            char bp[2048];

            /* Tried ONCE, whether or not it loads - keyed on the cursor
             * sentinel rather than on `prev` being null, or a tree without the
             * file would re-resolve a path every frame for the whole screen. */
            prev_for = -2;
            if (ez2_vfs_resolve(root,
                                "system\\CV2Mix\\ModeSelect\\ModeSelect.ssf",
                                bp, sizeof bp) &&
                (prev = ezSoundLoad(bp)) != 0)
                ezSoundPlay(prev, 1);
        }
        if (!cv2m &&
            prev_for != st->cursor && ez2_select_wheel_wants_preview(&wheel) &&
            st->cursor >= 0 && st->cursor < db->count) {
            char pp[2048], leaf[160];

            if (prev) {
                ezSoundStop(prev);
                ezSoundFree(prev);
                prev = 0;
            }
            prev_for = st->cursor;
            snprintf(leaf, sizeof leaf, "system\\preview\\%s.ssf",
                     db->entries[st->cursor].key);
            if ((ez2_usersongs_asset(db->entries[st->cursor].key, "Preview", pp, sizeof pp) ||
                 ez2_vfs_resolve(root, leaf, pp, sizeof pp)) &&
                (prev = ezSoundLoad(pp)) != 0)
                ezSoundPlay(prev, 1);
        }

        select_refresh(st, db, root, mode_name, &wheel);
        st->disccur_frame++;
        ezBeginFrame();
        fill_screen(0xff101018);
        /* The backdrop, and only the backdrop, takes the canvas. */
        ezPushAnchor(g_bg_anchor);
        if (bg)
            ez2_bga_video_draw(bg, frames / 60.0);
        if (bgclip && ez2_bga_clip_frames(bgclip) > 0)
            ez2_bga_clip_draw(bgclip, frames % ez2_bga_clip_frames(bgclip));
        ezPopAnchor();
        if (bg && !layout) {
            /* Without the layout frame the list fights the movie - the
             * veil only serves the degraded case now. Over the whole CANVAS,
             * like draw_fade: a veil that stops at the design width leaves
             * the 16:9 gutters showing the movie at full brightness. */
            int cw = SCREEN_W, ch = SCREEN_H;

            ezGetCanvas(&cw, &ch);
            ezSetCombiner(0);
            ezSetBlend(5, 6);
            ezPushAnchor(EZ_ANCHOR_CANVAS);
            ezDrawRect(0.0f, 0.0f, (float)cw, (float)ch, 0x8c000000);
            ezPopAnchor();
        }
        /* THE COUNTDOWN, before the draw as update2 runs before update. */
        if (!picked) {
            int confirm_now = 0;

            subsec++;
            if (phase == 0) {
                if (subsec == 60) {
                    secs--;
                    subsec = 0;
                    if (secs < 10 && !expired)
                        timecount_play(root);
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
                    if (cv2m) {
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
                        timecount_play(root);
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
                        timecount_play(root);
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
                        if (st->charts[k].tier == st->tier) {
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
        draw_select(db, st, &wheel, mode_name, stage, rounds,
                    layout, phase, root, frames);
        timefont_draw((phase == 1 && expired) ? sub : secs);
        credit_plate_draw(root);
        draw_fade(fade_level(&fd, frames));
        /* THE ENTRY PLATE SITS ABOVE THE FADE. update @0x443380 draws the
         * (-5,-5) fade quad with f_bfdb8 in its alpha and THEN ticks
         * m_bc674 (songselectupdate.cpp:455-459), so the Mode_Outro plate
         * the ranking's interlude left on screen stays solid while the
         * wheel fades in beneath it, and only then slides out - one
         * continuous transition. Drawn under the fade, the plate blinked
         * to black and came back: the "transition plays twice" the owner
         * saw (2026-09-03). */
        if (outro && outro_frame < ez2_bga_clip_frames(outro)) {
            ez2_bga_clip_draw(outro, outro_frame);
            outro_frame++;
        }
        ezEndFrame();
        take_shot(shot);          /* --screen select --shot FILE --shot-skip N: any frame of the wheel */
        if (frame_limit > 0 && frames == frame_limit - 1)
            take_shot(shot);
        ezPresent();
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
        /* Hold-to-repeat, as an edge the arms below already handle: the
         * pager on either key with the layer down (armed at 150 ticks, one
         * page every 4), FX3 on the note skin with page one up (every 5).
         * The order-option key has no repeat in input5KeyMix. */
        if (!picked && phase == 0) {
            int c;

            for (c = 0; c < 2; c++) {
                int ch = c ? EZ_IN_EFFECT3 : EZ_IN_EFFECT2;
                int *h = c ? &hold3 : &hold2;
                int allow = st->opt_page == 0 || (c && st->opt_page == 1);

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

        /* 2P'S OWN OPTION PANEL, taken before anything else looks at the
         * events - while it is open, 2P's bank belongs to it.
         *
         * The layer above this one is 1P's, and it is the ORIGINAL's: FX1
         * toggles it, FX2/FX3/FX4 step the counters. The cabinet has one
         * effector row and it is on 1P's side, so that layer cannot be 2P's -
         * which is why this exists rather than 2P sharing it. Same
         * START + KEY3 as the in-play panel, on 2P's own bank, so the gesture
         * is learned once. */
        for (i = 0; i < nev; i++) {
            int ch = ev[i].channel;

            if (ch == EZ_IN_P2_START) {
                p2_start_held = ev[i].down;
                continue;
            }
            if (!ev[i].down)
                continue;
            /* KEY3 IS 2P'S FX1: it toggles the layer and pages it, which is
             * exactly what FX1 does for 1P (update2 @0x446540 pages
             * g_37dced4 and closes at the last page). Same behaviour, 2P's
             * own bank, because the cabinet's one effector row is 1P's. */
            if (ch == EZ_IN_P2_KEY3) {
                if (p2_start_held || st->p2_opt_page > 0) {
                    int last = (ez2_mode_from_name(mode_name)
                                  == EZ2_MODE_RUBY) ? 1 : 2;

                    st->p2_opt_page = (st->p2_opt_page >= last)
                                        ? 0 : st->p2_opt_page + 1;
                    /* The panel is 363 of 640 px wide; two will not fit, so
                     * opening one closes the other. */
                    if (st->p2_opt_page > 0)
                        st->opt_page = 0;
                    st->p2_joined = 1;
                }
                ev[i].down = 0;          /* consumed */
                continue;
            }
            if (st->p2_opt_page < 1)
                continue;                /* the layer is down */
            /* WITH THE LAYER UP, 2P's keys 2 and 4 are 1P's FX2 and FX3 -
             * the same two counters per page (input5KeyMix @0x43ff00: the
             * default arm steps g_37dcecc and g_37dcea4, `case 1:` steps
             * g_37dcec8 and g_37dcee4). */
            /* AND EACH ONE WRITES ITS OWN OPTION, not the whole set.
             * `p2_*` are the panel's COUNTERS - what it draws - and
             * `opts[1]` is what the stage is told; stepping the note skin
             * must not also record "2P chose no arrangement", because an
             * option 2P never touched has to keep saying FOLLOW 1P
             * (ez2/playeropts.h). `order` travels now either way: it used to
             * be stepped, drawn, and then dropped on the way to the stage. */
            if (ch == EZ_IN_P2_KEY2) {
                if (st->p2_opt_page == 1) {
                    st->p2_order = (int)ez2_order_option_next(
                        ez2_mode_from_name(mode_name),
                        (ez2_order_option)st->p2_order);
                    st->opts[1].order = st->p2_order;
                } else
                    st->p2_c8 = (st->p2_c8 + 1) % 4;
            } else if (ch == EZ_IN_P2_KEY4) {
                if (st->p2_opt_page == 1) {
                    st->p2_a4 = (st->p2_a4 + 1) % 12;
                    st->opts[1].note_style = st->p2_a4 % 12;
                } else
                    st->p2_ee4 = (st->p2_ee4 + 1) % 4;
            } else if (ch == EZ_IN_P2_KEY5) {
                /* 2P's FX4: the BGA counter on the last page, as 1P's is. */
                if (st->p2_opt_page == 2 ||
                    ez2_mode_from_name(mode_name) == EZ2_MODE_RUBY)
                    st->p2_bga = (st->p2_bga + 1) % 3;
            } else {
                continue;                /* not a panel key; leave it alone */
            }
            ev[i].down = 0;              /* 2P's keys are the panel's */
        }

        {
            int up_edge = 0, down_edge = 0, moved;

            for (i = 0; i < nev; i++) {
                if (ev[i].channel == EZ_IN_SCRATCH_UP) {
                    up_held = ev[i].down;
                    if (ev[i].down) up_edge = 1;
                } else if (ev[i].channel == EZ_IN_SCRATCH_DOWN) {
                    down_held = ev[i].down;
                    if (ev[i].down) down_edge = 1;
                }
            }

            /* The wheel: edges step at once, held keys repeat on the game's
             * 150-tick arm, and the scroll chases at the stepped velocity
             * (ez2/selectwheel.[ch] - inputRubyMix @0x43b8d0 / update2
             * @0x446540). The port's list wraps with it, as the game's does.
             * In the DIFFICULTY phase the wheel freezes and the scratch
             * moves the tier instead - m444ae0's own wheel-past-+-10 does
             * the same; the edges stand in for its accumulator here. */
            if (phase == 1) {
                phase_age++;
                st->rank_on = 1;          /* m444ae0: g_1b2eb74 = 1 every tick */
                if (up_edge)
                    down_edge = 0;   /* one step a tick, up wins ties */
                /* NOT AFTER THE CONFIRM. The original leaves state 5 at the
                 * decide and its steppers return at once; the port kept
                 * stepping the tier on the blue keys and the wheel through
                 * the fade to the game (the owner, 2026-09-05). The chart
                 * was copied at the pick, so only the display moved. */
                if ((up_edge || down_edge) && !picked) {
                    int k, cur = -1, next = -1;

                    for (k = 0; k < st->chart_count; k++)
                        if (st->charts[k].tier == st->tier)
                            cur = k;
                    if (cur >= 0) {
                        EzSound *v = snd_nolevel;

                        /* m444ae0's turntable arms: accum BELOW -10 is the
                           DOWN block (cur - 1) and above +10 the UP block,
                           and the port's SCRATCH_DOWN carries the positive
                           accumulator - the same sign the wheel steps on. */
                        next = up_edge ? cur - 1 : cur + 1;
                        if (next >= 0 && next < st->chart_count) {
                            st->tier = st->charts[next].tier;
                            v = snd_level;
                        }
                        /* m444ae0 sounds EITHER WAY - LevelChange when the
                           column moved, NoLevelChange when it was already at
                           the end. The port used to play the move sound on
                           the one and nothing on the other. */
                        if (v) {
                            ezSoundStop(v);
                            ezSoundPlay(v, 0);
                        }
                    }
                }
                up_edge = down_edge = 0;
                moved = 0;
            } else {
                moved = ez2_select_wheel_step(&wheel, up_edge, down_edge,
                                              up_held, down_held, 0);
            }
            ez2_select_wheel_chase(&wheel);
            ease_cat_strip(st);
            if (moved != 0 && !picked) {
                st->cursor = wheel.cursor;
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
                    if (st->charts[k].tier == st->tier) {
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
             * 0`, the first test in each function). Stepping through the
             * available-chart list stands in for the original's per-column
             * skip ladder: both land on the next column that has a chart. */
            case EZ_IN_KEY2: case EZ_IN_KEY4: {
                int k, cur = -1, next;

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
                        st->stylepanel_at = frames;
                        if (snd_skin) {
                            ezSoundStop(snd_skin);
                            ezSoundPlay(snd_skin, 0);
                        }
                    }
                    break;
                }
                for (k = 0; k < st->chart_count; k++)
                    if (st->charts[k].tier == st->tier)
                        cur = k;
                if (cur < 0)
                    break;
                next = (ev[i].channel == EZ_IN_KEY2) ? cur - 1 : cur + 1;
                {
                    EzSound *v = snd_nolevel;

                    if (next >= 0 && next < st->chart_count) {
                        st->tier = st->charts[next].tier;
                        v = snd_level;
                    }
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

                    st->opt_page = (st->opt_page >= last) ? 0
                                                          : st->opt_page + 1;
                    if (st->opt_page > 0)
                        st->p2_opt_page = 0;   /* only one fits; see above */
                }
                if (snd_efftab) {
                    ezSoundStop(snd_efftab);
                    ezSoundPlay(snd_efftab, 0);
                }
                break;

            case EZ_IN_EFFECT4:
                if (phase == 1)
                    break;
                /* The BGA counter is the LAST page's row 6 - page two
                 * where there are two, page one in RubyMix which has only
                 * the one (its handler is flat, no g_37dced4 switch). */
                if (st->opt_page >= 1 &&
                    (st->opt_page == 2 ||
                     ez2_mode_from_name(mode_name) == EZ2_MODE_RUBY)) {
                    /* BGA display, g_37dced0 @0x37dced0 - 0 BG ON, 1 BLACK,
                     * 2 BG OFF (cardreader/03-player-options.md).
                     * It sits on the SECOND page's arm in input5KeyMix
                     * @0x43ff00 (`case 1:`).
                     * The port draws the BGA off --bga rather than off an
                     * option, so this tracks the counter and nothing reads
                     * it yet. */
                    st->opt_bga = (st->opt_bga + 1) % 3;
                    if (snd_effsnd) {
                        ezSoundStop(snd_effsnd);
                        ezSoundPlay(snd_effsnd, 0);
                    }
                    break;
                }
                /* 7StreetMix, StreetMix, ClubMix and SpaceMix step the auto
                 * assist g_37dcee8 on button 9 with the first page up
                 * (docs/PORT-DELTAS.md, song-select behaviour 2). */
                if (st->opt_page == 1) {
                    ez2_mode am = ez2_mode_from_name(mode_name);

                    if (am == EZ2_MODE_7STREET || am == EZ2_MODE_STREET ||
                        am == EZ2_MODE_CLUB || am == EZ2_MODE_SPACE) {
                        st->opt_auto = (st->opt_auto + 1) % 4;
                        if (snd_effsnd) {
                            ezSoundStop(snd_effsnd);
                            ezSoundPlay(snd_effsnd, 0);
                        }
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
                    /* THE TWO PAGES CARRY DIFFERENT COUNTERS, which is
                     * what the second one is FOR. input5KeyMix @0x43ff00
                     * switches on g_37dced4: the `default:` arm (page one)
                     * steps g_37dcecc on FX2 and g_37dcea4 on FX3, `case 1:`
                     * (page two) g_37dcec8 on FX2 and g_37dcee4/g_37dcee0 on
                     * FX3. Only the note arrangement is modelled; the rest
                     * are tracked and nothing reads them yet. */
                    if (st->opt_page == 1) {
                        if (ev[i].channel == EZ_IN_EFFECT2)
                            st->order = (int)ez2_order_option_next(
                                ez2_mode_from_name(mode_name),
                                (ez2_order_option)st->order);
                        else if (pm == EZ2_MODE_RUBY)
                            /* inputRubyMix @0x43b8d0: FX3 -> g_37dcee8 */
                            st->opt_auto = (st->opt_auto + 1) % 4;
                        else
                            st->opt_a4 = (st->opt_a4 + 1) % 12;
                    } else {
                        if (ev[i].channel == EZ_IN_EFFECT2)
                            st->opt_c8 = (st->opt_c8 + 1) % 4;
                        else
                            st->opt_ee4 = (st->opt_ee4 + 1) % 4;
                    }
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
                if (ev[i].channel == EZ_IN_EFFECT3) {       /* page down */
                    /* the wrap at 0x2e - the last bank - is one further
                     * with the port's CUSTOM bank on the ring */
                    if (v >= (st->ncat ? st->ncat : EZ2_SONGDB_CATEGORIES) - 1)
                        st->cat = 0;
                    else if (pm == EZ2_MODE_RUBY && v >= 0x1e && v <= 0x24)
                        st->cat = 0x25;
                    else if (pm == EZ2_MODE_5KEY && v >= 0x23 && v <= 0x24)
                        st->cat = 0x25;
                    else
                        st->cat = v + 1;
                } else {                                    /* page up */
                    if (v > 0) {
                        if (pm == EZ2_MODE_RUBY && v <= 0x25 && v >= 0x1f)
                            st->cat = 0x1e;
                        else if (pm == EZ2_MODE_5KEY && v <= 0x25 && v >= 0x24)
                            st->cat = 0x23;
                        else
                            st->cat = v - 1;
                    } else {
                        st->cat = (st->ncat ? st->ncat : EZ2_SONGDB_CATEGORIES) - 1;
                    }
                }

                /* The step's aftermath, as the pager has it: reseed the
                 * page, cursor to zero, the move sound, the preview
                 * silenced, every per-entry cache dropped (the indices
                 * changed under them). */
                seed_page(full, st->cat, db);
                st->cursor = 0;
                st->charts_for = -1;
                st->bigdisc_for = -1;
                st->sw_for = -1;
                st->rank_for = -1;
                st->songrank_for = -1;
                st->verbadge_for = -1;      /* cursor 0 -> 0 is a new song */
                st->bar_y = -1.0f;
                {
                    int rk;
                    for (rk = 0; rk < SELECT_CACHE; rk++) {
                        select_row_drop(&st->rowtex[rk]);
                    }
                }
                ez2_select_wheel_init(&wheel, db->count, 0);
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
                {
                    int n = ez2_mode_style_count(ez2_mode_from_name(mode_name));

                    if (n > 0)
                        g_mix_style = (g_mix_style + 1) % n;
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
                ez2_credit_enter_test(&g_credit);
                run_test_menu(root, 0, 0, 0, 0);
                ez2_credit_leave_test(&g_credit);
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
                if (phase == 1 && !picked) {
                    phase = 0;
                    st->rank_on = 0;      /* m444ae0's back-out: g_1b2eb74 = 0 */
                }
                break;
            default:
                break;
            }
        }
        frame_pace();
    }
    ez2_bga_video_free(bg);
    ez2_bga_clip_free(bgclip);
    ez2_bga_clip_free(layout);
    if (prev) { ezSoundStop(prev); ezSoundFree(prev); }
    if (snd_move)   { ezSoundStop(snd_move);   ezSoundFree(snd_move); }
    if (snd_decide) { ezSoundStop(snd_decide); ezSoundFree(snd_decide); }
    return 0;
}

/* THE RESULT CLIP'S DIGIT CELLS. `EzObject::drawLine` @0x467670 prints the
 * value with the game's format, walks the string from its LAST character and
 * stores each digit's font texture into consecutive cells of the result clip
 * (setCell @0x402910, slot 0) starting at the base cell - so the ones digit
 * lands in `base`, the tens in `base + 1`, and a cell the number does not
 * reach keeps the clip's authored texture, which is the font's zero: the
 * readouts are zero-padded to their cell count by construction. The cells are
 * result_1p.str's LAYERS - 1..4 total notes, 5..8 KOOL, 9..12 COOL, 13..16
 * GOOD, 17..20 FAIL, 21..24 MISS, 25..28 max combo (SmlFnt), 29 the dot,
 * 30 the percent sign, 31..34 rate x10 (BigFnt), 35..41 score (BigFnt),
 * 42/43 the rank art - read off the ctor's readout table @0x495770 (cell
 * bases 1, 5, 9, 13, 17, 21, 25, 31, 35) and the clip's own default
 * textures. */
static void result_set_number(ez2_bga_clip *clip, const char *root,
                              int base_cell, long value, const char *family)
{
    char digits[32], rel[160], full[2048];
    int len, i, cell;

    if (!clip)
        return;
    snprintf(digits, sizeof digits, "%ld", value);
    len = (int)strlen(digits);
    for (i = len - 1, cell = base_cell; i >= 0; i--, cell++) {
        if (digits[i] < '0' || digits[i] > '9')
            continue;
        snprintf(rel, sizeof rel, "system\\Result\\Font\\%s%c.abm", family,
                 digits[i]);
        if (ez2_vfs_resolve(root, rel, full, sizeof full))
            ez2_bga_clip_set_texture(clip, cell, 0, full);
    }
}

/* The result screen - the game's own panel and readout clip with the port's
 * numbers set into their cells; the ranking table below them is the port's
 * addition. Returns 0 if the window closed. */
static int run_result(const PlayResult *r, const char *player,
                      const char *root_for_result,
                      int frame_limit, const char *shot,
                      int stage, int rounds)
{
    g_screen = "result"; trace_screen();
    int frames = 0;
    static const char *const kJudge[] = { "KOOL", "COOL", "GOOD", "FAIL",
                                          "MISS" };
    static const int kIndex[] = { EZ2_J_KOOL, EZ2_J_COOL, EZ2_J_GOOD,
                                  EZ2_J_FAIL, EZ2_J_MISS };
    double rate = ez2_score_rate(&r->sc, r->duo ? r->t1 : r->total_notes);
    /* THE SCREEN'S LENGTH IS A TICK COUNT, NOT A WALL CLOCK.
     * ResultDirector::update2 @0x451550 is an eight-phase machine on +0x2c40
     * and a one-player result goes 0 -> 1 -> 7. Case 1's 1P arm leaves on
     * `f2c48 >= f3108 - 1` = 1599 ticks (the ctor @0x451f10 seeds f3108 =
     * 0x640), or on input (`m419780()` @0x419780: keys 1/3/5 of a seated
     * side, or cabinet slot 0) once `f2c48 >= 0x9e` = 158; the Rank /
     * Rank_Fail voice fires at `f2c48 == f3100` = 155. 0x1e0 (480) - what
     * the port used to wait - is case 4's bound, the TWO-player arm.
     * Phase 7 then fades -10 a tick from 255 (26 ticks), plays NextStage
     * (fNextStage on a fail) once the Rank voice is idle, and hands over
     * when the fade has bottomed AND that sample is done (SCREEN-AUDIT.md
     * 6.1, 6.2, 6.4). */
    int result_ticks = 0x640 - 1;
    int played_sting = 0, next_pending = 0;
    EzSound *snd_next = 0;
    Fade fd;
    /* The ResultDirector ctor's manifest @0x451f10: the screen's backdrop
     * is the VIDEO `bg\Result_bg.spv` (every 1P arm - even the game-over
     * one; Result_Gameover.spv is 2P-only and Course_bg.spv the 2P course
     * arm) with a clip over it that splits by OUTCOME - BG.str (a scanline
     * overlay) for a clear, bg_GameOver.str for a fail, coursebg.str in the
     * radio modes - with result_bgm behind it and the Rank / Rank_Fail
     * stinger on top. */
    ez2_bga_video *bgvid = 0;
    ez2_bga_clip *bgclip = 0;
    /* Result_Panel.str is the labelled panel (TOTAL NOTES, JUD., RANK, LV,
     * RATE, SCORE, the disc ring); result_1p.str is the per-player readout
     * clip whose layers are the digit cells - the pair the ctor attaches for
     * a 1P keys stage (@0x451f10: `m_cd4` and `m_2c[player]`). */
    ez2_bga_clip *panel = 0, *readout = 0;
    /* RSongDraw.str carries the song's own plate - cell 1 the title
     * (system\SongName\<key>), 2 the LV plate (Result\Lvfont\LV%02d), 3
     * the disc (system\resultdisc\<key>), 4 the difficulty tag
     * (Result\Diff_Normal/Hard/SHard/Ex) - and Result_Stage.str the stage
     * plate (cell 1: Stage\TT_stage_N, 3 = "Final Stage") with the mode
     * icon (cell 2: ModeIcon\Icon_<mode>). @0x451f10's m_ef0 / m_197c. */
    ez2_bga_clip *songdraw = 0, *stageplate = 0;
    /* Allcombo.str - the "ALL COMBO" stamp at (563,267), which the ctor
     * attaches for every result and the director shows for a play with no
     * combo break: no MISS and no FAIL. */
    ez2_bga_clip *allcombo = 0;
    int full_combo = r->sc.counts[EZ2_J_MISS] == 0 && r->sc.counts[EZ2_J_FAIL] == 0
                     && r->sc.notes > 0;
    EzSound *bgm = 0, *sting = 0;
    /* THE LAYERS update @0x451b80 draws that the port did not (SCREEN-AUDIT
     * .md 6.5): the panel's header in cell 6 (TT_Result_Top_c, _f on a fail,
     * _course in the radio modes), result_grad.bmp at (-5,-1) 645 wide
     * with blend (9,6), ver.str with the game version, the PLACE plate
     * (1psongrank.str, cell 1 = PLACE_1..5 / PLACE_c / PLACE_f, built by
     * m450690 @0x450690 and shown by m450b50 @0x450b50 for one player
     * outside the radio family and CV2) and the option strip Result_Eff.str
     * whose three cells m4512b0 @0x4512b0 refreshes every tick. */
    const int radio = r->id.mode >= EZ2_MODE_5RADIO &&
                      r->id.mode <= EZ2_MODE_14RADIO;
    EzTexture *grad = 0;
    ez2_bga_clip *ver = 0, *songrank = 0, *effstrip = 0;

    {
        char pp[2048];
        char rel[300];
        const char *rn = ez2_rank_name(ez2_score_rank(rate));
        char low[8];
        size_t k;

        /* THE PANEL IS A FOUR-WAY LADDER and the port took only its last
         * arm. ResultDirector's ctor @0x451f10
         * (../../src/resultctor.cpp:790), one player:
         *
         *     modes 6..9   Result_PanelR.str      the radio/course panel
         *     mode 10      CatchResult_Panel.str  EZ2Catch's own
         *     CV2 flag     CV2\resultUI.str
         *     otherwise    Result_Panel.str
         *
         * So the radio modes, EZ2Catch and CV2 were all wearing the keys
         * panel - three modes, not just the one that prompted the look. */
        {
            ez2_mode rm = r->id.mode;
            const char *pn =
                (rm >= EZ2_MODE_5RADIO && rm <= EZ2_MODE_14RADIO)
                    ? "system\\Result\\Result_PanelR.str"
                : (rm == EZ2_MODE_CATCH)
                    ? "system\\Result\\CatchResult_Panel.str"
                : (rm == EZ2_MODE_CV2)
                    ? "system\\Result\\CV2\\resultUI.str"
                    : "system\\Result\\Result_Panel.str";

            if (ez2_vfs_resolve(root_for_result, pn, pp, sizeof pp))
                panel = ez2_bga_clip_open(pp);
            /* update @0x451b80's first act: `m_ab8.setCell(6, 0, plate)` -
             * texTopF on `g_1b2ea28 == 1`, else texTopC, which the ctor
             * loads as TT_Result_Top_course for modes 6..9 and _c otherwise
             * (resultctor.cpp:580-597). */
            if (panel)
                ez2_bga_clip_set_texture(panel, 6, 0,
                    r->sc.failed ? "system\\Result\\TT_Result_Top_f.bmp"
                    : radio      ? "system\\Result\\TT_Result_Top_course.bmp"
                                 : "system\\Result\\TT_Result_Top_c.bmp");
        }
        /* AND THE PER-PLAYER READOUT IS THE SAME LADDER (:944). EZ2Catch has
         * its OWN clip, which is what settles the question the panel fix left
         * open - the Catch panel's rows are not the keys panel's, because the
         * readout beside it is a different file:
         *
         *     mode 10    CatchResult_1p.str
         *     CV2 flag   CV2\font\result_1p.str  (result_2p.str on side 1)
         *     otherwise  result_1p.str
         *
         * All three carry 44 layers over 2400 frames, so the cell fills below
         * carry over unchanged and only the art and the positions differ. */
        {
            ez2_mode rm = r->id.mode;
            const char *rd =
                (rm == EZ2_MODE_CATCH) ? "system\\Result\\CatchResult_1p.str"
              : (rm == EZ2_MODE_CV2)   ? "system\\Result\\CV2\\font\\result_1p.str"
                                       : "system\\Result\\result_1p.str";

            if (ez2_vfs_resolve(root_for_result, rd, pp, sizeof pp))
                readout = ez2_bga_clip_open(pp);
        }

        /* The readouts, in the order and at the cells the ctor's 1P keys arm
         * draws them (0x42f2d0's counts, the sink's grade block, the stage
         * record's max combo, rate x10, score). MISS is the global tally
         * @0x1b2e704 in the original, which for one stage is the count. */
        result_set_number(readout, root_for_result, 1, r->total_notes, "SmlFnt_");
        result_set_number(readout, root_for_result, 5, r->sc.counts[EZ2_J_KOOL], "SmlFnt_");
        result_set_number(readout, root_for_result, 9, r->sc.counts[EZ2_J_COOL], "SmlFnt_");
        result_set_number(readout, root_for_result, 13, r->sc.counts[EZ2_J_GOOD], "SmlFnt_");
        result_set_number(readout, root_for_result, 17, r->sc.counts[EZ2_J_FAIL], "SmlFnt_");
        result_set_number(readout, root_for_result, 21, r->sc.counts[EZ2_J_MISS], "SmlFnt_");
        result_set_number(readout, root_for_result, 25, r->sc.max_combo, "SmlFnt_");
        result_set_number(readout, root_for_result, 31, (long)(rate * 10.0), "BigFnt_");
        result_set_number(readout, root_for_result, 35, r->sc.score, "BigFnt_");

        if (full_combo &&
            ez2_vfs_resolve(root_for_result, "system\\Result\\Allcombo.str",
                            pp, sizeof pp))
            allcombo = ez2_bga_clip_open(pp);
        grad = ezTextureLoad("system\\result\\result_grad.bmp");
        /* ver.str, as the title builds it (ctor @0x451f10:340-365): the
         * ten common\ver_%d glyphs into cells 2, 4, 5 (and 1 over 999). */
        if (ez2_vfs_resolve(root_for_result,
                            g_game_version > 999
                                ? "system\\title\\common\\ver_over.str"
                                : "system\\title\\common\\ver.str",
                            pp, sizeof pp))
            ver = ez2_bga_clip_open(pp);
        if (ver) {
            static const int cell[4] = { 1, 2, 4, 5 };
            int digit[4], q;

            digit[0] = g_game_version / 1000 % 10;
            digit[1] = g_game_version / 100 % 10;
            digit[2] = g_game_version / 10 % 10;
            digit[3] = g_game_version % 10;
            for (q = (g_game_version > 999) ? 0 : 1; q < 4; q++) {
                snprintf(rel, sizeof rel,
                         "system\\title\\common\\ver_%d.bmp", digit[q]);
                ez2_bga_clip_set_texture(ver, cell[q], 0, rel);
            }
        }
        /* The PLACE plate. m450690: with `g_1b2ea28 == 1` PLACE_f; else
         * PLACE_<place+1> when the score placed and no auto-assist
         * (`g_1b5f178 < 1`), PLACE_c otherwise. EZ2Catch reads its own
         * 1psongrank_c.str. Names and the other four scores are never
         * shown - the port's TOP FIVE table was its own. */
        if (!radio && r->id.mode != EZ2_MODE_CV2 &&
            ez2_vfs_resolve(root_for_result,
                            r->id.mode == EZ2_MODE_CATCH
                                ? "system\\Result\\1psongrank_c.str"
                                : "system\\Result\\1psongrank.str",
                            pp, sizeof pp))
            songrank = ez2_bga_clip_open(pp);
        if (songrank) {
            if (r->sc.failed)
                snprintf(rel, sizeof rel, "system\\result\\PLACE_f.bmp");
            else if (r->place >= 0 && r->place < 5 && !r->auto_assist)
                snprintf(rel, sizeof rel, "system\\result\\PLACE_%u.bmp",
                         (unsigned)r->place + 1);
            else
                snprintf(rel, sizeof rel, "system\\result\\PLACE_c.bmp");
            ez2_bga_clip_set_texture(songrank, 1, 0, rel);
        }
        /* The option strip, m4512b0's three cells. Cell 1 is the note
         * order - the option value IS the icon index (docs/PORTING.md 18)
         * and the ctor's effTex[0..10] are RANDOM_OFF, RANDOM, SRANDOM, PS,
         * FR, MRANDOM, HRANDOM, MIRROR, MIRROR_A, KEY, SP in that order.
         * Cell 2 is the fade badge: FADEOUT_OFF unless a fader is set,
         * which the port does not carry. Cell 3 is the auto-assist badge
         * over g_1b5f178: AUTOS_off for modes 5/9, AUTO_DISABLE for 0/10,
         * AUTO_SPEDAL_OFF otherwise - the "off" of each, the port not
         * carrying that option either. Not drawn under CV2. */
        if (r->id.mode != EZ2_MODE_CV2 &&
            ez2_vfs_resolve(root_for_result, "system\\Result\\Result_Eff.str",
                            pp, sizeof pp))
            effstrip = ez2_bga_clip_open(pp);
        if (effstrip) {
            static const char *const kOrderIcon[11] = {
                "RANDOM_OFF", "RANDOM", "SRANDOM", "PS", "FR", "MRANDOM",
                "HRANDOM", "MIRROR", "MIRROR_A", "KEY", "SP"
            };
            int oi = (r->order >= 0 && r->order < 11) ? r->order : 0;

            snprintf(rel, sizeof rel,
                     "System\\Result\\Effector\\EFFECTOR_%s.bmp", kOrderIcon[oi]);
            ez2_bga_clip_set_texture(effstrip, 1, 0, rel);
            ez2_bga_clip_set_texture(effstrip, 2, 0,
                "System\\Result\\Effector\\EFFECTOR_FADEOUT_OFF.bmp");
            {
                /* m4512b0's cell 3 over g_1b5f178 (= g_37dcee8): modes 5/9
                 * AUTOS_off / _L / _R / _on; modes 0/10 AUTO_DISABLE; the
                 * rest AUTO_SPEDAL_OFF / AUTO_SCRATCH_ON / AUTO_PEDAL_ON /
                 * AUTO_SPEDAL_ON. */
                static const char *const k59[4] = { "AUTOS_off", "AUTOS_L",
                                                    "AUTOS_R", "AUTOS_on" };
                static const char *const kStd[4] = { "AUTO_SPEDAL_OFF",
                                                     "AUTO_SCRATCH_ON",
                                                     "AUTO_PEDAL_ON",
                                                     "AUTO_SPEDAL_ON" };
                int av = (r->auto_assist >= 0 && r->auto_assist < 4)
                             ? r->auto_assist : 0;
                const char *nm =
                    (r->id.mode == EZ2_MODE_SPACE || r->id.mode == EZ2_MODE_14RADIO)
                        ? k59[av]
                    : (r->id.mode == EZ2_MODE_5KEY || r->id.mode == EZ2_MODE_CATCH)
                        ? "AUTO_DISABLE"
                        : kStd[av];

                snprintf(rel, sizeof rel,
                         "System\\Result\\Effector\\EFFECTOR_%s.bmp", nm);
                ez2_bga_clip_set_texture(effstrip, 3, 0, rel);
            }
        }
        /* count.wav (the tree's count.ssf and result_count.ssf) is created
         * by the ctor and never played - only stopped in the dtor @0x450ce0;
         * the port used to play it at frame 76 and result_rank at 120,
         * neither of which the game does. The one voice is Rank / Rank_Fail
         * at tick 155, then NextStage / fNextStage on the way out. */
        if (ez2_vfs_resolve(root_for_result,
                            r->sc.failed ? "system\\Result\\fNextStage.ssf"
                                         : "system\\Result\\NextStage.ssf",
                            pp, sizeof pp))
            snd_next = ezSoundLoad(pp);
        if (ez2_vfs_resolve(root_for_result, "system\\RSname\\RSongDraw.str",
                            pp, sizeof pp))
            songdraw = ez2_bga_clip_open(pp);
        if (songdraw) {
            static const char *const kDiff[] = { "Normal", "Hard", "SHard", "Ex" };
            int d = (int)r->id.tier;

            snprintf(rel, sizeof rel, "system\\SongName\\%s.abm", r->id.stem);
            if (ez2_usersongs_asset(r->id.stem, "Songname", pp, sizeof pp) ||
                ez2_vfs_resolve(root_for_result, rel, pp, sizeof pp))
                ez2_bga_clip_set_texture(songdraw, 1, 0, pp);
            snprintf(rel, sizeof rel, "system\\Result\\Lvfont\\LV%02d.abm",
                     r->level >= 0 && r->level < 100 ? r->level : 0);
            if (ez2_vfs_resolve(root_for_result, rel, pp, sizeof pp))
                ez2_bga_clip_set_texture(songdraw, 2, 0, pp);
            snprintf(rel, sizeof rel, "system\\resultdisc\\%s.abm", r->id.stem);
            if (ez2_usersongs_asset(r->id.stem, "Disc", pp, sizeof pp) ||
                ez2_vfs_resolve(root_for_result, rel, pp, sizeof pp))
                ez2_bga_clip_set_texture(songdraw, 3, 0, pp);
            /* THE RADIO MODES' CELL 4 IS A CHANNEL TAG in the original's
             * ctor (Channel_Tag\<family>\<channel>, modes 6..9 - and
             * mode 6 is sent to `Radio`, not `5radio`, which reads as a
             * slip). The owner looked at a 5RadioMix result on the cabinet
             * (2026-09-03) and saw nothing specific beside the disc, which
             * is what the slip predicts for a channel absent from that
             * folder. Left as the difficulty tag: no evidence of anything
             * else to draw (NEEDS-OWNER.md, settled item I). */
            if (d >= 0 && d < 4) {
                snprintf(rel, sizeof rel, "system\\Result\\Diff_%s.abm", kDiff[d]);
                if (ez2_vfs_resolve(root_for_result, rel, pp, sizeof pp))
                    ez2_bga_clip_set_texture(songdraw, 4, 0, pp);
            }
        }
        if (ez2_vfs_resolve(root_for_result,
                            "system\\Result\\Stage\\Result_Stage.str",
                            pp, sizeof pp))
            stageplate = ez2_bga_clip_open(pp);
        if (stageplate) {
            /* The ctor picks plate 3 ("Final Stage") for the session's last
             * stage and the stage index otherwise. */
            int idx = (rounds > 0 && stage >= rounds) ? 3 : stage - 1;

            if (idx < 0) idx = 0;
            if (idx > 3) idx = 3;
            snprintf(rel, sizeof rel, "system\\Result\\Stage\\TT_stage_%d.abm", idx);
            if (ez2_vfs_resolve(root_for_result, rel, pp, sizeof pp))
                ez2_bga_clip_set_texture(stageplate, 1, 0, pp);
            /* Cell 2 is TT_stage_0, not the mode icon: the ctor @0x451f10
             * does `if (g_1b2eb6c == 0) m_197c.setCell(2, 0, ttStage[0])`;
             * ModeIcon\Icon_<mode> is loaded into +0x2ad8 and never set
             * or drawn by reconstructed code (SCREEN-AUDIT.md 6.8). */
            if (ez2_vfs_resolve(root_for_result,
                                "system\\Result\\Stage\\TT_stage_0.abm",
                                pp, sizeof pp))
                ez2_bga_clip_set_texture(stageplate, 2, 0, pp);
        }

        /* The grade stamp is the game's own art: the ctor's path table
         * @0x4ae1f8 names `Rank\rank_<grade>.bmp` (f, e, d, c, b, a, s,
         * s1..s4) and its `_m` twin, set into the clip's cells 43 and 42
         * (the ctor's g_songCellA/B @0x495870/0x495878). */
        for (k = 0; rn[k] && k < sizeof low - 1; k++)
            low[k] = (char)((rn[k] >= 'A' && rn[k] <= 'Z') ? rn[k] + 32 : rn[k]);
        low[k] = 0;
        if (rn[0] != '?' && readout) {
            snprintf(rel, sizeof rel, "system\\Result\\Rank\\rank_%s.abm", low);
            if (ez2_vfs_resolve(root_for_result, rel, pp, sizeof pp))
                ez2_bga_clip_set_texture(readout, 43, 0, pp);
            snprintf(rel, sizeof rel, "system\\Result\\Rank\\rank_%s_m.abm", low);
            if (ez2_vfs_resolve(root_for_result, rel, pp, sizeof pp))
                ez2_bga_clip_set_texture(readout, 42, 0, pp);
        }

        /* AND CV2 BRINGS ITS OWN BACKDROP, WITH NO MOVIE. The ctor's 1P
         * clear arm (../../src/resultctor.cpp:684): the radio modes take
         * coursebg.str, CV2 takes CV2\bg\resultbg.str and loads NO .spv,
         * and everything else takes BG.str. Both of the other two play
         * bg\Result_bg.spv behind their clip; CV2's arm simply does not,
         * which is why the movie is conditional here. EZ2Catch is not
         * special-cased for the background - only for the panel. */
        if (r->id.mode != EZ2_MODE_CV2 &&
            ez2_vfs_resolve(root_for_result, "system\\Result\\bg\\Result_bg.spv",
                            pp, sizeof pp))
            bgvid = ez2_bga_video_open(pp);
        if (ez2_vfs_resolve(root_for_result,
                            r->sc.failed
                                ? "system\\Result\\bg_GameOver.str"
                            : (r->id.mode == EZ2_MODE_CV2)
                                ? "system\\Result\\CV2\\bg\\resultbg.str"
                            : ((r->id.mode >= EZ2_MODE_5RADIO && r->id.mode <= EZ2_MODE_14RADIO)
                                   ? "system\\Result\\coursebg.str"
                                   : "system\\Result\\BG.str"),
                            pp, sizeof pp))
            bgclip = ez2_bga_clip_open(pp);
        if (ez2_vfs_resolve(root_for_result, "system\\Result\\result_bgm.wav",
                            pp, sizeof pp) ||
            ez2_vfs_resolve(root_for_result, "system\\Result\\result_bgm.ssf",
                            pp, sizeof pp))
            bgm = ezSoundLoad(pp);
        if (ez2_vfs_resolve(root_for_result,
                            r->sc.failed ? "system\\Result\\Rank_Fail.ssf"
                                         : "system\\Result\\Rank.ssf",
                            pp, sizeof pp))
            sting = ezSoundLoad(pp);
        /* result_bgm plays from the ctor (`t4(0)`) only when the stage was
         * not failed (`g_1b2ea28 == 0`); the sting waits for tick 155. */
        if (bgm && !r->sc.failed)
            ezSoundPlay(bgm, 1);
    }

    fade_reset(&fd);
    fd.in_frames = 26;     /* phase 0: f2c44 += 10 to 0xff */
    fd.out_frames = 26;    /* phase 7: f2c44 -= 10 to 1 */
    /* NO ROLL-UP. m451040 @0x451040 (`+= step`) runs only in update2
     * @0x451550's phase 3, and nothing sets phase 3 - the transitions are
     * 0->1, 1->7 (1P) / 1->4 (2P), 4->7 - while drawPlayers @0x451b00 draws
     * the ctor's m_2c64 every frame. The number is complete from tick 0 and
     * the clip's own alpha reveals it (SCREEN-AUDIT.md 6.3). */

    while (ezPlatformPump()) {
        EzInputEvent ev[32];
        char line[128];
        int nev, i, y;

        /* Phase 7's hand-over: the fade bottomed AND NextStage done. */
        if ((fade_gone(&fd, frames) && !next_pending &&
             !(snd_next && ezSoundPlaying(snd_next))) ||
            (frame_limit >= 0 && frames >= frame_limit)) {
            ez2_bga_video_free(bgvid);
            ez2_bga_clip_free(bgclip);
            ez2_bga_clip_free(panel);
            ez2_bga_clip_free(readout);
            ez2_bga_clip_free(songdraw);
            ez2_bga_clip_free(stageplate);
            ez2_bga_clip_free(allcombo);
            ez2_bga_clip_free(ver);
            ez2_bga_clip_free(songrank);
            ez2_bga_clip_free(effstrip);
            if (grad) ezTextureFree(grad);
            if (bgm) { ezSoundStop(bgm); ezSoundFree(bgm); }
            if (sting) ezSoundFree(sting);
            if (snd_next) { ezSoundStop(snd_next); ezSoundFree(snd_next); }
            return 1;
        }

        ezBeginFrame();
        fill_screen(0xff101018);
        /* update @0x451b80's order: the movie, result_grad, BG.str, the
         * panel, RSongDraw, ver.str, the numbers (drawPlayers), the stage
         * number (drawStageNumber - CV2 only: m_digits is loaded in the CV2
         * arm alone, resultctor.cpp:449-455, so outside CV2 it draws
         * nothing), the readout, the PLACE plate, the option strip,
         * AllCombo, the stage plate, then the fade. */
        ezPushAnchor(g_bg_anchor);
        if (bgvid)
            ez2_bga_video_draw(bgvid, frames / 60.0);
        ezPopAnchor();
        if (grad) {
            int gw = 0, gh = 0;

            ezTextureSize(grad, &gw, &gh);
            ezSetCombiner(0);
            ezSetBlend(9, 6);
            draw_texture(grad, -5.0f, -1.0f, 645.0f, (float)gh, 0xffffffff);
            ezSetBlend(5, 6);
        }
        ezPushAnchor(g_bg_anchor);
        if (bgclip && ez2_bga_clip_frames(bgclip) > 0)
            ez2_bga_clip_draw(bgclip, frames % ez2_bga_clip_frames(bgclip));
        ezPopAnchor();
        if (panel && ez2_bga_clip_frames(panel) > 0) {
            int n = ez2_bga_clip_frames(panel);
            ez2_bga_clip_draw(panel, frames < n ? frames : n - 1);
        }
        if (songdraw && ez2_bga_clip_frames(songdraw) > 0) {
            /* update2: `if (m_ef0.isDone()) m_ef0.seek(0x5f)` - RSongDraw
             * loops from frame 95 once it has played through. */
            int n = ez2_bga_clip_frames(songdraw);
            int fr = frames;

            if (fr >= n)
                fr = (n > 0x5f) ? 0x5f + (fr - n) % (n - 0x5f) : n - 1;
            ez2_bga_clip_draw(songdraw, fr);
        }
        if (ver && ez2_bga_clip_frames(ver) > 0)
            ez2_bga_clip_draw(ver, frames % ez2_bga_clip_frames(ver));
        if (readout && ez2_bga_clip_frames(readout) > 0) {
            int n = ez2_bga_clip_frames(readout);
            ez2_bga_clip_draw(readout, frames < n ? frames : n - 1);
        }
        if (songrank && ez2_bga_clip_frames(songrank) > 0)
            ez2_bga_clip_draw(songrank, frames % ez2_bga_clip_frames(songrank));
        if (effstrip && ez2_bga_clip_frames(effstrip) > 0) {
            int n = ez2_bga_clip_frames(effstrip);
            ez2_bga_clip_draw(effstrip, frames < n ? frames : n - 1);
        }
        if (allcombo && ez2_bga_clip_frames(allcombo) > 0) {
            /* AllCombo.str is attached with loop = 1 (ctor @0x451f10). */
            int n = ez2_bga_clip_frames(allcombo);
            ez2_bga_clip_draw(allcombo, frames % n);
        }
        if (stageplate && ez2_bga_clip_frames(stageplate) > 0) {
            int n = ez2_bga_clip_frames(stageplate);
            ez2_bga_clip_draw(stageplate, frames < n ? frames : n - 1);
        }
        if (sting && !played_sting && frames >= 155) {
            ezSoundPlay(sting, 0);
            played_sting = 1;
        }
        if (next_pending && !(sting && ezSoundPlaying(sting))) {
            if (snd_next)
                ezSoundPlay(snd_next, 0);
            next_pending = 0;
        }
        ezSetTextScale(g_font_ok ? 1 : 2);
        if (rounds > 0 && !stageplate) {
            snprintf(line, sizeof line, "STAGE %d/%d", stage, rounds);
            ezDrawText(SCREEN_W - 16 - (int)strlen(line) * (g_font_ok ? 9 : 8),
                       20, line, 0xff60c0ff);
        }
        if (!readout) {
            /* No readout clip in this tree: the numbers as text, so the
             * screen still says what happened. */
            y = 76;
            for (i = 0; i < 5; i++, y += 22) {
                snprintf(line, sizeof line, "%-5s %6ld", kJudge[i],
                         r->sc.counts[kIndex[i]]);
                ezDrawText(24, y, line, 0xffc0c0c0);
            }
            snprintf(line, sizeof line, "MAX COMBO %ld", r->sc.max_combo);
            ezDrawText(24, y + 12, line, 0xffc0c0c0);
            snprintf(line, sizeof line, "%ld   %.2f%%  %s", r->sc.score, rate,
                     ez2_rank_name(ez2_score_rank(rate)));
            ezDrawText(24, y + 40, line, 0xffffffff);
        }
        /* No 2P text stand-in: the battle result is its own set of clips
         * (Battle_Panel, battle_result_1p/2p/draw) and the port refuses a
         * duo credit until it draws them. */
        /* No "STAGE FAILED", no TOP FIVE table, no footer: the original
         * draws no free text on this screen (SCREEN-AUDIT.md 6.6) - the
         * fail is the header plate and PLACE_f, the place is one plate. */
        credit_plate_draw(root_for_result);
        draw_fade(fade_level(&fd, frames));
        ezEndFrame();
        if (frame_limit > 0 && frames == frame_limit - 1)
            take_shot(shot);
        ezPresent();
        frames++;

        nev = menu_events(ev, 32, TT_NONE);
        for (i = 0; i < nev; i++) {
            /* m419780 @0x419780: a seated side's keys 1/3/5 (0x0a/0x0c/0x0e,
             * P2 0x12/0x14/0x16) or cabinet slot 0, and case 1 reads it
             * only from tick 158 (`f2c48 >= 0x9e`). */
            int ch = ev[i].channel;
            int confirm = ch == EZ_IN_KEY1 || ch == EZ_IN_KEY3 ||
                          ch == EZ_IN_KEY5 || ch == EZ_IN_P2_KEY1 ||
                          ch == EZ_IN_P2_KEY3 || ch == EZ_IN_P2_KEY5;

            if (ev[i].down && confirm && frames >= 0x9e &&
                fd.leave_at < 0) {
                fade_leave(&fd, frames);
                next_pending = 1;
            }
        }
        if (frames >= result_ticks && fd.leave_at < 0) {
            fade_leave(&fd, frames);
            next_pending = 1;
        }
        frame_pace();
    }
    ez2_bga_video_free(bgvid);
    ez2_bga_clip_free(bgclip);
    ez2_bga_clip_free(panel);
    ez2_bga_clip_free(readout);
    ez2_bga_clip_free(songdraw);
    ez2_bga_clip_free(stageplate);
    ez2_bga_clip_free(allcombo);
    ez2_bga_clip_free(ver);
    ez2_bga_clip_free(songrank);
    ez2_bga_clip_free(effstrip);
    if (grad) ezTextureFree(grad);
    if (bgm) { ezSoundStop(bgm); ezSoundFree(bgm); }
    if (sting) ezSoundFree(sting);
    if (snd_next) { ezSoundStop(snd_next); ezSoundFree(snd_next); }
    return 0;
}

/* ---- the flavour screens: full-screen .str clips -------------------------
 *
 * Play one clip at its own 60 Hz until it ends, START skips it. Returns 0
 * only when the window closed. The optional sound is the clip's own (.ssf
 * beside it, or the sample the matched ctor names). */
static int run_clip_screen(ez2_bga_clip *clip, const char *sound_path,
                           int hold, int skippable,
                           int frame_limit, const char *shot)
{
    g_screen = "clip"; trace_screen();
    int frames = 0, total = ez2_bga_clip_frames(clip);
    /* `hold`: the screen lasts at least this many frames, the clip's last
     * frame HELD once it is done (DrawModeIntroDirector::update @0x46a200
     * re-seeks to f8 - 1; RankingDirector's states 5/6 count 420 ticks of
     * ModeIntro.wav). `skippable`: whether START ends it - neither of those
     * two reads any input. */
    int end = total;

    if (hold > end)
        end = hold;
    /* The screen's own last frame - the clip's end or the test bound,
     * whichever comes first - which is where the screenshot belongs. */
    int last = total;
    EzSound *snd = sound_path ? ezSoundLoad(sound_path) : 0;

    if (frame_limit >= 0 && (last <= 0 || frame_limit < last))
        last = frame_limit;
    /* ONCE, NOT LOOPED. createSample's second argument - the 1 on
       gameover.wav (src/directors.cpp:853) and ModeIntro.wav
       (src/modeselectctor.cpp, src/rankingctor.cpp:227) - is the STREAMED
       flag (bit 0 of KSample +0x04, src/ksoundds.cpp), not a loop flag.
       KSample::v4 @0x40d640 passes DSBPLAY_LOOPING only when play(1) asks
       or the sample is streamed - and a streamed sample's ring keeps
       "playing" silence past the end of the file (m40d700's fill), which is
       how the ranking's 420-tick interlude counts out under a 4.64 s voice:
       `f109d9c++ while playing()` (rankingtick.cpp, state 5). The voice
       sounds once. This screen used to loop it, and the owner heard
       ModeIntro start again under the held plate (2026-09-03). */
    if (snd)
        ezSoundPlay(snd, 0);

    while (ezPlatformPump()) {
        EzInputEvent ev[32];
        int nev, i, skip = 0;

        if (frame_limit >= 0 && frames >= frame_limit)
            break;
        if (end > 0 && frames >= end)
            break;

        ezBeginFrame();
        fill_screen(0xff000000);
        ez2_bga_clip_draw(clip, (total > 0 && frames >= total) ? total - 1
                                                                : frames);
        ezEndFrame();
        if (last > 0 && frames == last - 1)
            take_shot(shot);
        ezPresent();
        frames++;

        nev = menu_events(ev, 32, TT_NONE);
        for (i = 0; i < nev; i++)
            if (skippable && ev[i].down && ev[i].channel == EZ_IN_START)
                skip = 1;
        if (skip)
            break;
        frame_pace();                   /* the clip's own frame rate */
    }
    if (snd) {
        ezSoundStop(snd);
        ezSoundFree(snd);
    }
    return ezPlatformPump();
}

/* A MODE IN/OUT CLIP, straight from the matched ctor @0x46a260: the clip
 * with the mode's OWN text plate stored into layers 4 (mask) and 5 (plate),
 * slot 0 - modetext%02d(_m), numbered from 1 by the game's mode index,
 * which the port's ez2_mode enum matches with no translation. Mode_Intro
 * and Mode_Outro share the shape; the ctor's sample is the intro's only.
 * A missing clip skips the screen and says so - the session step still
 * completes. */
static int run_mode_clip(const char *root, const char *mode_name,
                         const char *str_ref, const char *snd_path,
                         int hold, int skippable,
                         int frame_limit, const char *shot)
{
    char path[2048], img[2048];
    ez2_bga_clip *clip;
    ez2_mode m = ez2_mode_from_name(mode_name);
    int rc;

    if (!ez2_vfs_resolve(root, str_ref, path, sizeof path) ||
        (clip = ez2_bga_clip_open(path)) == 0) {
        printf("(%s: clip missing - skipped)\n", str_ref);
        return 1;
    }

    if ((int)m >= 0 && (int)m < 12) {
        /* The paths go game-relative straight to set_texture: its
         * ezTextureLoad resolves case AND the .bmp->.abm fallback, which
         * ez2_vfs_resolve cannot - the ctor asks for .bmp and the tree
         * ships .abm, exactly the Block 4 lesson. */
        snprintf(img, sizeof img,
                 "system\\modeselect\\VF_ModeInOut\\modetext%02d_m.bmp",
                 (int)m + 1);
        ez2_bga_clip_set_texture(clip, 4, 0, img);
        snprintf(img, sizeof img,
                 "system\\modeselect\\VF_ModeInOut\\modetext%02d.bmp",
                 (int)m + 1);
        ez2_bga_clip_set_texture(clip, 5, 0, img);
    }

    rc = run_clip_screen(clip, snd_path, hold, skippable, frame_limit, shot);
    ez2_bga_clip_free(clip);
    return rc;
}

/* CV2MIX HAS NO MODE INTRO. `EZ2AC::runCv2Mix` @0x417a30
 * (../../src/runcv2mix.cpp) flags CV2, sets the mode name, loads the song
 * table and goes STRAIGHT to runSongSelect - it never calls runModeIntro,
 * where every other runner does (../../src/moderunner.cpp:894 and 1025,
 * ../../src/runspacemix.cpp:99).
 *
 * The port ran it for every mode, and what it drew was wrong twice over. The
 * plate comes from `modetext%02d.bmp` and only TWELVE ship (01..12) for
 * thirteen modes, so CV2 asked for a thirteenth, got nothing, and the clip
 * kept whatever cell 5 already held - which is why it looked like 5K ONLY's
 * screen. The original has its own version of that off-by-one, incidentally:
 * ModeSelectDirector's ctor @0x448550 fills `modeText[12]` in a `for (i = 0;
 * i < 12; i++)` and update2 indexes it `modeText[g_modeIndex]`, so mode 12
 * reads one past the end - straight into `modeTextM[0]`, the 5K ONLY MASK,
 * since the two arrays abut at 0x9528/0x9558 (../../include/modeselect.h).
 * Neither is worth reproducing when the screen does not run at all. */
static int mode_has_intro(const char *mode_name)
{
    return ez2_mode_from_name(mode_name) != EZ2_MODE_CV2;
}

static int run_mode_intro(const char *root, const char *mode_name,
                          int frame_limit, const char *shot)
{
    if (!mode_has_intro(mode_name))
        return 1;

    char snd[2048];

    /* The ctor names ModeIntro.wav; the tree ships ModeIntro.ssf. */
    if (!ez2_vfs_resolve(root, "system\\modeselect\\ModeIntro.wav",
                         snd, sizeof snd) &&
        !ez2_vfs_resolve(root, "system\\modeselect\\ModeIntro.ssf",
                         snd, sizeof snd))
        snd[0] = 0;
    /* DrawModeIntroDirector::update2 @0x46a1a0: `if (chart done && f230 >=
     * 0x1cc) notify(0)`, f230 counting ticks while the looped sample plays -
     * 460 ticks, the last frame held (update @0x46a200 re-seeks to f8 - 1),
     * no input read (SCREEN-AUDIT.md 2.3). */
    return run_mode_clip(root, mode_name,
                         "system\\modeselect\\VF_ModeInout\\Mode_Intro.str",
                         snd[0] ? snd : 0, 460, 0, frame_limit, shot);
}

/* THE RANKING'S INTERLUDE - RankingDirector states 5/6 (rankingtick.cpp:
 * 216-234, rankingupdate.cpp:290-315): once the name entry is done, or
 * skipped, and the stage is not the last (`g_elemCount < 2`) and this is
 * not CV2, the director blacks the frame, draws Mode_Intro.str with the
 * mode's plate in cells 4/5 (rankingctor.cpp:225-243 builds it exactly as
 * DrawModeIntro does) and plays ModeIntro.wav, for 420 ticks, reading no
 * input. The same assets as the mode intro, held. */
static int run_mode_interlude(const char *root, const char *mode_name,
                              int frame_limit, const char *shot)
{
    char snd[2048];

    if (!ez2_vfs_resolve(root, "system\\modeselect\\ModeIntro.wav",
                         snd, sizeof snd) &&
        !ez2_vfs_resolve(root, "system\\modeselect\\ModeIntro.ssf",
                         snd, sizeof snd))
        snd[0] = 0;
    return run_mode_clip(root, mode_name,
                         "system\\modeselect\\VF_ModeInout\\Mode_Intro.str",
                         snd[0] ? snd : 0, 420, 0, frame_limit, shot);
}


/* One per-song placement waiting for its name. */
typedef struct {
    char mode[24];
    char key[EZ2_STAGE_NAME];
    int  tier;
    int  place;
    int  score;
} PendingName;

/* THE RANKING SCREEN IS NAME ENTRY - the game's flow, per the owner: the
 * RESULT places the score (@0x450690's pass) and this screen asks for the
 * name that goes on it, feeding the per-song tables song select shows
 * (readRanking @0x430cf0). On factory-default tables nearly every finished
 * 1P session places, which is why the screen shows up after almost every
 * credit. The mode-wide table (ranking_<mode>.bin, read the way the
 * screen's own loader @0x4580e0 reads it) is drawn as the backdrop; whether
 * the screen also WRITES that table has not been read, so the port does not.
 *
 * Scratch turns the letter, keys 1/5 move the cursor, START confirms. When
 * the frame budget or the timer runs out the current name stands - a
 * cabinet's name entry times out too. */
/* THE RANKING SCREEN - the mode-wide table on the wheel's own row art.
 *
 * One row is m4574c0 @0x4574c0 (call-exact, src/rankingrow.cpp): the
 * four-digit place (20x37 white_entry cells, leading zeros suppressed, the
 * ones digit always drawn), the dot glyph tucked 5 back, the eight
 * 16x16 nrf glyphs through the kEntryChars map, and the seven 19x18
 * scfont digits on a line 18 below - white for the player's own place,
 * 0x646464 grey otherwise. The column walk is m459870 @0x459870 (100%):
 * rows 46 apart from y=189 down to 465, the columns at x=63 and x=383
 * (src/rankingupdate.cpp's own calls). The attract drifts the scroll; the
 * game's wheel physics (update2's tween) drive it when a player is
 * turning, which the port does not model yet. */
typedef struct {
    EzTexture *place[11];      /* white_entry_0..9 + the dot at [10] */
    EzTexture *glyph[50];      /* nrf_00..49 */
    EzTexture *score[10];      /* scfont_0..9 */
    signed char map[128];      /* kEntryChars @0x4ae454 inverted */
} RankArt;

static void rank_art_load(RankArt *a)
{
    static const char order[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789<>()*^_/-;. eb";
    char p[80];
    int i;

    memset(a, 0, sizeof *a);
    for (i = 0; i < 128; i++)
        a->map[i] = -1;
    for (i = 0; i < 10; i++) {
        snprintf(p, sizeof p, "system\\ranking\\white_entry_%1d.bmp", i);
        a->place[i] = ezTextureLoad(p);
        snprintf(p, sizeof p, "system\\ranking\\font\\scfont_%1d.bmp", i);
        a->score[i] = ezTextureLoad(p);
    }
    a->place[10] = ezTextureLoad("system\\ranking\\white_entry_10.bmp");
    for (i = 0; i < 50 && order[i]; i++) {
        snprintf(p, sizeof p, "system\\ranking\\font\\nrf_%02d.bmp", i);
        a->glyph[i] = ezTextureLoad(p);
        a->map[(unsigned char)order[i]] = (signed char)i;
    }
}

static void rank_art_free(RankArt *a)
{
    int i;

    for (i = 0; i < 11; i++) if (a->place[i]) ezTextureFree(a->place[i]);
    for (i = 0; i < 50; i++) if (a->glyph[i]) ezTextureFree(a->glyph[i]);
    for (i = 0; i < 10; i++) if (a->score[i]) ezTextureFree(a->score[i]);
    memset(a, 0, sizeof *a);
}

/* m4574c0, transcribed: `c` is the ZERO-BASED place. */
static void rank_row(const RankArt *a, const ez2_mode_ranking *mr,
                     float x, float y, int c, int white, int alpha)
{
    unsigned color = ((unsigned)alpha << 24) | (white ? 0xffffffu : 0x646464u);
    float cx = x, gx;
    int place = 1000, n = 4, i, q, digit, score;

    ezSetBlend(2, 2);
    do {
        q = (c + 1) / place;
        digit = q % 10;
        if ((q > 0 || place == 1) && a->place[digit])
            draw_texture(a->place[digit], cx, y, 20.0f, 37.0f, color);
        cx += 20.0f;
        place /= 10;
    } while (--n != 0);

    cx -= 5.0f;
    if (a->place[10])
        draw_texture(a->place[10], cx, y, 20.0f, 37.0f, color);
    cx += 12.0f;

    gx = cx;
    for (i = 0; i < 8; i++) {
        unsigned char ch = (c < EZ2_MODERANK_NAMED)
                               ? (unsigned char)mr->name[c][i] : 0;

        if (ch && ch < 128 && a->map[ch] >= 0 && a->glyph[(int)a->map[ch]])
            draw_texture(a->glyph[(int)a->map[ch]], gx + 10.0f, y,
                         16.0f, 16.0f, color);
        gx += 16.0f;
    }

    y += 18.0f;
    gx = cx;
    place = 1000000;
    score = (c >= 0 && c < EZ2_MODERANK_SLOTS) ? mr->score[c] : 0;
    n = 7;
    do {
        digit = score / place;
        if (digit > 10)
            digit = 0;
        if (a->score[digit % 10])
            draw_texture(a->score[digit % 10], gx + 10.0f, y,
                         19.0f, 18.0f, color);
        score -= digit * place;
        gx += 18.0f;
        place /= 10;
    } while (--n != 0);
}

/* One column - m459870 @0x459870, BOTH halves. The function is one source
 * written twice, switched on countListA(): a single field gets base 189, a
 * bottom edge of 465 and two rows of lead; two fields get 129 / 451 / three
 * rows of lead plus the pair of masking bars that clip the strips above 129
 * and below 444. `sel` is that side's own place, drawn WHITE, and `alpha`
 * is the screen's fade-in - both were fixed in the port before. */
static void rank_column(const RankArt *a, const ez2_mode_ranking *mr,
                        float x, float t, int sel, int alpha, int two_up)
{
    float base = two_up ? 129.0f : 189.0f;
    float edge = two_up ? 451.0f : 465.0f;
    float pin  = two_up ? 138.0f : 92.0f;
    int   lead = two_up ? 3 : 2;
    int   row = (int)t / 46 - lead;
    float y = (float)((int)(t * 0.0217391308f) * 46) + (base - t);

    if (pin > t) {
        y = base;
        row = 0;
    }
    while (edge > y) {
        if (row >= 0 && row < EZ2_MODERANK_SLOTS)
            rank_row(a, mr, x, y, row, row == sel, alpha);
        y += 46.0f;
        row++;
    }
    if (two_up) {
        /* m459870's tail2: the two-up copy paints over the strips the
         * columns would otherwise run into. */
        ezSetBlend(9, 1);
        ezPushAnchor(EZ_ANCHOR_CANVAS);
        {
            int cw = SCREEN_W, ch = SCREEN_H;
            ezGetCanvas(&cw, &ch);
            ezFillRect(0, 0, cw, 129, 0xff000000);
            ezFillRect(0, 444, cw, ch - 444, 0xff000000);
        }
        ezPopAnchor();
        ezSetBlend(5, 6);
    }
}

/* WHERE THIS SESSION LANDS IN THE MODE-WIDE TABLE. m4570a0 @0x4570a0's own
 * insert point: the first slot whose score is STRICTLY less than the
 * session's, so a tie leaves the incumbent above. 99 is "did not place",
 * which is the value `rank[2]` @0x109b48 carries and the value the ramp
 * below tests against. */
static int mode_rank_place(const ez2_mode_ranking *mr, long score)
{
    int i;

    for (i = 0; i < EZ2_MODERANK_SLOTS; i++)
        if ((long)mr->score[i] < score)
            return i;
    return EZ2_MODERANK_SLOTS;
}

static int run_ranking_screen(const char *root, const char *mode_name,
                              long session_score, int frame_limit,
                              const char *shot)
{
    g_screen = "ranking"; trace_screen();
    ez2_mode_ranking mr;
    RankArt art;
    ez2_bga_video *bgvid = 0;
    ez2_bga_clip *bgclip = 0;
    EzSound *sfx_fall = 0;
    char pp[2048];
    /* update2 @0x45bc30's state machine, states 1..3. `t` is the scroll in
     * pixels (46 to a row), `alpha` the row fade, `state` the arm. */
    float t = 0.0f, target = 0.0f;
    int frames = 0, alive = 1, alpha = 0, state = 1, place, two_up;

    /* A duo session shows the game's own second spelling -
     * ranking_<mode>_battle.bin (RankingDirector's ctor @0x457a90). */
    ez2_mode_ranking_load(root, mode_name, NULL, g_p2_join, &mr);
    rank_art_load(&art);
    two_up = g_p2_join ? 1 : 0;
    place = mode_rank_place(&mr, session_score);
    if (ez2_vfs_resolve(root, "system\\ranking\\BG\\Ranking_bg.spv",
                        pp, sizeof pp))
        bgvid = ez2_bga_video_open(pp);
    if (ez2_vfs_resolve(root, "system\\ranking\\BG\\rankingbg.str",
                        pp, sizeof pp))
        bgclip = ez2_bga_clip_open(pp);
    /* sample[1] @0x109d88 - `rankingfall`, the tick the ramp plays on every
     * row it crosses (the ctor's manifest @0x457a90). */
    if (ez2_vfs_resolve(root, "system\\ranking\\rankingfall.ssf",
                        pp, sizeof pp) ||
        ez2_vfs_resolve(root, "system\\ranking\\rankingfall.wav",
                        pp, sizeof pp))
        sfx_fall = ezSoundLoad(pp);

    while (alive && ezPlatformPump()) {
        EzInputEvent ev[16];
        int nev;

        if (frame_limit >= 0 && frames >= frame_limit)
            break;

        ezBeginFrame();
        fill_screen(0xff06080f);
        /* THIS SCREEN'S BACKDROP IS ITSELF A LAYOUT - it carries "PROFILE /
         * PLEASE ENTER YOUR NAME" and the board's own frame in its art, so
         * scaling it up to the canvas takes the words off the top. It gets
         * the gutter treatment instead: the real backdrop at its own size in
         * the middle, a scaled copy clipped to the two side columns. Nothing
         * cropped, no black. The video's second pass goes through redraw
         * because draw only paints on a decoded frame. */
        {
            int cw = SCREEN_W, ch = SCREEN_H, half;

            ezGetCanvas(&cw, &ch);
            half = (cw - SCREEN_W) / 2;

            if (bgvid)
                ez2_bga_video_draw(bgvid, frames / 60.0);
            if (bgclip && ez2_bga_clip_frames(bgclip) > 0)
                ez2_bga_clip_draw(bgclip,
                                  frames % ez2_bga_clip_frames(bgclip));

            /* No gutter pass under ui-mode cover: the base anchor already
             * covered the whole canvas with the draws above, and a second
             * clipped copy would re-composite the additive clip layers over
             * themselves - visibly brighter side columns. The crop that
             * cover costs this screen is that mode's documented trade-off. */
            if (g_ui_anchor != EZ2_ANCHOR_COVER &&
                g_bg_anchor == EZ2_ANCHOR_COVER && half > 0) {
                int col;

                ezPushAnchor(EZ_ANCHOR_COVER);
                for (col = 0; col < 2; col++) {
                    if (col == 0)
                        ezSetClipRect(0, 0, half, ch);
                    else
                        ezSetClipRect(half + SCREEN_W, 0,
                                      cw - half - SCREEN_W, ch);
                    if (bgvid)
                        ez2_bga_video_redraw(bgvid);
                    if (bgclip && ez2_bga_clip_frames(bgclip) > 0)
                        ez2_bga_clip_draw(bgclip,
                                          frames % ez2_bga_clip_frames(bgclip));
                }
                ezClearClip();
                ezPopAnchor();
            }
        }

        /* HOW MANY COLUMNS IS THE FIELD, NOT A LAYOUT CHOICE.
         * rankingupdate.cpp:128-136 - `countListA() == 2` draws x=63 and
         * x=383, each side its own scroll and its own place; ONE player
         * draws a SINGLE column at x=400. The port used to draw the
         * two-player pair for a solo session, with the right half offset by
         * a whole table, which is nowhere in the original. */
        if (two_up) {
            rank_column(&art, &mr, 63.0f, t, place, alpha, 1);
            rank_column(&art, &mr, 383.0f, t, place, alpha, 1);
        } else {
            rank_column(&art, &mr, 400.0f, t, place, alpha, 0);
        }
        ezSetBlend(5, 6);
        ezSetTextScale(g_font_ok ? 1 : 2);
        ezEndFrame();
        if (frame_limit > 0 && frames == frame_limit - 1)
            take_shot(shot);
        ezPresent();
        frames++;

        /* update2 @0x45bc30, states 1 and 2. State 1 fades the rows in ten
         * steps of alpha a tick; state 2 RAMPS the scroll to this session's
         * own place - it does not drift, and the port's constant 0.75 a
         * frame was an invention that walked the whole table and wrapped.
         *
         * The ramp is two-phase, and both halves are the original's:
         * below half the target it MULTIPLIES (x1.5 + 0.2 - the +0.2 is
         * what lifts it off a standing zero, since x1.5 alone never
         * leaves it), and past half it halves the remaining gap. Under
         * half a pixel it snaps. Every row boundary crossed plays
         * rankingfall. */
        if (state == 1) {
            alpha += 10;
            if (alpha > 255) {
                alpha = 255;
                state = 2;
            }
        } else if (state == 2) {
            int was = (int)t / 46;

            if (place < EZ2_MODERANK_SLOTS) {
                target = (float)place * 46.0f;
                if (target * 0.5f > t)
                    t = t * 1.5f + 0.2f;
                else
                    t = (target - t) * 0.5f + t;
            }
            if ((double)(target - t) < 0.5)
                t = target;
            if ((int)t / 46 != was && sfx_fall) {
                ezSoundStop(sfx_fall);
                ezSoundPlay(sfx_fall, 0);
            }
            if (t == target)
                state = 3;
        }

        /* update2 @0x45bc30 reads no exit key on the scroll face - the
         * screen leaves on its own after the ramp (SCREEN-AUDIT.md 7.7). */
        nev = menu_events(ev, 16, TT_NONE);
        (void)nev;
    }
    if (sfx_fall) ezSoundFree(sfx_fall);
    ez2_bga_video_free(bgvid);
    ez2_bga_clip_free(bgclip);
    rank_art_free(&art);
    return 1;
}

/* THE CHANNEL SELECT - the radio modes' course pick. On the cabinet this
 * is SongSelectDirector with channels for rows (the ctor's radio arm loads
 * channel_disc/channel_info art into the same wheel slots the songs use);
 * the port gives it its own screen on the shared model. Two behaviours
 * from PORT-DELTAS are the load-bearing ones: the radio wheel is UN-EASED -
 * the handlers step the cursor directly, no chase - and the previews come
 * from the family's own directory (all four ship: preview_radio,
 * preview_5radio, preview_10radio, preview_14radio). The channel's own
 * ranking table (ranking_<mode>_<channel>.bin) shows on the way in. */
static const char *radio_family(ez2_mode m)
{
    switch (m) {
    case EZ2_MODE_5RADIO:  return "5radio";
    case EZ2_MODE_RADIO:   return "radio";
    case EZ2_MODE_10RADIO: return "10radio";
    case EZ2_MODE_14RADIO: return "14radio";
    default:               return 0;
    }
}

static int run_channel_select(const char *root, const char *mode_name,
                              const ez2_stageini *courses,
                              const ez2_course **out,
                              int frame_limit, const char *shot, int auto_go)
{
    g_screen = "channel"; trace_screen();
    const char *fam = radio_family(ez2_mode_from_name(mode_name));
    ez2_bga_video *bg = 0;
    ez2_bga_clip *bgclip = 0;
    EzSound *prev = 0, *snd_move = 0, *snd_decide = 0;
    EzTexture *disc = 0, *info = 0;
    /* drawWheel @0x433180 / drawEntry @0x432ac0: every channel whose
     * wrapped position is within +-150 units is a 202x200 disc at x = 49,
     * y = sin(pos * 1.28 samples of the 1024-entry turn) * 330 + 130, the
     * shared `channel_disc\common\radiomask.bmp` under it with blend
     * (9,6) and the channel's own disc additively; the scroll chases the
     * cursor by thirds (update2's radio arm); then CourseLayout.str,
     * info_Panel.str parked on frame 15, and drawRankTable at (120,89)
     * with eight rows 37 apart (SCREEN-AUDIT.md 4.6-4.8). */
    EzTexture *discs[64], *mask = 0;
    ez2_bga_clip *layout = 0, *infopanel = 0;
    float scroll = 0.0f;
    int ndiscs = 0;
    /* The same 80 s clock as the song select (this IS the song select:
     * SongSelectDirector with f78 in 6..9); at zero the radio modes confirm
     * outright with DECIDE - update2's `f_bfdb4 = 7` arm. */
    int secs = 80, subsec = 0;
    RankArt art;
    ez2_mode_ranking mr;
    char pp[2048], rel[300];
    int frames = 0, cur = 0, picked = 0, art_for = -1, prev_for = -1;
    int idle = 0;
    /* The hold-to-spin counters, one per direction - see the block in the
     * loop below for the rule they implement. */
    int hold_up = 0, hold_down = 0, rep_up = 0, rep_down = 0;
    /* The rank panel's gate and ease - g_1b2eb74 (FX4) and update2
     * @0x446540's ramp, the same as the song wheel's (see draw_select). */
    int rank_on = 0, rank_bright = 0;
    float rank_ramp = 0.0f, rank_slide = 0.0f;
    Fade fd;

    if (!courses || courses->count <= 0)
        return 0;
    rank_art_load(&art);
    memset(&mr, 0, sizeof mr);
    memset(discs, 0, sizeof discs);
    if (fam) {
        int i;

        for (i = 0; i < courses->count && i < 64; i++) {
            snprintf(rel, sizeof rel, "system\\Channel_Disc\\%s\\%s.bmp", fam,
                     courses->courses[i].key);
            discs[i] = ezTextureLoad(rel);
        }
        ndiscs = i;
        mask = ezTextureLoad("system\\channel_disc\\common\\radiomask.bmp");
    }
    if (ez2_vfs_resolve(root, "System\\SongSelect\\CourseLayout.str", pp, sizeof pp))
        layout = ez2_bga_clip_open(pp);
    if (ez2_vfs_resolve(root, "System\\SongSelect\\info_Panel.str", pp, sizeof pp))
        infopanel = ez2_bga_clip_open(pp);
    if (ez2_vfs_resolve(root, "system\\SongSelect\\bg\\SongSelect_BG.spv",
                        pp, sizeof pp))
        bg = ez2_bga_video_open(pp);
    if (ez2_vfs_resolve(root,
                        "system\\SongSelect\\bg\\default\\songselect_bg.str",
                        pp, sizeof pp))
        bgclip = ez2_bga_clip_open(pp);
    if (ez2_vfs_resolve(root, "system\\SongSelect\\select.ssf", pp, sizeof pp))
        snd_move = ezSoundLoad(pp);
    if (ez2_vfs_resolve(root, "system\\SongSelect\\Decide.ssf", pp, sizeof pp))
        snd_decide = ezSoundLoad(pp);
    fade_reset(&fd);

    while (ezPlatformPump()) {
        EzInputEvent ev[16];
        int nev, k;

        if (picked && fade_gone(&fd, frames)) {
            *out = &courses->courses[cur];
            break;
        }
        if (!picked) {
            subsec++;
            if (subsec == 60) {
                secs--;
                subsec = 0;
                if (secs < 10)
                    timecount_play(root);
            }
            if (secs <= 0) {
                secs = 0;
                picked = 1;
                fade_leave(&fd, frames);
                if (snd_decide) ezSoundPlay(snd_decide, 0);
            }
        }
        if (!picked && auto_go && frames >= 30) {
            *out = &courses->courses[cur];
            take_shot(shot);
            picked = 1;
            fade_leave(&fd, frames);
        }
        if (frame_limit >= 0 && frames >= frame_limit) {
            *out = &courses->courses[cur];
            break;
        }

        /* The cursor channel's art and table, keyed like the song wheel's. */
        if (art_for != cur) {
            art_for = cur;
            if (disc) { ezTextureFree(disc); disc = 0; }
            if (info) { ezTextureFree(info); info = 0; }
            if (fam) {
                snprintf(rel, sizeof rel, "system\\Channel_Disc\\%s\\%s.bmp",
                         fam, courses->courses[cur].key);
                disc = ezTextureLoad(rel);
                snprintf(rel, sizeof rel, "system\\Channel_info\\%s\\%s.bmp",
                         fam, courses->courses[cur].key);
                info = ezTextureLoad(rel);
            }
            ez2_mode_ranking_load(root, mode_name, courses->courses[cur].key,
                                  0, &mr);
        }
        /* The preview from the family's own directory, after the select's
         * thirty-tick dwell. */
        idle++;
        if (prev_for != cur && idle > EZ2_WHEEL_IDLE_PREVIEW && fam) {
            if (prev) { ezSoundStop(prev); ezSoundFree(prev); prev = 0; }
            prev_for = cur;
            snprintf(rel, sizeof rel, "system\\preview_%s\\%s.ssf", fam,
                     courses->courses[cur].key);
            if (ez2_vfs_resolve(root, rel, pp, sizeof pp) &&
                (prev = ezSoundLoad(pp)) != 0)
                ezSoundPlay(prev, 1);
        }

        ezBeginFrame();
        fill_screen(0xff101018);
        /* The backdrop, and only the backdrop, takes the canvas. */
        ezPushAnchor(g_bg_anchor);
        if (bg)
            ez2_bga_video_draw(bg, frames / 60.0);
        if (bgclip && ez2_bga_clip_frames(bgclip) > 0)
            ez2_bga_clip_draw(bgclip, frames % ez2_bga_clip_frames(bgclip));
        ezPopAnchor();

        /* The scroll chases the cursor by thirds of the ring-shortest way
         * (songselectupdate2.cpp:1206-1224), snapping inside one unit. */
        {
            float n100 = (float)(courses->count * 100);
            float target = (float)(cur * 100);
            float d = target - scroll;

            if (d > (float)(courses->count * 50))
                scroll -= (n100 - d) * 0.33333334f;
            else {
                if ((float)(-courses->count * 50) > d)
                    d = n100 + d;
                scroll += d * 0.33333334f;
            }
            if (1.0f > d && d > -1.0f)
                scroll = target;
            if (scroll > n100) scroll -= n100;
            if (0.0f > scroll) scroll += n100;
        }
        {
            int i;

            for (i = 0; i < ndiscs; i++) {
                float pos = (float)(i * 100) - scroll;
                float ang, y;

                if (pos > (float)(courses->count * 50))
                    pos -= (float)(courses->count * 100);
                if ((float)(-courses->count * 50) > pos)
                    pos += (float)(courses->count * 100);
                if (!(pos > -150.0f && 150.0f > pos))
                    continue;
                ang = (float)(int)(pos * 1.28f) * (6.2831853f / 1024.0f);
                y = (float)sin(ang) * 330.0f + 130.0f;
                ezSetCombiner(0);
                if (mask) {
                    ezSetBlend(9, 6);
                    draw_texture(mask, 49.0f, y, 202.0f, 200.0f, 0xffffffff);
                }
                if (discs[i]) {
                    ezSetBlend(2, 2);
                    draw_texture(discs[i], 49.0f, y, 202.0f, 200.0f, 0xffffffff);
                }
            }
            ezSetBlend(5, 6);
        }
        if (layout && ez2_bga_clip_frames(layout) > 0)
            ez2_bga_clip_draw(layout, frames % ez2_bga_clip_frames(layout));
        if (infopanel && ez2_bga_clip_frames(infopanel) > 0) {
            int n = ez2_bga_clip_frames(infopanel);

            ez2_bga_clip_draw(infopanel, frames < n ? frames : (n > 15 ? 15 : n - 1));
        }
        if (info)
            draw_texture(info, 24.0f, 96.0f, 0.0f, 0.0f, 0xffffffff);
        (void)disc;

        /* drawRankTable(120, 89): eight rows, 37 apart - BEHIND THE RANK
         * PANEL'S GATE. drawRankTable @0x432bb0 offsets every glyph by
         * `f_20c69c - k_tableOriginX` (the slide, 0..213, minus 213: it
         * comes in from the left) and tints it `f_20c698` in all four
         * channels (the brightness), and both are driven by update2's ramp
         * off g_1b2eb74 - so at rest the table is 213 px off to the left
         * at brightness 0: invisible. The port drew it at rest, full
         * bright, over the disc column (the owner's "quite broken",
         * 2026-09-03). */
        if (rank_on) {
            rank_ramp += 16.0f;
            if (rank_ramp >= 300.0f) rank_ramp = 300.0f;
            rank_slide += (300.0f - rank_ramp) * 0.02f * 4.0f;
            if (rank_slide >= 213.0f) rank_slide = 213.0f;
            rank_bright += 0x19;
            if (rank_bright >= 0xfe) rank_bright = 0xff;
        } else {
            rank_ramp = 0.0f;
            rank_slide -= 25.0f;
            if (rank_slide <= 1.0f) rank_slide = 0.0f;
            rank_bright -= 0x19;
            if (rank_bright <= 1) rank_bright = 0;
        }
        if (rank_bright > 0) {
            int r;
            for (r = 0; r < 8; r++)
                rank_row(&art, &mr, 120.0f + rank_slide - 213.0f,
                         89.0f + (float)r * 37.0f, r, 0, rank_bright);
        }

        /* No caption, no legend: the level is not drawn on this page, only
         * published on confirm (SCREEN-AUDIT.md 4.17). */
        timefont_draw(secs);
        draw_fade(fade_level(&fd, frames));
        ezEndFrame();
        if (frame_limit > 0 && frames == frame_limit - 1)
            take_shot(shot);
        ezPresent();
        frames++;

        /* HOLD TO SPIN. inputRadioMix @0x43cf30's own repeat, which the port
         * did not have at all: a control held past the 150-tick arm
         * (`heldFor(0x1e) >= 0x96`) starts a counter, and the counter firing
         * at **>= 5** steps the wheel AND resets itself - so the channels
         * advance once every five ticks for as long as it is held, not once
         * per tick the way the song wheel's un-resetting counter does. The
         * two directions are `else if` here, not two independent tests, so
         * both held at once is one step, not a cancelling pair. */
        if (!picked) {
            int up_now = ezInputDown(EZ_IN_SCRATCH_UP);
            int dn_now = ezInputDown(EZ_IN_SCRATCH_DOWN);
            int step = 0;

            hold_up   = up_now ? hold_up + 1 : 0;
            hold_down = dn_now ? hold_down + 1 : 0;
            if (!up_now) rep_up = 0;
            if (!dn_now) rep_down = 0;
            if (hold_up >= EZ2_WHEEL_HOLD_ARM)   rep_up++;
            if (hold_down >= EZ2_WHEEL_HOLD_ARM) rep_down++;

            if (rep_up >= EZ2_WHEEL_REP_RADIO) {
                rep_up = 0;
                step = -1;
            } else if (rep_down >= EZ2_WHEEL_REP_RADIO) {
                rep_down = 0;
                step = 1;
            }
            if (step) {
                cur = (cur + courses->count + step) % courses->count;
                idle = 0;
                if (snd_move) {
                    ezSoundStop(snd_move);
                    ezSoundPlay(snd_move, 0);
                }
            }
        }

        nev = menu_events(ev, 16, TT_NONE);
        for (k = 0; k < nev; k++) {
            if (!ev[k].down || picked)
                continue;
            switch (ev[k].channel) {
            case EZ_IN_SCRATCH_UP:
                /* Direct, no ease - the radio handlers' own shape: a bare
                 * `f84 -= 1` with no chart reset and no angle step, unlike
                 * every other wheel in the file. Channel 0x0f steps DOWN the
                 * index here where the song wheel steps up. */
                cur = (cur + courses->count - 1) % courses->count;
                idle = 0;
                if (snd_move) { ezSoundStop(snd_move); ezSoundPlay(snd_move, 0); }
                break;
            case EZ_IN_SCRATCH_DOWN:
                cur = (cur + 1) % courses->count;
                idle = 0;
                if (snd_move) { ezSoundStop(snd_move); ezSoundPlay(snd_move, 0); }
                break;
            case EZ_IN_EFFECT4:
                rank_on = !rank_on;        /* g_1b2eb74 toggles */
                break;
            /* The confirm is the white keys - inputRadioMix's arm
             * (src/songselectinput.cpp:1738-1771) tests `getState(0x0a /
             * 0x0c / 0x0e) == 2`, P1's keys 1/3/5 - not START, which on
             * this screen is the join (SCREEN-AUDIT.md 4.5). */
            case EZ_IN_KEY1: case EZ_IN_KEY3: case EZ_IN_KEY5:
                picked = 1;
                fade_leave(&fd, frames);
                if (snd_decide) ezSoundPlay(snd_decide, 0);
                break;
            default:
                break;
            }
        }
        frame_pace();
    }

    if (prev) { ezSoundStop(prev); ezSoundFree(prev); }
    if (snd_move) ezSoundFree(snd_move);
    if (snd_decide) ezSoundFree(snd_decide);
    {
        int i;

        for (i = 0; i < ndiscs; i++)
            if (discs[i]) ezTextureFree(discs[i]);
    }
    if (mask) ezTextureFree(mask);
    ez2_bga_clip_free(layout);
    ez2_bga_clip_free(infopanel);
    /* Phases 8/9 for the radio family: the channel's eyecatch with the
     * Stage_1 plate before the first stage (update2:955-985). */
    if (picked && ezPlatformPump())
        run_eyecatch(root, mode_name, courses->courses[cur].key, 1,
                     frame_limit, shot);
    if (disc) ezTextureFree(disc);
    if (info) ezTextureFree(info);
    rank_art_free(&art);
    ez2_bga_clip_free(bgclip);
    ez2_bga_video_free(bg);
    return *out != 0;
}

/* THE IN-GAME COURSE WHEEL - a pool course's between-stage pick, on
 * InGameSongSelect's own ellipse (m425b40 @0x425b40, read in
 * src/ingamewheel.cpp): entries 100 apart on a count*100 ring, culled
 * outside +-450, the y from sin(pos*0.8) and the x from cos(|pos|*0.6),
 * both scaled -250 and biased 240, shrinking 128 - |pos|/2 to a floor of
 * ten and dimming past a hundred - and the scroll eased a third of the
 * ring-shortest way, the same ease the name-entry wheel cites as "the
 * in-game wheel's". The 1P field base (the original's f4c) is taken as a
 * fixed 40 until the skin exposes its own. Runs only interactively - the
 * scripted path keeps its seeded pre-draw. */
/* THE RADIO COURSE'S EYECATCH - EZ2AC::crossFade @0x415200 (src/moderunner.
 * cpp:552), which runRadioMix @0x416d60 and its three twins call before
 * every stage but the first (`if (stage >= 1) crossFade(eyecatch, mask,
 * plate, 10)`): the channel's `Channel_Eyecatch\<family>\<channel>.bmp`
 * additively at (0,0), `common\Stage_Mask.bmp` with blend (9,6) at (-2,-2),
 * `common\Stage_<n>.bmp` additively at (-2,-2), under a fade that steps
 * `setFade(level)` from 0 to 255 by ten - twenty-six frames, no input,
 * then straight into the main game. The runner never re-selects between
 * stages: the song select runs ONCE before its loop, and the wheel the
 * port used to show here was borrowed from InGameSongSelect, an in-game
 * overlay that every shipped .gds leaves at Use=0 (SCREEN-AUDIT.md 4.1). */
static int run_eyecatch(const char *root, const char *mode_name,
                        const char *channel, int stage_no,
                        int frame_limit, const char *shot)
{
    g_screen = "eyecatch"; trace_screen();
    const char *fam = radio_family(ez2_mode_from_name(mode_name));
    char rel[300];
    EzTexture *pic = 0, *mask = 0, *plate = 0;
    int level, frames = 0;

    (void)root;
    if (!fam)
        return 1;
    snprintf(rel, sizeof rel, "system\\Channel_Eyecatch\\%s\\%s.bmp", fam,
             channel);
    pic = ezTextureLoad(rel);
    mask = ezTextureLoad("system\\Channel_Eyecatch\\common\\Stage_Mask.bmp");
    snprintf(rel, sizeof rel, "system\\Channel_Eyecatch\\common\\Stage_%d.bmp",
             stage_no);
    plate = ezTextureLoad(rel);

    for (level = 0; level <= 255 && ezPlatformPump(); level += 10) {
        if (frame_limit >= 0 && frames >= frame_limit)
            break;
        ezBeginFrame();
        fill_screen(0xff000000);
        ezSetCombiner(0);
        ezSetBlend(2, 2);
        if (pic)   draw_texture(pic, 0.0f, 0.0f, 0.0f, 0.0f, 0xffffffff);
        ezSetBlend(9, 6);
        if (mask)  draw_texture(mask, -2.0f, -2.0f, 0.0f, 0.0f, 0xffffffff);
        ezSetBlend(2, 2);
        if (plate) draw_texture(plate, -2.0f, -2.0f, 0.0f, 0.0f, 0xffffffff);
        ezSetBlend(5, 6);
        draw_fade(level);
        ezEndFrame();
        if (level + 10 > 255)
            take_shot(shot);
        ezPresent();
        frames++;
        frame_pace();
    }
    if (pic)   ezTextureFree(pic);
    if (mask)  ezTextureFree(mask);
    if (plate) ezTextureFree(plate);
    return ezPlatformPump();
}

static int run_name_entry(const char *root, const char *mode_name,
                          char *name_io, size_t name_n, long session_score,
                          int frame_limit, const char *shot)
{
    g_screen = "name"; trace_screen();
    /* The game's own picker charset - kEntryChars @0x4ae454, fifty
     * characters, one per r_fon_%02d glyph; 48 and 49 are the END and DEL
     * slots the wheel clamps to, never typed. */
    static const char charset[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789<>()*^_/-;. eb";
    ez2_mode_ranking mr;
    char name[EZ2_RANK_NAME + 1], snd[2048];
    EzSound *bgm = 0, *sfx_turn = 0, *sfx_move = 0, *sfx_ok = 0;
    /* THE RANKING COLUMN BEHIND THE NAME. The 1P face of the ranking
     * director draws m459870(400, f109b58, 0) in the entry states too
     * (rankingupdate.cpp:134-136, 205-208): the mode-wide 99-row table
     * scrolled to this session's row, the row itself drawn white with the
     * session's score, and the letters landing in it AS THEY ARE TYPED
     * (rankingname.cpp writes each glyph into the table row at
     * f109b48 * 50). `1p_name.str` is the highlight bar beside that column
     * - which is why, drawn without the column, it was a "strange box" on
     * the middle right (the owner, 2026-09-03). THE COLUMN DOES NOT SCROLL
     * ON THIS FACE: state 1 hands the VRanking face to state 3 directly
     * (`f10 = (g_1b2f024 != 0) + 2`, rankingtick.cpp:131), skipping the
     * ramp state, and the ctor never seeds f109b58 as a scroll, so the
     * column sits at its pin (rows from the top at 189; an unplaced
     * session forces the same 92). Only the alpha ramps, by ten a tick. */
    RankArt art;
    int place, calpha = 0;
    const float t = 92.0f;
    /* THE VRANKING FACE - RankingDirector's ctor @0x457a90 under
     * g_1b2f024 (rankingctor.cpp:843-866): Bg\Vranking_bg.spv behind,
     * VRanking\VrankingBG_1.str over it (once, held), vranking_int.str
     * once then vranking_loop.str looped - both with
     * VRanking\Modeicon\icon_<mode>.bmp in cell 8 (update @0x45a290's
     * first two lines) - 1p_name.str looped, and TT_RankCusor.str parked
     * at (x - 10, 209) under the wheel (m459bc0 @0x459bc0). The port drew
     * the plain ranking set here (SCREEN-AUDIT.md 7.4). */
    ez2_bga_clip *bg1 = 0, *intro = 0, *loop = 0, *namepanel = 0, *cursor = 0;
    ez2_bga_video *bgvid = 0;
    EzTexture *tfont[10];
    /* f109ddc = 0x28: forty seconds, one down per sixty ticks; at zero
     * rank.wav plays and the name confirms as typed (rankingtick.cpp:
     * 175-188). Two 32x32 digits of VRanking\Font\time_%d at (186,330)
     * and (196,330), additive (rankingupdate.cpp:183-196). */
    int secs = 40, subsec = 0;
    /* THE GAME'S OWN PICKER (m45aaf0 @0x45aaf0 / the overlay m459bc0
     * @0x459bc0): a glyph WHEEL on a 5000-unit eased ring picks, the white
     * keys TYPE - a typewriter, not a per-slot editor. `wi` is the wheel
     * index into the 50 r_fon glyphs (48 = END, 49 = DEL - the specials the
     * eighth character clamps the wheel to), `wt` the eased scroll. */
    EzTexture *rfon[50];
    float wt = 0.0f;
    int wi = 0;
    int frames = 0, pos = 0, i;
    Fade fd;

    fade_reset(&fd);
    /* State 1 fades in at +10 a tick (f109b44), state 4 out at -10
     * (f109da4): 26 frames each. */
    fd.in_frames = 26;
    fd.out_frames = 26;

    /* A duo session reads the game's own second spelling -
     * ranking_<mode>_battle.bin (RankingDirector's ctor @0x457a90). */
    ez2_mode_ranking_load(root, mode_name, NULL, g_p2_join, &mr);
    rank_art_load(&art);
    place = mode_rank_place(&mr, session_score);
    if (place < EZ2_MODERANK_SLOTS) {
        /* The ctor's table copy holds the session at its place - the rows
         * below shift down one (never written back from here; the write is
         * m4570a0's / m456b20's at the fade's end). */
        int r;

        for (r = EZ2_MODERANK_SLOTS - 1; r > place; r--)
            mr.score[r] = mr.score[r - 1];
        for (r = EZ2_MODERANK_NAMED - 1; r > place && r > 0; r--)
            memcpy(mr.name[r], mr.name[r - 1], sizeof mr.name[r]);
        mr.score[place] = (int)session_score;
        if (place < EZ2_MODERANK_NAMED)
            memset(mr.name[place], ' ', EZ2_RANK_NAME);
    }

    /* The screen's own scenery and sounds, per the RankingDirector ctor's
     * manifest @0x457a90: rankingbg.str behind everything, and the move /
     * next / rank samples on the picker's actions. */
    if (ez2_vfs_resolve(root, "system\\ranking\\bg\\VRanking_bg.spv",
                        snd, sizeof snd))
        bgvid = ez2_bga_video_open(snd);
    if (ez2_vfs_resolve(root, "system\\ranking\\VRanking\\VRankingBG_1.str",
                        snd, sizeof snd))
        bg1 = ez2_bga_clip_open(snd);
    if (ez2_vfs_resolve(root, "system\\ranking\\VRanking\\vranking_int.str",
                        snd, sizeof snd))
        intro = ez2_bga_clip_open(snd);
    if (ez2_vfs_resolve(root, "system\\ranking\\VRanking\\vranking_loop.str",
                        snd, sizeof snd))
        loop = ez2_bga_clip_open(snd);
    if (ez2_vfs_resolve(root, "system\\ranking\\1p_name.str",
                        snd, sizeof snd))
        namepanel = ez2_bga_clip_open(snd);
    if (ez2_vfs_resolve(root, "system\\ranking\\TT_RankCusor.str",
                        snd, sizeof snd))
        cursor = ez2_bga_clip_open(snd);
    {
        char icon[160];

        snprintf(icon, sizeof icon,
                 "system\\Ranking\\VRanking\\Modeicon\\icon_%s.bmp",
                 mode_name);
        if (intro) ez2_bga_clip_set_texture(intro, 8, 0, icon);
        if (loop)  ez2_bga_clip_set_texture(loop, 8, 0, icon);
        for (i = 0; i < 10; i++) {
            snprintf(icon, sizeof icon,
                     "system\\Ranking\\VRanking\\Font\\time_%d.bmp", i);
            tfont[i] = ezTextureLoad(icon);
        }
    }
    if (ez2_vfs_resolve(root, "system\\ranking\\rankingmove.ssf",
                        snd, sizeof snd))
        sfx_turn = ezSoundLoad(snd);
    if (ez2_vfs_resolve(root, "system\\ranking\\rankingnext.ssf",
                        snd, sizeof snd))
        sfx_move = ezSoundLoad(snd);
    if (ez2_vfs_resolve(root, "system\\ranking\\rank.ssf",
                        snd, sizeof snd))
        sfx_ok = ezSoundLoad(snd);
    {
        char rp[80];

        for (i = 0; i < 50; i++) {
            snprintf(rp, sizeof rp,
                     "system\\ranking\\VRanking\\Font\\r_fon_%02d.bmp", i);
            rfon[i] = ezTextureLoad(rp);
        }
    }
    /* The typewriter starts EMPTY - eight spaces, the cursor at the head;
     * the untouched/all-'A' name is rewritten to the default on the way
     * out (m45aaf0's own easter egg). */
    snprintf(name, sizeof name, "%-8.8s", "");

    if (ez2_vfs_resolve(root, "system\\ranking\\ranking_bgm.wav",
                        snd, sizeof snd) ||
        ez2_vfs_resolve(root, "system\\ranking\\Ranking_bgm.ssf",
                        snd, sizeof snd))
        bgm = ezSoundLoad(snd);
    if (bgm)
        ezSoundPlay(bgm, 1);

    while (ezPlatformPump()) {
        EzInputEvent ev[32];
        int nev, k, done = 0;

        if (fade_gone(&fd, frames))
            break;
        if (frame_limit >= 0 && frames >= frame_limit)
            break;

        /* The wheel's ease - m45aaf0's tail: a third of the ring-shortest
         * way over the 5000-unit ring, the one-unit snaps, the rewrap. */
        {
            float target = (float)wi * 100.0f;
            float dd = target - wt;

            if (dd > 2500.0f)
                wt -= (5000.0f - dd) * (1.0f / 3.0f);
            else if (-2500.0f > dd)
                wt += (dd + 5000.0f) * (1.0f / 3.0f);
            else
                wt += dd * (1.0f / 3.0f);
            if (1.0f > dd && dd > -1.0f)
                wt = target;
            if (-4999.0f > dd && dd > -5001.0f)
                wt = target;
            if (wt > 5000.0f)
                wt -= 5000.0f;
            if (0.0f > wt)
                wt += 5000.0f;
        }

        ezBeginFrame();
        fill_screen(0xff101018);
        /* THIS SCREEN'S MOVIE IS ITSELF A LAYOUT. It carries the words
         * "PROFILE / PLEASE ENTER YOUR NAME" in its own frames, so covering
         * it scales the instruction this screen exists to give off the top
         * of the canvas. A movie is opaque, though, so it can fill the
         * gutters and still be shown native in the middle: the scaled copy
         * clipped to the two side columns, the real one over it. No crop, no
         * black. (The play field's BGA does the same thing under
         * --bga-mode backdrop; see ../WIDESCREEN.md 6e.) */
        if (bgvid) {
            int cw = SCREEN_W, ch = SCREEN_H, half;

            ezGetCanvas(&cw, &ch);
            half = (cw - SCREEN_W) / 2;
            /* The real frame first - this is the call that decodes - then the
             * scaled copy into the two side columns. The second pass goes
             * through redraw, not draw: draw only paints when the decoder
             * produced a new picture, so calling it three times in a frame
             * paints once. */
            ez2_bga_video_draw(bgvid, frames / 60.0);
            /* And no gutter pass under ui-mode cover - the base anchor
             * already covered the canvas with the draw above; a second copy
             * is redundant work at best (see the ranking screen). */
            if (g_ui_anchor != EZ2_ANCHOR_COVER &&
                g_bg_anchor == EZ2_ANCHOR_COVER && half > 0) {
                ezPushAnchor(EZ_ANCHOR_COVER);
                ezSetClipRect(0, 0, half, ch);
                ez2_bga_video_redraw(bgvid);
                ezSetClipRect(half + SCREEN_W, 0, cw - half - SCREEN_W, ch);
                ez2_bga_video_redraw(bgvid);
                ezClearClip();
                ezPopAnchor();
            }
        }
        /* update @0x45a290's order under the flag: the movie, VrankingBG_1
         * (held on its last frame), then in state 0 vranking_int until it
         * is done, and from state 1 the overlay, vranking_loop, the cursor
         * chart, 1p_name and the digits. */
        if (bg1 && ez2_bga_clip_frames(bg1) > 0) {
            int nb = ez2_bga_clip_frames(bg1);

            ez2_bga_clip_draw(bg1, frames < nb ? frames : nb - 1);
        }
        if (intro && ez2_bga_clip_frames(intro) > 0 &&
            frames < ez2_bga_clip_frames(intro)) {
            ez2_bga_clip_draw(intro, frames);
        } else {
            int ni = intro ? ez2_bga_clip_frames(intro) : 0;
            int fl = frames - ni;

        /* The column first - m459870(400, ...) precedes m459bc0 in the
         * entry states - with the letters typed so far in its own row. */
        if (place < EZ2_MODERANK_NAMED) {
            memset(mr.name[place], ' ', EZ2_RANK_NAME);
            memcpy(mr.name[place], name, (size_t)(pos < 8 ? pos : 8));
            mr.name[place][EZ2_RANK_NAME] = 0;
        }
        /* NO RANKING COLUMN HERE. update @0x45a290's state 3 under the
         * flag (src/rankingupdate.cpp:183-196) draws m459bc0 - the wheel
         * overlay - then vranking_loop, 1p_name and the digits, and never
         * m459870, the column at 63/383/400; that column belongs to the
         * other face, the 99-row scroll the radio runners open. The port
         * drew it behind the entry and it read as a ranking layout that is
         * not in the game (the owner, 2026-09-05). The row the typed name
         * lands in is still kept in `mr` for the write. */
        (void)calpha; (void)t;
        /* The overlay, m459bc0's own numbers: the typed glyphs 64x64 across
         * y=221 from x=159 at a 40 stride, and the glyph wheel at the
         * cursor's column - the ring position scaled by 0.45 into the
         * (-50, 150) band, the picked glyph the brighter grey (the additive
         * blend is what makes the greys glow on the cabinet). */
        {
            float gx = 159.0f, wx;
            int g;

            ezSetBlend(2, 2);
            for (i = 0; i < pos && i < 8; i++, gx += 40.0f) {
                const char *at = strchr(charset, name[i]);

                g = at ? (int)(at - charset) : -1;
                if (g >= 0 && g < 50 && rfon[g])
                    draw_texture(rfon[g], gx, 221.0f, 64.0f, 64.0f,
                                 0xffffffff);
            }
            /* `x = f109db0[winner] * 40 + 159` - the column walks to slot
             * 8 with eight typed, not 7 (rankingwheel.cpp:52). */
            wx = 159.0f + (float)(pos < 8 ? pos : 8) * 40.0f;
            for (g = 0; g < 50; g++) {
                float rp = (float)g * 100.0f - wt;

                if (rp > 2500.0f)
                    rp -= 5000.0f;
                if (-2500.0f > rp)
                    rp += 5000.0f;
                if (150.0f > rp && rp > -50.0f && rfon[g])
                    draw_texture(rfon[g], wx, rp * 0.45f + 221.0f,
                                 64.0f, 64.0f,
                                 g == wi ? 0xff646464u : 0xff323232u);
            }
            if (loop && ez2_bga_clip_frames(loop) > 0)
                ez2_bga_clip_draw(loop, fl % ez2_bga_clip_frames(loop));
            if (cursor && ez2_bga_clip_frames(cursor) > 0)
                ez2_bga_clip_draw_at(cursor, fl % ez2_bga_clip_frames(cursor),
                                     wx - 10.0f, 209.0f);
            if (namepanel && ez2_bga_clip_frames(namepanel) > 0)
                ez2_bga_clip_draw(namepanel,
                                  fl % ez2_bga_clip_frames(namepanel));
            ezSetBlend(2, 2);
            if (tfont[secs % 10])
                draw_texture(tfont[secs % 10], 196.0f, 330.0f, 32.0f, 32.0f,
                             0xffffffff);
            if (tfont[secs / 10 % 10])
                draw_texture(tfont[secs / 10 % 10], 186.0f, 330.0f, 32.0f,
                             32.0f, 0xffffffff);
            ezSetBlend(5, 6);
        }
        /* State 1's alpha ramp (f109b44 += 10), the only motion the
         * column has on this face. */
        if (calpha < 255) {
            calpha += 10;
            if (calpha > 255)
                calpha = 255;
        }
        }

        credit_plate_draw(root);
        draw_fade(fade_level(&fd, frames));
        ezEndFrame();
        if (frame_limit > 0 && frames == frame_limit - 1)
            take_shot(shot);
        ezPresent();
        frames++;

        nev = menu_events(ev, 32, TT_NAME_ENTRY);
        for (k = 0; k < nev; k++) {
            int ci;

            if (!ev[k].down || fd.leave_at >= 0)
                continue;
            switch (ev[k].channel) {
            case EZ_IN_SCRATCH_UP:
            case EZ_IN_SCRATCH_DOWN:
                /* The wheel steps; with eight typed it is CLAMPED to the
                 * END/DEL pair, exactly as the stepper's pos==8 arm keeps
                 * `n > 0x2f && n <= 0x31`. */
                ci = wi + ((ev[k].channel == EZ_IN_SCRATCH_UP) ? -1 : 1);
                if (pos >= 8) {
                    if (ci >= 48 && ci <= 49)
                        wi = ci;
                } else {
                    wi = (ci + 50) % 50;
                }
                if (sfx_turn) { ezSoundStop(sfx_turn); ezSoundPlay(sfx_turn, 0); }
                break;
            case EZ_IN_KEY1: case EZ_IN_KEY3: case EZ_IN_KEY5:
                /* TYPE - the WHITE keys: a picked glyph lands at the cursor
                 * and the eighth jumps the wheel to END; END typed is the
                 * confirm, DEL backs one out and frees the wheel.
                 *
                 * THE CABINET DECIDES THE KEY SPLIT, against the bytes as
                 * read: g_rankKeyRows @0x4ae498 seeds {0x0a..0x0e} and
                 * rankingname.cpp erases on rows [0]/[2] and types on
                 * [1]/[3]/[4], which reads as keys 1/3 erase. The owner
                 * pressed them on the cabinet (2026-09-03): white keys 1, 3,
                 * 5 TYPE, blue keys 2, 4 ERASE - and the screen's own Korean
                 * hint says so. The runtime writer of g_rankKeyRows is not
                 * reconstructed, so the seed is not what runs. */
                if (wi < 48 && pos < 8) {
                    name[pos] = charset[wi];
                    pos++;
                    if (pos == 8) {
                        wi = 48;
                        wt = 4800.0f;
                    }
                    if (sfx_move) { ezSoundStop(sfx_move); ezSoundPlay(sfx_move, 0); }
                } else if (wi == 48) {
                    done = 1;
                    if (sfx_ok) ezSoundPlay(sfx_ok, 0);
                } else if (wi == 49 && pos > 0) {
                    /* DEL IS REPEATABLE. The stepper's 0x31 arm decrements
                     * the cursor and blanks the slot and does NOT touch the
                     * wheel - only the BACKSPACE arm below clears it. The
                     * port used to drop the wheel to 'A' here, which turned
                     * the second DEL press into a typed A. */
                    pos--;
                    name[pos] = ' ';
                    if (sfx_move) { ezSoundStop(sfx_move); ezSoundPlay(sfx_move, 0); }
                }
                break;
            case EZ_IN_KEY2: case EZ_IN_KEY4:
                /* BACKSPACE - the BLUE keys (see the note above). */
                if (pos > 0) {
                    pos--;
                    name[pos] = ' ';
                    /* Two separate clears, both in the stepper's backspace
                     * arm and neither in DEL's: the wheel leaves DEL, and
                     * backing out of a FULL name (cursor 8 -> 7) frees it
                     * off the END/DEL pair the eighth character clamped it
                     * to - back to 'A', not left sitting on END. */
                    if (wi == 49)
                        wi = 0;
                    if (pos == 7)
                        wi = 0;
                    if (sfx_move) { ezSoundStop(sfx_move); ezSoundPlay(sfx_move, 0); }
                }
                break;
            case EZ_IN_START:
                done = 1;
                if (sfx_ok) ezSoundPlay(sfx_ok, 0);
                break;
            default:
                break;
            }
        }
        /* State 3's clock. Expiry is a confirm, with rank.wav. */
        if (fd.leave_at < 0 && !done) {
            subsec++;
            if (subsec == 60) {
                secs--;
                subsec = 0;
                if (secs == 0) {
                    done = 1;
                    if (sfx_ok) { ezSoundStop(sfx_ok); ezSoundPlay(sfx_ok, 0); }
                }
            }
        }
        if (done)
            fade_leave(&fd, frames);
        /* State 4 fades the BGM with the picture: setVolume((f109da4 -
         * 255) * 10000 / 300), a DirectSound attenuation in hundredths of
         * a decibel, which ezSoundVolume takes as it is. */
        if (bgm && fd.leave_at >= 0) {
            int lv = 255 - 10 * (frames - fd.leave_at);

            if (lv < 0) lv = 0;
            ezSoundVolume(bgm, (lv - 255) * 10000 / 300);
        }
        frame_pace();
    }
    if (bgm) {
        ezSoundStop(bgm);
        ezSoundFree(bgm);
    }
    if (sfx_turn) ezSoundFree(sfx_turn);
    if (sfx_move) ezSoundFree(sfx_move);
    if (sfx_ok)   ezSoundFree(sfx_ok);
    ez2_bga_clip_free(bg1);
    ez2_bga_clip_free(intro);
    ez2_bga_clip_free(loop);
    ez2_bga_clip_free(namepanel);
    rank_art_free(&art);
    ez2_bga_clip_free(cursor);
    ez2_bga_video_free(bgvid);
    for (i = 0; i < 50; i++)
        if (rfon[i])
            ezTextureFree(rfon[i]);
    for (i = 0; i < 10; i++)
        if (tfont[i])
            ezTextureFree(tfont[i]);
    /* m45aaf0's rewrite: an all-'A' or all-space name becomes the default
     * before it is copied out. */
    {
        int allA = 1, allSp = 1;

        for (i = 0; i < EZ2_RANK_NAME; i++) {
            if (name[i] != 'A') allA = 0;
            if (name[i] != ' ') allSp = 0;
        }
        if (allA || allSp)
            snprintf(name, sizeof name, "%s", EZ2_RANK_DEFAULT_NAME);
    }
    if (name_io)
        snprintf(name_io, name_n, "%s", name);
    return ezPlatformPump();
}

/* THE TITLE - the attract loop's face: titleloop/Title.str looping under
 * Common/pressstart.str, with Title.ssf behind them, until START. Returns 1
 * to proceed, 0 when the window closed. Under --auto it proceeds after a
 * short beat so the arcade loop stays testable unattended. */
/* What a START press does to the title's sound, from TitleDirector::m44e680
 * @0x44e680 (matched, ../../src/titleseat.cpp). The ctor @0x44e9b0 makes
 * three samples - m_14e0 from System\Title\Title.wav (the attract song,
 * looping), m_14e4 from Title_coin.wav, m_14e8 from start.wav - and the
 * press STOPS the first two before playing the third:
 *
 *     (a quoted block of the reconstruction is left out of this copy)
 *
 * slot 5 being stop and slot 4 play. So the song does not carry on under the
 * closing chart: it cuts, and the trigger is all that is left. */
static void title_start(EzSound *bgm, EzSound *snd_start)
{
    if (bgm)
        ezSoundStop(bgm);
    if (snd_start)
        ezSoundPlay(snd_start, 0);
}

/* ---- THE OPERATOR TEST MENU ----------------------------------------------
 *
 * The cabinet has one behind its TEST button, and it is the right home for a
 * setting the game itself never had - the key map first among them. Putting
 * those on a play key would be exactly the kind of invention this port keeps
 * removing; putting them where an operator already looks costs the game's own
 * screens nothing.
 *
 * The page WIDGET is ez2/testmenu.[ch], transcribed from SystemMenu
 * @0x4747a0: rows of a label plus the values it cycles through, a cursor that
 * skips caption rows, and one button that steps a value DOWN and round.
 *
 * THE TOP LEVEL FOLLOWS THE ORIGINAL'S, row for row. TestModeSink::onMenu
 * @0x4763e0 dispatches its eight:
 *
 *     0  LANGUAGE      a value row, not a page - it sets g_language
 *     1  VIDEO TEST    createTestVideo
 *     2  INPUT TEST    createTestInput
 *     3  LIGHTING TEST createTestLighting
 *     4  SOUND TEST    createTestSound
 *     5  BOOKKEEPING   createTestBookkeeping
 *     6  GAME OPTION   createTestGameOption
 *     7  EXIT          writes Language to the .ini, reloads it, re-inits the
 *                      sound bank, and leaves
 *
 * The port serves the ones it can and says so for the rest, rather than
 * hiding rows the cabinet has. Its OWN settings go on a page of their own at
 * the end, clearly marked - nothing above it is a port invention.
 *
 * The buttons are the cabinet's: TEST leaves a page (`getState(1) != 2`
 * guards every page's body) and SERVICE steps, as TestVideo @0x4771a0 does
 * on `getState(2)`. Both are real cabinet inputs; see platform.h.
 *
 * NO CAPTION IS TRANSCRIBED. The original's labels are .rdata and the decomp
 * carries only their addresses; these are the port's own English. */
#define TESTMENU_PAGES 2        /* the top level, and the port's own page */

static void testmenu_draw(const ez2_menu *m, const char *hint,
                          const char *hint2)
{
    int i, y, pitch;

    ezSetCombiner(0);
    ezSetBlend(2, 1);
    fill_screen(0xff000000);
    ezSetTextScale(g_font_ok ? 1 : 2);

    /* SystemMenu::update @0x474340: the title at (20,20) in white; row i's
     * label at x = 100, y = 0x50 + 0x20 * i; its value at x = 100 +
     * m_choiceX (0x118) = 380; white for a row, 0x808080 for a disabled
     * one, 0xffff for the selected one; no cursor glyph, no rule.
     * TestModeDirector::update @0x476640 adds the hint at (20,440) and
     * "Version %d.%02d" at (525,22) in 0xffc8c8 (SCREEN-AUDIT.md 8.6). */
    ezDrawText(20, 20, m->title, 0xffffffff);
    {
        char ver[32];

        snprintf(ver, sizeof ver, "Version %d.%02d", g_game_version / 100,
                 g_game_version % 100);
        ezDrawText(525, 22, ver, 0xffffc8c8);
    }

    y = 0x50;
    /* THE PITCH IS THE CLASS'S 0x20 UNTIL THE PAGE OUTGROWS THE SCREEN. The
     * cabinet's pages are nine rows and fit; the port's own page has grown
     * past what 480 will hold at that spacing, and tightening the rows is a
     * better answer than scrolling one out of sight or hiding it. Only the
     * page that needs it is affected. */
    pitch = EZ2_MENU_PITCH;
    if (m->row_count > 0 && y + m->row_count * pitch > SCREEN_H - 70)
        pitch = (SCREEN_H - 70 - y) / m->row_count;
    for (i = 0; i < m->row_count; i++) {
        const ez2_menu_row *r = &m->rows[i];
        unsigned col;

        if (!r->open)
            continue;
        /* m_altHighlight picks between two colours for the selected row; the
         * port needs one. A caption is dimmer than a setting, which is what
         * `enabled` already says. */
        col = (i == m->index) ? 0xff00ffff
            : r->enabled      ? 0xffffffff
                              : 0xff808080;
        ezDrawText(100, y, r->label, col);
        if (r->choice_count > 0)
            ezDrawText(100 + EZ2_MENU_CHOICE_X, y, ez2_menu_value(m, i), col);
        y += pitch;
    }

    ezDrawText(20, 440, hint, 0xffffffff);
    (void)hint2;
}

/* The INPUT TEST page. The original's is twenty button markers in five rows
 * and it lights the one you press (TestInput's ctor "is the whole screen
 * layout"); the port has 28 channels and shows them by name, which is what
 * makes it useful for checking a remap. TEST, or FX1+FX3 together, leaves -
 * the original's own pair (`getState(6) != 3 || getState(8) != 3`). */
static void testmenu_input_page(const ez2_keyconf *kc)
{
    int ch, y, col2;

    ezSetCombiner(0);
    ezSetBlend(2, 1);
    fill_screen(0xff101018);
    ezSetTextScale(g_font_ok ? 1 : 2);
    ezDrawText(32, 16, "INPUT TEST", 0xffffc040);

    y = 16 + (g_font_ok ? 34 : 28);
    col2 = SCREEN_W / 2;
    for (ch = 0; ch < EZ2_KEY_CHANNELS && ch < EZ_IN_COUNT; ch++) {
        const char *name = ez2_keyconf_channel_name(ch);
        int down = ezInputDown(ch);
        int x = (ch < 14) ? 32 : col2;
        int ry = y + (ch % 14) * (g_font_ok ? 20 : 16);
        char line[96];

        snprintf(line, sizeof line, "%-11s %-12s", name ? name : "?",
                 (kc && kc->count[ch] > 0) ? kc->names[ch][0] : "-");
        ezDrawText(x, ry, line, down ? 0xff40ff80 : 0xff808090);
    }
    ezDrawText(32, SCREEN_H - 40,
               "press anything to light it   TEST or FX1+FX3 leaves",
               0xff707070);
}

/* Returns 1 when the operator asked to leave the machine's test mode. */
static ez2_keyconf *g_keyconf;         /* what ezBindControls was given */
/* Where the rebind page writes. --keys names it; otherwise the port's own
 * config directory, which is also where a plain launch now looks - a remap
 * that does not survive the next run is not a remap. */
static char g_keys_path[1024];

/* keys.ini, wherever ez2/cfgdir.h decides that is. */
static int keys_default_path(char *out, size_t n)
{
    return ez2_cfgfile("keys.ini", out, n);
}


/* Push one channel's names at the backend, so a rebind takes effect at once
 * rather than at the next launch. */
static void keys_apply(int ch)
{
    const char *ptrs[EZ2_KEY_ALTS];
    int a;

    if (!g_keyconf || ch < 0 || ch >= EZ2_KEY_CHANNELS)
        return;
    for (a = 0; a < g_keyconf->count[ch]; a++)
        ptrs[a] = g_keyconf->names[ch][a];
    ezBindControls(ch, ptrs, g_keyconf->count[ch]);
}

/* And the turntable's, for the same reason. */
static void analog_apply(int which)
{
    if (!g_keyconf || which < 0 || which >= EZ2_KEY_ANALOGS)
        return;
    ezBindAnalog(which, g_keyconf->analog[which]);
}

/* THE INPUT MAP PAGE - what 2EZConfig's binding page does, on the machine's
 * own screen.
 *
 * One row per channel plus the two TURNTABLES, which are not channels: they
 * are analog, and a turntable's row cycles the KINDS of source (a real axis,
 * the mouse, the virtual one, nothing) rather than taking a press.
 *
 * SERVICE / P2 START steps down, P1 START up, TEST arms the selected row and
 * the very next control - key, pad button or hat direction, bound or not -
 * takes it (ezInputCapture; ezInputEvents cannot answer this, because a
 * control bound to nothing produces no event). A second TEST while armed
 * cancels. FX1 saves, FX2 leaves.
 *
 * AN ARMED TURNTABLE ROW ALSO HEARS AXES, and an armed button row must not -
 * that is what ezInputCaptureArm's flag is for. A stick resting off-centre
 * emits axis motion constantly, and a button row that listened would bind
 * itself to the stick before the player had touched anything.
 *
 * Nothing here is the cabinet's: the machine had a fixed harness and no reason
 * for a binding page. It is on the PORT page for that reason. */
#define MAP_ROWS (EZ2_KEY_CHANNELS + EZ2_KEY_ANALOGS)

/* What a turntable row offers when it is stepped rather than armed. The empty
 * one is "not bound", which a keyboard player wants and which must therefore
 * be reachable without editing the file. */
static const char *const kTtKinds[] = { "", "vtt", "mouse/x", "mouse/y" };
#define TT_KIND_COUNT ((int)(sizeof(kTtKinds) / sizeof(kTtKinds[0])))

static void run_keymap_page(int frame_limit, const char *shot)
{
    int running = 1, index = 0, arming = -1, saved = 0, dirty = 0, frames = 0;

    if (!g_keyconf)
        return;
    while (running && ezPlatformPump()) {
        EzInputEvent ev[32];
        /* Sized like the field it lands in, so a long scancode name is cut
         * once rather than twice. */
        char captured[EZ2_KEY_NAME];
        int nev, i, y, ch;

        ezBeginFrame();
        ezSetCombiner(0);
        ezSetBlend(2, 1);
        fill_screen(0xff101018);
        ezSetTextScale(g_font_ok ? 1 : 2);
        ezDrawText(24, 12, "INPUT MAP   (not in the original)", 0xffffc040);

        y = 12 + (g_font_ok ? 30 : 24);
        for (ch = 0; ch < MAP_ROWS; ch++) {
            int half = (MAP_ROWS + 1) / 2;
            int col = (ch < half) ? 24 : SCREEN_W / 2;
            int ry = y + (ch % half) * (g_font_ok ? 20 : 16);
            unsigned c = (ch == index) ? 0xff40ff80 : 0xffb0b0c0;
            char line[128];
            const char *nm, *val;

            if (ch < EZ2_KEY_CHANNELS) {
                nm  = ez2_keyconf_channel_name(ch);
                val = arming == ch ? "<press one>"
                    : g_keyconf->count[ch] > 0 ? g_keyconf->names[ch][0]
                                               : "-";
            } else {
                int a = ch - EZ2_KEY_CHANNELS;

                nm  = ez2_keyconf_analog_name(a);
                val = arming == ch ? "<turn it>"
                    : g_keyconf->analog[a][0] ? g_keyconf->analog[a]
                                              : "-";
            }
            snprintf(line, sizeof line, "%c%-11s %-19s",
                     ch == index ? '>' : ' ', nm, val);
            ezDrawText(col, ry, line, arming == ch ? 0xffffc040 : c);
        }

        ezDrawText(24, SCREEN_H - 72,
                   saved ? "saved" : dirty ? "unsaved changes" : "",
                   saved ? 0xff40ff80 : 0xffffc040);
        ezDrawText(24, SCREEN_H - 52,
                   "P1/SERVICE down  P2 up  TEST bind  FX1 save  FX2 back",
                   0xff707070);
        ezDrawText(24, SCREEN_H - 32,
                   "on a Turntable row: TEST hears an axis, FX3 steps "
                   "vtt / mouse / off",
                   0xff707070);
        ezEndFrame();
        /* Capturable like every other screen - the page is driven by cabinet
         * inputs and a screenshot has no hands. */
        if (frame_limit > 0 && frames == frame_limit - 1)
            take_shot(shot);
        ezPresent();
        frames++;
        if (frame_limit > 0 && frames >= frame_limit)
            running = 0;
        frame_pace();

        /* An armed row takes the next control, whatever it is. */
        if (arming >= 0 && ezInputCapture(captured, sizeof captured)) {
            if (arming < EZ2_KEY_CHANNELS) {
                snprintf(g_keyconf->names[arming][0], EZ2_KEY_NAME, "%s",
                         captured);
                g_keyconf->count[arming] = 1;  /* one control replaces the lot */
                keys_apply(arming);
            } else {
                int a = arming - EZ2_KEY_CHANNELS;

                /* Only an AXIS can be a turntable. A button captured here is
                 * the player pressing something by accident, and binding it
                 * would leave a wheel that cannot turn - so it is refused
                 * rather than stored. */
                ez2_bindspec b;

                if (ez2_bindspec_parse(captured, &b) &&
                    ez2_bindspec_is_analog(&b)) {
                    snprintf(g_keyconf->analog[a], EZ2_KEY_NAME, "%s",
                             captured);
                    analog_apply(a);
                } else {
                    arming = -1;
                    continue;
                }
            }
            arming = -1;
            dirty = 1;
            saved = 0;
            continue;                          /* do not also read it below */
        }

        nev = menu_events(ev, 32, TT_NONE);
        for (i = 0; i < nev; i++) {
            if (!ev[i].down)
                continue;
            if (arming >= 0) {                 /* TEST again cancels */
                if (ev[i].channel == EZ_IN_TEST)
                    arming = -1;
                continue;
            }
            switch (ev[i].channel) {
            /* The same cursor as the menu page: down on SERVICE or P2 START,
             * up on P1 START (update2 @0x474660). */
            case EZ_IN_SERVICE:
            case EZ_IN_P2_START:
                index = (index + 1) % MAP_ROWS;
                break;
            case EZ_IN_START:
                index = (index + MAP_ROWS - 1) % MAP_ROWS;
                break;
            case EZ_IN_TEST:
                arming = index;
                /* A turntable row hears axes; a button row must not. */
                ezInputCaptureArm(index >= EZ2_KEY_CHANNELS);
                break;
            case EZ_IN_EFFECT3:
                /* The sources a turntable can have that are not an axis, so
                 * they are reachable without a keyboard and a text editor. */
                if (index >= EZ2_KEY_CHANNELS) {
                    int a = index - EZ2_KEY_CHANNELS, k;

                    for (k = 0; k < TT_KIND_COUNT; k++)
                        if (strcmp(g_keyconf->analog[a], kTtKinds[k]) == 0)
                            break;
                    k = (k + 1) % TT_KIND_COUNT;
                    snprintf(g_keyconf->analog[a], EZ2_KEY_NAME, "%s",
                             kTtKinds[k]);
                    analog_apply(a);
                    dirty = 1;
                    saved = 0;
                }
                break;
            case EZ_IN_EFFECT1:
                if (g_keys_path[0]) {
                    ez2_vfs_makedirs(g_keys_path);
                    saved = ez2_keyconf_save(g_keys_path, g_keyconf) == 0;
                    dirty = !saved;
                }
                break;
            case EZ_IN_EFFECT2:
                running = 0;
                break;
            default:
                break;
            }
        }
    }
}



/* THE MACHINE'S PLAYBACK DEVICES, enumerated once when the settings page is
 * built. Global because the menu widget holds POINTERS to its choice strings
 * and does not copy them, so they have to outlive the page. */
#define EZ2_MAX_AUDIODEV 16
static EzAudioDevice g_audiodev[EZ2_MAX_AUDIODEV];
static int           g_audiodev_count;
static char          g_audiodev_label[EZ2_MAX_AUDIODEV + 1][96];
/* THE LANGUAGE ROW: "ORIGINAL" then one per text/strings.<lang>.ini beside
 * the executable (ez2/textspec.h). The codes are the files'; the labels
 * are the bitmap font's ASCII. */
#define EZ2_MAX_LANGS 12
static char          g_text_dir[1024];
static char          g_lang_code[EZ2_MAX_LANGS][16];
static char          g_lang_label[EZ2_MAX_LANGS + 1][40];
static int           g_lang_count;

/* THE PORT PAGE'S ROWS, by name. The first five ARE the settings file, in the
 * order it writes them; the rest of the page is doors and captions. */
#define PORT_ROW_WIDE    0
#define PORT_ROW_FULL    1
#define PORT_ROW_BGA     2
#define PORT_ROW_UI      3
#define PORT_ROW_AUDIO   4
/* WHICH CARD the exclusive path takes. It is a value row like the four above
 * it, but its choices are the machine's, not a fixed list - so it is the last
 * of the persisted rows and the loop that copies values across has to stop
 * after it rather than at PORT_ROW_AUDIO. */
#define PORT_ROW_AUDIODEV 5
#define PORT_ROW_LANG    6
#define PORT_ROW_VOLUME  7      /* ...and the last of the value rows */
#define PORT_ROW_KEYMAP  9
#define PORT_ROW_BACK   14
#define PORT_ROW_BG     11      /* BACKGROUND (UseBackground) */

/* The LIGHTING TEST page's rows - TestLightingSink::onMenu @0x475e60's three,
 * with a caption between the values and the door. */
#define LIGHT_ROW_NEON   0
#define LIGHT_ROW_LAMP   1
#define LIGHT_ROW_BACK   3

/* ONE PLACE THAT STEPS A VALUE. Both TEST and FX1 do it, and a port setting
 * has to be applied and written when either one does - two copies of that
 * would be two chances to write only one of them. `saved` is the page's own
 * flag, so the footer can say the file went out. */
/* THE DEVICE LIST FOLLOWS THE BACKEND ROW. An ASIO driver and a WASAPI
 * endpoint are different things that number from zero independently, so a list
 * built for one is nonsense under the other. Built here rather than inline
 * because it is needed twice: once when the page opens, and again whenever the
 * AUDIO row is stepped. Returns the number of choices, AUTO included. */
static int lang_build(const char **labels)
{
    static const struct { const char *code, *name; } known[] = {
        { "en", "ENGLISH" }, { "fr", "FRANCAIS" }, { "es", "ESPANOL" },
        { "pt", "PORTUGUES" }, { "de", "DEUTSCH" }, { "ja", "JAPANESE" },
        { "ko", "KOREAN" }, { "it", "ITALIANO" }, { "zh", "CHINESE" },
        { "zh-cn", "CHINESE (SIMPLIFIED)" }, { "zh-tw", "CHINESE (TRADITIONAL)" },
    };
    int q, k;

    g_lang_count = ez2_textspec_languages(g_text_dir, g_lang_code[0],
                                          sizeof g_lang_code[0], EZ2_MAX_LANGS);
    snprintf(g_lang_label[0], sizeof g_lang_label[0], "ORIGINAL");
    labels[0] = g_lang_label[0];
    for (q = 0; q < g_lang_count; q++) {
        const char *name = 0;
        for (k = 0; k < (int)(sizeof known / sizeof known[0]); k++)
            if (strcmp(known[k].code, g_lang_code[q]) == 0)
                name = known[k].name;
        if (name)
            snprintf(g_lang_label[q + 1], sizeof g_lang_label[q + 1], "%s", name);
        else {
            snprintf(g_lang_label[q + 1], sizeof g_lang_label[q + 1], "%s", g_lang_code[q]);
            for (k = 0; g_lang_label[q + 1][k]; k++)
                g_lang_label[q + 1][k] = (char)toupper((unsigned char)g_lang_label[q + 1][k]);
        }
        labels[q + 1] = g_lang_label[q + 1];
    }
    return g_lang_count + 1;
}

static int audiodev_build(const char **labels)
{
    int q;

    g_audiodev_count = ezAudioDevicesFor(g_cfg.audio, g_audiodev,
                                         EZ2_MAX_AUDIODEV);
    snprintf(g_audiodev_label[0], sizeof g_audiodev_label[0],
             "AUTO (%s)",
             g_cfg.audio == EZ2_AUDIO_ASIO ? "first driver" : EZ_EXCL_DEFAULT);
    labels[0] = g_audiodev_label[0];
    for (q = 0; q < g_audiodev_count; q++) {
        /* The id is what the row must always show - it is the thing a person
         * types into the file - so the NAME is the half that gets cut when
         * the pair is too long for the label. */
        snprintf(g_audiodev_label[q + 1], sizeof g_audiodev_label[q + 1],
                 "%.15s  %.70s", g_audiodev[q].id, g_audiodev[q].name);
        labels[q + 1] = g_audiodev_label[q + 1];
    }
    return g_audiodev_count + 1;
}

static void audiodev_rebuild(ez2_menu *port)
{
    const char *labels[EZ2_MAX_AUDIODEV + 1];
    int n = audiodev_build(labels);

    /* Through ez2_menu_entry rather than by writing into the row: the row owns
     * COPIES of its choice strings (ez2/testmenu.h), so handing it pointers
     * would leave it holding whatever `labels` pointed at. */
    ez2_menu_entry(port, PORT_ROW_AUDIODEV, "AUDIO DEVICE", labels, n);
    port->rows[PORT_ROW_AUDIODEV].value = 0;   /* AUTO; the old index is
                                                * meaningless under a
                                                * different backend */
}

static void menu_step_value(ez2_menu *cur, ez2_menu *port, int *saved, int dir)
{
    /* update2 @0x474660: TEST / EFFECT 1 step a value UP, EFFECT 4 DOWN. */
    if (dir >= 0)
        ez2_menu_next_choice(cur);
    else
        ez2_menu_prev_choice(cur);
    if (cur != port || cur->index > PORT_ROW_VOLUME)
        return;
    /* A port setting changes the moment it is stepped: the presentation ones
     * take effect on this frame. Only the STEPPED row is persisted - the
     * page shows what is in force, and what is in force may include one-run
     * flag overrides that must not end up in the file (see g_cfg_saved). */
    g_cfg.wide       = port->rows[PORT_ROW_WIDE].value;
    g_cfg.fullscreen = port->rows[PORT_ROW_FULL].value;
    g_cfg.bga_mode   = port->rows[PORT_ROW_BGA].value;
    g_cfg.ui_mode    = port->rows[PORT_ROW_UI].value;
    g_cfg.audio      = port->rows[PORT_ROW_AUDIO].value;
    {
        /* Index 0 is AUTO, which is an EMPTY AudioDevice - the exclusive
         * path then uses EZ_EXCL_DEFAULT, which is `hw:0,0` on Linux and the
         * system's own default endpoint on Windows. */
        int sel = port->rows[PORT_ROW_AUDIODEV].value;

        if (sel > 0 && sel - 1 < g_audiodev_count)
            snprintf(g_cfg.audio_device, sizeof g_cfg.audio_device, "%s",
                     g_audiodev[sel - 1].id);
        else
            g_cfg.audio_device[0] = 0;
    }
    switch (cur->index) {
    case PORT_ROW_WIDE:  g_cfg_saved.wide       = g_cfg.wide;       break;
    case PORT_ROW_FULL:  g_cfg_saved.fullscreen = g_cfg.fullscreen; break;
    case PORT_ROW_BGA:   g_cfg_saved.bga_mode   = g_cfg.bga_mode;   break;
    case PORT_ROW_UI:    g_cfg_saved.ui_mode    = g_cfg.ui_mode;    break;
    case PORT_ROW_AUDIO:
        g_cfg_saved.audio = g_cfg.audio;
        /* AND THE ROW BELOW NOW MEANS SOMETHING ELSE. Endpoint 1 and ASIO
         * driver 1 are different devices with the same id, so stepping this
         * row has to rebuild the list under it and drop the selection back to
         * AUTO - keeping the old number would point at whatever happened to
         * be first in the other backend's list, which is the kind of setting
         * that looks applied and is not. */
        audiodev_rebuild(port);
        g_cfg.audio_device[0] = 0;
        g_cfg_saved.audio_device[0] = 0;
        break;
    case PORT_ROW_AUDIODEV:
        snprintf(g_cfg_saved.audio_device, sizeof g_cfg_saved.audio_device,
                 "%s", g_cfg.audio_device);
        break;
    case PORT_ROW_LANG: {
        /* Index 0 is ORIGINAL, an empty Language. The manifest reloads at
         * once; a plate a running screen already holds keeps its words until
         * that screen is built again, which the row's note says. */
        int sel = port->rows[PORT_ROW_LANG].value;

        if (sel > 0 && sel - 1 < g_lang_count)
            snprintf(g_cfg.language, sizeof g_cfg.language, "%s", g_lang_code[sel - 1]);
        else
            g_cfg.language[0] = 0;
        snprintf(g_cfg_saved.language, sizeof g_cfg_saved.language, "%s", g_cfg.language);
        ez2_textspec_load(g_text_dir, g_cfg.language);
        break;
    }
    case PORT_ROW_VOLUME:
        /* Five percent a step, 0..100; the mixer takes it on its next
         * buffer, so the page's own tones show the change at once. */
        g_cfg.volume = port->rows[PORT_ROW_VOLUME].value * 5;
        g_cfg_saved.volume = g_cfg.volume;
        ezAudioMasterVolume(g_cfg.volume);
        break;
    }
    layout_apply();
    if (g_cfg_path[0]) {
        ez2_vfs_makedirs(g_cfg_path);
        *saved = ez2_portcfg_save(g_cfg_path, &g_cfg_saved);
    }
}

/* VIDEO TEST - TestVideo @0x477390 / update @0x477260 / update2 @0x4771a0:
 * system\TestMode\Grid.bmp full screen, then ColorBar.bmp; SERVICE or
 * either START steps between the two, TEST or EFFECT 1 leaves. The
 * caption bars and "Video Test" / "Service Button to Select, Test Button
 * to Exit" are the director's own. */
static void run_video_page(void)
{
    EzTexture *tex[2];
    int index = 0, running = 1;

    tex[0] = ezTextureLoad("system\\TestMode\\Grid.bmp");
    tex[1] = ezTextureLoad("system\\TestMode\\ColorBar.bmp");
    while (running && ezPlatformPump()) {
        EzInputEvent ev[16];
        int nev, i;

        ezBeginFrame();
        fill_screen(0xff000000);
        ezSetCombiner(0);
        ezSetBlend(5, 6);
        if (tex[index])
            draw_texture(tex[index], 0.0f, 0.0f, 0.0f, 0.0f, 0xffffffff);
        ezSetTextScale(g_font_ok ? 1 : 2);
        ezDrawText(20, 20, "Video Test", 0xffffffff);
        ezDrawText(20, 440, "Service Button to Select,  Test Button to Exit",
                   0xffffffff);
        ezEndFrame();
        ezPresent();
        nev = menu_events(ev, 16, TT_NONE);
        for (i = 0; i < nev; i++) {
            if (!ev[i].down)
                continue;
            if (ev[i].channel == EZ_IN_TEST || ev[i].channel == EZ_IN_EFFECT1)
                running = 0;
            else if (ev[i].channel == EZ_IN_SERVICE ||
                     ev[i].channel == EZ_IN_START ||
                     ev[i].channel == EZ_IN_P2_START)
                index = (index + 1) % 2;
        }
        frame_pace();
    }
    if (tex[0]) ezTextureFree(tex[0]);
    if (tex[1]) ezTextureFree(tex[1]);
}

static int run_test_menu(const char *root, const char *exe,
                         const ez2_keyconf *kc, int frame_limit,
                         const char *shot)
{
    g_screen = "test"; trace_screen();
    ez2_menu top, port, light;
    ez2_menu *cur;
    int page = 0, running = 1, input_page = 0, frames = 0, saved = 0;
    static const char *const kOnOff[]  = { "OFF", "ON" };
    static const char *const kLang[]   = { "KOREAN", "ENGLISH" };
    /* setLamps' table {-1, 0, 1, 2, 3}: "none" first, then the four. */
    static const char *const kLamp[]   = { "OFF", "RED L", "RED R",
                                           "BLUE L", "BLUE R" };
    /* AUTO plus one per device. Not const: the list is this machine's. */
    static const char *kAudioDev[EZ2_MAX_AUDIODEV + 1];
    static const char *kLangRow[EZ2_MAX_LANGS + 1];
    int audiodev_count, lang_count;

    (void)root; (void)exe;
    if (!kc)
        kc = g_keyconf;

    /* THE TOP LEVEL, in @0x4763e0's own order. */
    ez2_menu_init(&top, "TEST MODE");
    ez2_menu_entry(&top, 0, "LANGUAGE", kLang, 2);
    ez2_menu_entry(&top, 1, "VIDEO TEST", 0, 0);
    ez2_menu_entry(&top, 2, "INPUT TEST", kOnOff, 1);   /* selectable */
    ez2_menu_entry(&top, 3, "LIGHTING TEST", 0, 0);
    ez2_menu_entry(&top, 4, "SOUND TEST", 0, 0);
    ez2_menu_entry(&top, 5, "BOOKKEEPING", 0, 0);
    ez2_menu_entry(&top, 6, "GAME OPTION", kOnOff, 1);
    /* buildMenu @0x476260: eight rows, EXIT the seventh. The port's own
     * page hangs off a ninth row, marked (SCREEN-AUDIT.md 8.4). */
    ez2_menu_entry(&top, 7, "EXIT", kOnOff, 1);
    ez2_menu_entry(&top, 8, "PORT SETTINGS   (not in the original)", kOnOff, 1);
    /* The rows the port does not serve stay VISIBLE and unselectable, which
     * is what a caption row already is - the cabinet has them and hiding
     * them would misdescribe the machine. */
    top.rows[3].choice_count = 0;   /* LIGHTING TEST is a door, and served */
    top.rows[3].enabled = 1;
    ez2_menu_label(&top, 2, "INPUT TEST");
    top.rows[2].enabled = 1;
    top.rows[2].choice_count = 0;
    top.rows[6].choice_count = 0;
    top.rows[6].enabled = 1;
    top.rows[7].choice_count = 0;
    top.rows[8].choice_count = 0;

    /* GAME OPTION - TestGameOption @0x475220 / onMenu @0x474ee0: row 0
     * coins-per-credit as a four-way list over the raw 0/1/4/5, row 1
     * AdvSound, row 2 resets to index 2 (four coins) and AdvSound 0, row 3
     * commits "CreditCoins" / "AdvSound" and leaves. The original writes
     * EZ2AC.ini and re-encrypts it; the port never writes the game's own
     * file (ez2/portcfg.h), so the commit lands in the running counters
     * only - said here rather than hidden. Opens on its EXIT row. */
    static const char *const kCoins[] = { "FREE PLAY", "1 COIN", "4 COINS",
                                          "5 COINS" };
    static const int kCoinRaw[4] = { 0, 1, 4, 5 };
    ez2_menu game, sound, book;
    /* SOUND TEST - TestSound @0x477000 / onMenu @0x476950: rows 0..4 play
     * SoundTest_Bass + SoundTest_Treble looped at volume -10000 / +10000 /
     * 0 and pans 0 / treble left / bass left, 5 stops them, 6 is disabled,
     * 7 toggles the machine volume through the Windows mixer (no
     * counterpart here - the row only shows its value), 8 resets, 9 stops
     * and leaves (the original also commits "GameVolume"). Opens on 9. */
    static const char *const kVol[] = { "LOW", "HIGH" };
    EzSound *tone_bass = 0, *tone_treble = 0;
    /* BOOKKEEPING - TestBookkeeping @0x474d80 / buildMenu @0x474bf0 /
     * onMenu @0x474b10: rows 0..3 are read-outs (coins = total + service,
     * total coin, service coin, total play), 4 deletes every ranking file
     * (NOT served - a port must not erase a player's files from a menu
     * that a stray TEST reaches), 5 zeroes the counters, 6 leaves. The
     * counters live in ez2/credit.h for the run and are not persisted -
     * the original writes them to EZ2AC.ini. Opens on 6. */
    char bk[4][40];

    ez2_menu_init(&game, "GAME OPTION");
    ez2_menu_entry(&game, 0, "COIN(S) PER CREDIT", kCoins, 4);
    ez2_menu_entry(&game, 1, "ATTRACT SOUND", kOnOff, 2);
    ez2_menu_entry(&game, 2, "RESET", kOnOff, 1);
    ez2_menu_entry(&game, 3, "EXIT", kOnOff, 1);
    game.rows[2].choice_count = 0; game.rows[2].enabled = 1;
    game.rows[3].choice_count = 0; game.rows[3].enabled = 1;
    game.rows[0].value = g_credit.need == 1 ? 1 : g_credit.need == 4 ? 2
                       : g_credit.need == 5 ? 3 : 0;
    game.rows[1].value = g_adv_sound ? 1 : 0;
    ez2_menu_init(&sound, "SOUND TEST");
    ez2_menu_entry(&sound, 0, "TONE  LOW",          kOnOff, 1);
    ez2_menu_entry(&sound, 1, "TONE  HIGH",         kOnOff, 1);
    ez2_menu_entry(&sound, 2, "TONE  CENTER",       kOnOff, 1);
    ez2_menu_entry(&sound, 3, "TONE  TREBLE LEFT",  kOnOff, 1);
    ez2_menu_entry(&sound, 4, "TONE  BASS LEFT",    kOnOff, 1);
    ez2_menu_entry(&sound, 5, "STOP",               kOnOff, 1);
    ez2_menu_entry(&sound, 6, "",                   0, 0);
    ez2_menu_entry(&sound, 7, "MACHINE VOLUME",     kVol, 2);
    ez2_menu_entry(&sound, 8, "RESET",              kOnOff, 1);
    ez2_menu_entry(&sound, 9, "EXIT",               kOnOff, 1);
    {
        int q;

        for (q = 0; q < 10; q++)
            if (q != 7) {
                sound.rows[q].choice_count = 0;
                sound.rows[q].enabled = q != 6;   /* buildMenu disables row 6 */
            }
        sound.rows[7].value = 1;
    }
    {
        char sp[2048];

        if (ez2_vfs_resolve(root, "system\\TestMode\\SoundTest_Bass.ssf", sp, sizeof sp))
            tone_bass = ezSoundLoad(sp);
        if (ez2_vfs_resolve(root, "system\\TestMode\\SoundTest_Treble.ssf", sp, sizeof sp))
            tone_treble = ezSoundLoad(sp);
    }
    ez2_menu_init(&book, "BOOKKEEPING");
    ez2_menu_entry(&book, 0, "COIN",         kOnOff, 1);
    ez2_menu_entry(&book, 1, "TOTAL COIN",   kOnOff, 1);
    ez2_menu_entry(&book, 2, "SERVICE COIN", kOnOff, 1);
    ez2_menu_entry(&book, 3, "TOTAL PLAY",   kOnOff, 1);
    ez2_menu_entry(&book, 4, "DELETE RANKING   (not served)", 0, 0);
    ez2_menu_entry(&book, 5, "RESET",        kOnOff, 1);
    ez2_menu_entry(&book, 6, "EXIT",         kOnOff, 1);
    book.rows[5].choice_count = 0; book.rows[5].enabled = 1;
    book.rows[6].choice_count = 0; book.rows[6].enabled = 1;
    {
        int q;

        for (q = 0; q < 4; q++)
            book.rows[q].enabled = 0;           /* read-outs */
    }
    /* The ctor @0x4766e0 lights outputs 8, 9, 10 and 13 - the four buttons
     * that drive the menu (8.8). */
    {
        ez2_lamps *lp = ez2_lights_model();

        ez2_lamps_set(lp, EZ2_LAMP_P1_START, 1);
        ez2_lamps_set(lp, EZ2_LAMP_P2_START, 1);
        ez2_lamps_set(lp, EZ2_LAMP_EFFECT1, 1);
        ez2_lamps_set(lp, EZ2_LAMP_EFFECT4, 1);
    }

    /* THE PORT'S OWN PAGE. Everything here is a port setting; nothing on it
     * claims to be the game's. The four value rows are the settings file
     * (../ez2/portcfg.h) - each writes it as soon as it changes, so there is
     * no SAVE row to forget. The choice ORDER is the enum order, which is
     * what lets a row's value be assigned straight across. */
    static const char *const kWide[]  = { "OFF  640x480",
                                          "ON   854x480 16:9",
                                          "4:3  1440x1080 window" };
    static const char *const kBga[]   = { "COVER", "NATIVE", "BACKDROP" };
    static const char *const kUi[]    = { "BACKDROP ONLY", "PILLARBOX",
                                          "FULL COVER" };
    static const char *const kAudio[] = { "SHARED", "EXCLUSIVE", "ASIO" };

    /* The machine's playback devices, as a choice list, for whichever backend
     * the AUDIO row currently holds. */
    static const char *const kVolume[21] = {
        "0%", "5%", "10%", "15%", "20%", "25%", "30%", "35%", "40%", "45%",
        "50%", "55%", "60%", "65%", "70%", "75%", "80%", "85%", "90%", "95%",
        "100%"
    };

    audiodev_count = audiodev_build(kAudioDev);
    lang_count = lang_build(kLangRow);

    ez2_menu_init(&port, "PORT SETTINGS   (not in the original)");
    ez2_menu_entry(&port, PORT_ROW_WIDE,  "WIDESCREEN", kWide, 3);
    ez2_menu_entry(&port, PORT_ROW_FULL,  "FULLSCREEN", kOnOff, 2);
    ez2_menu_entry(&port, PORT_ROW_BGA,   "PLAY BACKGROUND FILL", kBga, 3);
    ez2_menu_entry(&port, PORT_ROW_UI,    "MENU SCREENS", kUi, 3);
    /* THREE ON WINDOWS, TWO ELSEWHERE. Offering ASIO on a Linux cabinet would
     * be a row that can be moved and does nothing - ezAudioBackend refuses it
     * and says so - and a setting that silently declines is worse than one
     * that is not there. */
    ez2_menu_entry(&port, PORT_ROW_AUDIO, "AUDIO", kAudio, EZ_AUDIO_ROWS);
    /* WHICH CARD, when AUDIO is EXCLUSIVE. The choices are this machine's
     * playback devices - out of /proc/asound on Linux, out of WASAPI's
     * endpoint list on Windows - so the row offers what is actually here
     * rather than asking a person to know that their headphone jack is
     * `hw:2,0`. AUTO is first and is what an unset AudioDevice means. */
    ez2_menu_entry(&port, PORT_ROW_AUDIODEV, "AUDIO DEVICE", kAudioDev,
                   audiodev_count);
    /* THE NATIVE TEXT'S WORDS (TEXT.md): ORIGINAL, then every language the
     * text folder has a strings file for. */
    ez2_menu_entry(&port, PORT_ROW_LANG, "TEXT LANGUAGE", kLangRow, lang_count);
    /* THE MASTER GAIN (portcfg.h's Volume): the mixer sums every voice and
     * a dense chart's sum runs past full scale; this is the knob to back it
     * off. 5% a step; the mixer's knee rounds what still goes over. */
    ez2_menu_entry(&port, PORT_ROW_VOLUME, "MASTER VOLUME", kVolume, 21);
    ez2_menu_entry(&port, 8, "  audio: next launch. language: next screen", 0, 0);
    ez2_menu_entry(&port, PORT_ROW_KEYMAP, "INPUT MAP", kOnOff, 1);
    ez2_menu_entry(&port, 10, "  keys, pad buttons, hats and the turntables", 0, 0);
    ez2_menu_entry(&port, PORT_ROW_BG, "BACKGROUND (UseBackground)", kOnOff, 2);
    ez2_menu_entry(&port, 12, "NOTE SKIN", 0, 0);
    ez2_menu_entry(&port, 13, "  FX3 on the song select's option page", 0, 0);
    ez2_menu_entry(&port, PORT_ROW_BACK, "BACK", kOnOff, 1);
    port.rows[PORT_ROW_KEYMAP].choice_count = 0;   /* a door, not a value */
    port.rows[PORT_ROW_KEYMAP].enabled = 1;
    port.rows[PORT_ROW_BACK].choice_count = 0;
    port.rows[PORT_ROW_BACK].enabled = 1;
    port.rows[PORT_ROW_BG].value = 1;
    port.rows[PORT_ROW_VOLUME].value = g_cfg.volume / 5;
    /* The page opens showing what is actually in force. */
    port.rows[PORT_ROW_WIDE].value  = g_cfg.wide;
    port.rows[PORT_ROW_FULL].value  = g_cfg.fullscreen;
    port.rows[PORT_ROW_BGA].value   = g_cfg.bga_mode;
    port.rows[PORT_ROW_UI].value    = g_cfg.ui_mode;
    port.rows[PORT_ROW_AUDIO].value = g_cfg.audio;
    {
        /* AUTO is index 0, so a device the file names sits at its own index
         * plus one; a name that is no longer here - the card was unplugged -
         * falls back to AUTO rather than to whatever happens to be at that
         * index now. */
        int at = -1, q;

        for (q = 0; q < g_audiodev_count; q++)
            if (strcmp(g_audiodev[q].id, g_cfg.audio_device) == 0)
                at = q;
        port.rows[PORT_ROW_AUDIODEV].value =
            (g_cfg.audio_device[0] && at >= 0) ? at + 1 : 0;
    }
    {
        int at = -1, q;

        for (q = 0; q < g_lang_count; q++)
            if (strcmp(g_lang_code[q], g_cfg.language) == 0)
                at = q;
        port.rows[PORT_ROW_LANG].value = (g_cfg.language[0] && at >= 0) ? at + 1 : 0;
    }

    /* THE LIGHTING TEST PAGE - TestLighting @0x476020, whose sink's onMenu
     * @0x475e60 has exactly these rows:
     *
     *     what == 0   setOutput(4, value)        the neon, straight off the row
     *     what == 1   setLamps(value, 5, {-1, 0, 1, 2, 3})
     *     what == 2   setFlags(0) and leave
     *
     * setLamps @0x475dd0 turns every channel in its table off and then the one
     * the row selects on, so the four cabinet lamps are a five-way pick with
     * "none" first - which is what the table's leading -1 is.
     *
     * The KEY lamps are not rows: the page's ctor arms the three routing
     * groups, so every key lamp follows its own button while the page is up.
     * That is the whole test - an operator presses each key and watches. */
    ez2_menu_init(&light, "LIGHTING TEST");
    ez2_menu_entry(&light, LIGHT_ROW_NEON, "NEON", kOnOff, 2);
    ez2_menu_entry(&light, LIGHT_ROW_LAMP, "CABINET LAMP", kLamp, 5);
    ez2_menu_entry(&light, 2, "  press each key - its lamp follows it", 0, 0);
    ez2_menu_entry(&light, LIGHT_ROW_BACK, "BACK", kOnOff, 1);
    light.rows[LIGHT_ROW_BACK].choice_count = 0;
    light.rows[LIGHT_ROW_BACK].enabled = 1;

    cur = &top;
    /* So the page can be captured. The menu is driven by cabinet inputs and
     * a screenshot has no hands; this is the same shape as EZ2_LUMA_TRACE and
     * --title-probe, and it only chooses which page opens. */
    {
        const char *want = getenv("EZ2_TEST_PAGE");

        if (want && strcmp(want, "port") == 0) {
            cur = &port;
            cur->index = cur->row_count - 1;
            page = 1;
        } else if (want && strcmp(want, "light") == 0) {
            cur = &light;
            cur->index = cur->row_count - 1;
            page = 2;
        } else if (want && strcmp(want, "input") == 0) {
            /* The input map is a page of its own, not a menu - so it opens
             * directly rather than by selecting a row. */
            run_keymap_page(frame_limit, shot);
            return 1;
        }
    }
    while (running && ezPlatformPump()) {
        EzInputEvent ev[32];
        int nev, i;

        ezBeginFrame();
        /* The lighting page drives the lamps from its own two rows, every
         * frame, which is what makes the page a test: onMenu @0x475e60 reacts
         * to a row CHANGING, and re-asserting the same values costs nothing
         * and needs no change hook. The routing (EZ2_LIGHTS_TEST) then puts
         * the key lamps under their buttons on top of it. */
        if (cur == &light) {
            ez2_lamps *lp = ez2_lights_model();
            static const int kLampCh[5] = { -1, 0, 1, 2, 3 };
            int sel = light.rows[LIGHT_ROW_LAMP].value, q;

            ez2_lamps_set(lp, EZ2_LAMP_NEON, light.rows[LIGHT_ROW_NEON].value);
            /* setLamps @0x475dd0: every channel in the table off, then the
             * selected one on. */
            for (q = 1; q < 5; q++)
                ez2_lamps_set(lp, kLampCh[q], 0);
            if (sel > 0 && sel < 5)
                ez2_lamps_set(lp, kLampCh[sel], 1);
            lights_frame(EZ2_LIGHTS_TEST, 0);
        }
        if (cur == &book) {
            snprintf(bk[0], sizeof bk[0], "%d", g_credit.total_coin + g_credit.service_coin);
            snprintf(bk[1], sizeof bk[1], "%d", g_credit.total_coin);
            snprintf(bk[2], sizeof bk[2], "%d", g_credit.service_coin);
            snprintf(bk[3], sizeof bk[3], "%d", g_credit.total_play);
            ez2_menu_choice(&book, 0, 0, bk[0]);
            ez2_menu_choice(&book, 1, 0, bk[1]);
            ez2_menu_choice(&book, 2, 0, bk[2]);
            ez2_menu_choice(&book, 3, 0, bk[3]);
        }
        if (input_page) {
            testmenu_input_page(kc);
        } else {
            /* The director's own hint @0x49f990. */
            testmenu_draw(cur,
                          "1P Start Button to Up, 2P Start Button to Down, "
                          "Effect 1 Button to Enter", 0);
            /* Where the port's settings go, said on the page that writes
             * them - a setting whose file nobody can find is a setting
             * nobody trusts. Shortened at the home directory and, if it is
             * still too long for the row, at the front: the tail of a path
             * is the part that identifies it. */
            if (cur == &port && g_cfg_path[0]) {
                const char *home = getenv("HOME");
                char shown[96], note[128];
                size_t hn = home ? strlen(home) : 0;

                if (hn && strncmp(g_cfg_path, home, hn) == 0)
                    snprintf(shown, sizeof shown, "~%s", g_cfg_path + hn);
                else
                    snprintf(shown, sizeof shown, "%s", g_cfg_path);
                if (strlen(shown) > 52) {
                    char cut[96];
                    snprintf(cut, sizeof cut, "...%s",
                             shown + strlen(shown) - 49);
                    snprintf(shown, sizeof shown, "%s", cut);
                }
                snprintf(note, sizeof note, "%s %s",
                         saved ? "saved to" : "settings:", shown);
                ezDrawText(32, SCREEN_H - 64, note,
                           saved ? 0xff40ff80 : 0xff707070);
            }
        }
        ezEndFrame();
        /* --frames bounds it the way it bounds every other screen, which is
         * what makes the menu capturable at all. */
        if (frame_limit > 0 && frames == frame_limit - 1)
            take_shot(shot);
        ezPresent();
        frames++;
        if (frame_limit > 0 && frames >= frame_limit)
            running = 0;
        frame_pace();

        nev = menu_events(ev, 32, TT_NONE);
        for (i = 0; i < nev; i++) {
            if (!ev[i].down)
                continue;
            if (input_page) {
                /* TestInput @0x4753e0 leaves on TEST, or on FX1 and FX3 held
                 * together. */
                if (ev[i].channel == EZ_IN_TEST ||
                    (ezInputDown(EZ_IN_EFFECT1) && ezInputDown(EZ_IN_EFFECT3)))
                    input_page = 0;
                continue;
            }
            switch (ev[i].channel) {
            /* WHICH ROW - SystemMenu::update2 @0x474660: SERVICE (2) and 2P
             * START (5) call nextRow, 1P START (4) walks the index back to
             * the previous enabled row. The director's hint @0x49f990 says
             * it: "1P Start Button to Up, 2P Start Button to Down, Effect 1
             * Button to Enter". The port had the two starts the other way
             * round (SCREEN-AUDIT.md 8.1). */
            case EZ_IN_SERVICE:
            case EZ_IN_P2_START:
                ez2_menu_next_row(cur);
                break;
            case EZ_IN_START:
                ez2_menu_prev_row(cur);
                break;
            /* WHICH VALUE - the same update2: TEST (1) or EFFECT 1 (6) on a
             * value row is `value++` wrapping to 0; EFFECT 4 (9) is
             * prevChoice @0x474490. The port stepped down on both and had
             * no EFFECT 4 (8.2). */
            case EZ_IN_EFFECT1:
                menu_step_value(cur, &port, &saved, +1);
                break;
            case EZ_IN_EFFECT4:
                menu_step_value(cur, &port, &saved, -1);
                break;
            case EZ_IN_TEST:
                /* A row with values CYCLES; a row without them is a door and
                 * TEST opens it. That is the whole rule, and it is why TEST
                 * can be the value button without stranding KEY MAP, BACK or
                 * EXIT. */
                if (cur->rows[cur->index].choice_count > 0) {
                    menu_step_value(cur, &port, &saved, +1);
                    break;
                }
                if (cur == &top) {
                    /* Every page constructor parks the cursor on its EXIT
                     * row (TestLighting @0x476020 m_index = 2, TestGameOption
                     * @0x475220 = 3, TestBookkeeping @0x474d80 = 6, TestSound
                     * @0x477000 = 9); the port's two pages end in BACK. */
                    switch (cur->index) {
                    case 1: run_video_page(); break;
                    case 2: input_page = 1; break;
                    case 4: cur = &sound; page = 4;
                            cur->index = cur->row_count - 1; break;
                    case 5: cur = &book; page = 5;
                            cur->index = cur->row_count - 1; break;
                    case 3: cur = &light; page = 2;
                            cur->index = cur->row_count - 1; break;
                    case 6: cur = &game; page = 3;
                            cur->index = cur->row_count - 1; break;
                    case 7: running = 0;  break;
                    case 8: cur = &port; page = 1;
                            cur->index = cur->row_count - 1; break;
                    default: break;       /* a page the port does not serve */
                    }
                } else if (cur == &sound) {
                    int row = cur->index;

                    if (row <= 4) {
                        /* -10000 / +10000 / 0 of DirectSound volume, and
                         * the pans, straight from onMenu's five arms. */
                        static const int vol[5] = { -10000, 10000, 0, 0, 0 };
                        static const int panb[5] = { 0, 0, 0, 0, -10000 };
                        static const int pant[5] = { 0, 0, 0, -10000, 0 };

                        if (tone_bass) {
                            ezSoundVolume(tone_bass, vol[row]);
                            ezSoundPan(tone_bass, panb[row]);
                            if (!ezSoundPlaying(tone_bass))
                                ezSoundPlay(tone_bass, 1);
                        }
                        if (tone_treble) {
                            ezSoundVolume(tone_treble, vol[row]);
                            ezSoundPan(tone_treble, pant[row]);
                            if (!ezSoundPlaying(tone_treble))
                                ezSoundPlay(tone_treble, 1);
                        }
                    } else if (row == 5 || row == 8 || row == 9) {
                        if (tone_bass) ezSoundStop(tone_bass);
                        if (tone_treble) ezSoundStop(tone_treble);
                        if (row == 8)
                            sound.rows[7].value = 1;
                        if (row == 9) {
                            cur = &top;
                            page = 0;
                        }
                    }
                } else if (cur == &book) {
                    if (cur->index == 5) {
                        g_credit.total_coin = 0;
                        g_credit.service_coin = 0;
                        g_credit.total_play = 0;
                    } else if (cur->index == 6) {
                        cur = &top;
                        page = 0;
                    }
                } else if (cur == &game) {
                    if (cur->index == 2) {
                        game.rows[0].value = 2;
                        game.rows[1].value = 0;
                    } else if (cur->index == 3) {
                        g_credit.need = kCoinRaw[game.rows[0].value & 3];
                        g_adv_sound = game.rows[1].value ? 1 : 0;
                        cur = &top;
                        page = 0;
                    }
                } else if (cur == &light) {
                    if (cur->index == LIGHT_ROW_BACK) {
                        /* onMenu's `what == 2`: setFlags(0), then leave. */
                        lights_off();
                        cur = &top;
                        page = 0;
                    }
                } else {
                    if (cur->index == PORT_ROW_KEYMAP)
                        run_keymap_page(0, 0);
                    else if (cur->index == PORT_ROW_BACK) {
                        cur = &top;
                        page = 0;
                    }
                }
                break;
            default:
                break;
            }
        }
    }
    if (tone_bass) { ezSoundStop(tone_bass); ezSoundFree(tone_bass); }
    if (tone_treble) { ezSoundStop(tone_treble); ezSoundFree(tone_treble); }
    (void)page;
    return 1;
}

static int run_title(const char *root, const char *exe, const char *shot,
                     int auto_go, int fast)
{
    g_screen = "title"; trace_screen();
    lights_off();
    /* TitleDirector's ctor clears the secret-table flag (g_1b2eb70 = 0
     * @0x44e9b0's field defaults) - a new credit starts on the normal
     * tables. */
    ez2_ranking_set_alt(0);

    char path[2048];
    ez2_bga_clip *loop = 0, *logo = 0, *press = 0, *outro = 0, *scan = 0;
    ez2_bga_clip *ver = 0;
    /* Title_Intro\Coin.str: the screen-open intro (119 frames), ticked by
     * update @0x44df60 between the background and the logo while
     * `m_1648 = (have != 0) ? 1 : (need == 0)` - always in free play.
     * Common\InsertCoin.str replaces the press-start prompt while
     * `have < need`, and Common\Coin.str runs over the prompt on every coin
     * in coin mode (SCREEN-AUDIT.md 1.3, 1.10). */
    ez2_bga_clip *coin_intro = 0, *insert = 0, *coin = 0;
    int coin_intro_frame = 0, coin_frame = -1;
    /* The attract cycle: `have == 0 && SatSub(now, m_1628) >= 0xb3b0 &&
     * need != 0` - 46 s idle in coin mode with no coin - orders a 128-frame
     * fade (ScrFader 2,2) and leaves with code 3 = WarningShort, then a
     * fresh title (update2 @0x44f4d0, 1.9). TEST leaves with code 2 and
     * runGame likewise builds a fresh title after the menu (1.12). */
    int attract = 0, restart = 0;
    EzSound *bgm = 0, *snd_start = 0;
    Fade fd;
    int frames = 0, go = 0, go_frame = 0;
    int seat[2] = { 0, 0 };           /* findListA(0/1): who START has seated */
    /* --title-probe's tally: how the frame's luminance moved. */
    int luma_prev = -1, luma_min = 256, luma_max = -1;
    int luma_jumps = 0, luma_read = 0;
    /* Counted only while the screen is IDLE - before START. That is the
       window where the ONLY thing moving is the background chart cycling
       its cells, so it isolates the animation from the closing chart and
       from the fade, both of which move the luminance on their own and
       would otherwise mask a frozen background. */
    int idle_frames = 0, idle_moved = 0;
    /* Sampled on the frame START is taken - not later, so the answer does
       not depend on how far the start sample has got. -1 means the sound
       never loaded. */
    int snd_bgm_after = -1, snd_start_after = -1;

    if (ez2_vfs_resolve(root, "system\\title\\titleloop\\Title.str",
                        path, sizeof path))
        loop = ez2_bga_clip_open(path);
    /* THE LOGO IS ITS OWN CHART, and it was simply never opened - which is
       why the attract screen had a corridor and no EZ2AC on it. The matched
       TitleDirector ctor @0x44e9b0 (../../src/titlector.cpp) loads five
       looping charts under System\\Title, and its update @0x44df60
       (../../src/titledirector.cpp) ticks them in this order: the background
       (m_1d4 = TitleLoop\\Title.str), the coin chart while it runs, THE LOGO
       (m_12c0 = Logo\\Logo.str), the version plate (m_a48), and then either
       the attract chart or the prompt. The version plate wants its digits
       set through setCell and is not drawn yet. */
    /* NO SCANLINE OVERLAY. The ctor @0x44e9b0 attaches Common\Scanline.str
       to m_10a4 and the ORIGINAL NEVER TICKS IT: the decomp side scanned
       .text for the displacement (REQUESTS.md, 2026-09-03) and found only
       the ctor's two sites, 0x44ea9b and 0x44f092, inside the one function
       0x44e9b0..0x44f2da; Title.str's rows reference only title0000..0019
       and that art has no lines baked in. The port drew one for a while on
       the owner's cabinet observation (2026-08-30); once the owner
       concluded the cabinet runs this very binary (2026-09-03) the bytes
       are the authority and the draw went, load and all. */
    if (ez2_vfs_resolve(root, "system\\title\\Logo\\Logo.str",
                        path, sizeof path))
        logo = ez2_bga_clip_open(path);
    /* THE VERSION PLATE - the ctor's +0xa48 chart (../../src/titlector.cpp:163),
     * ticked by update @0x44df60 right after the logo. Two spellings: at or
     * under 999 it is `common\ver.str` with three digit cells, and over 999
     * `common\ver_over.str` with a fourth for the thousands. The number is
     * "GameVersion" out of system\title\common\version.ini, read through the
     * same profile loader as EZ2AC.ini (KEngineApp::loadProfiles @0x401240) -
     * a file that will not load leaves it at zero, which is the original's
     * own fallback.
     *
     * The cells are 1 (thousands, over form only), 2, 4, 5 - THREE IS SKIPPED,
     * and it is the separator the .str draws itself. Each takes one of the ten
     * `common\ver_%d.bmp` glyphs. */
    {
        int vn = 0;

        if (ez2_vfs_resolve(root, "system\\title\\common\\version.ini",
                            path, sizeof path))
            vn = ez2_ini_int_at(path, exe, "GameVersion", 0);
        /* THE PORT'S OWN BUILD, when the build knows it (cmake/version.cmake:
         * the repository's commit count, 1510 reading "15.10") - the number
         * on the title tracks the executable, not the data (the owner,
         * 2026-09-06). Built without git it is 0 and the data's stays. */
        if (EZ2PORT_BUILD > 0)
            vn = EZ2PORT_BUILD;
        if (ez2_vfs_resolve(root,
                            vn > 999 ? "system\\title\\common\\ver_over.str"
                                     : "system\\title\\common\\ver.str",
                            path, sizeof path))
            ver = ez2_bga_clip_open(path);
        if (ver) {
            static const int cell[4] = { 1, 2, 4, 5 };
            int digit[4], q;

            digit[0] = vn / 1000 % 10;
            digit[1] = vn / 100 % 10;
            digit[2] = vn / 10 % 10;
            digit[3] = vn % 10;
            for (q = (vn > 999) ? 0 : 1; q < 4; q++) {
                char leaf[64];

                /* The GAME-RELATIVE name, not a vfs_resolve'd one: the ten
                 * glyphs ship as `.abm` and only ezTextureLoad knows the
                 * .bmp -> .abm fallback (platform/common/ezpath.c). Resolving
                 * the .bmp here would simply fail and set no digit at all. */
                snprintf(leaf, sizeof leaf,
                         "system\\title\\common\\ver_%d.bmp", digit[q]);
                ez2_bga_clip_set_texture(ver, cell[q], 0, leaf);
            }
        }
    }
    if (ez2_vfs_resolve(root, "system\\title\\Common\\pressstart.str",
                        path, sizeof path))
        press = ez2_bga_clip_open(path);
    if (ez2_vfs_resolve(root, "system\\title\\Common\\InsertCoin.str",
                        path, sizeof path))
        insert = ez2_bga_clip_open(path);
    if (ez2_vfs_resolve(root, "system\\title\\Common\\Coin.str",
                        path, sizeof path))
        coin = ez2_bga_clip_open(path);
    if ((g_credit.have != 0 || g_credit.need == 0) &&
        ez2_vfs_resolve(root, "system\\title\\Title_Intro\\Coin.str",
                        path, sizeof path))
        coin_intro = ez2_bga_clip_open(path);
    /* THE CLOSING ANIMATION. START does not cut to the mode select: the
       handoff @0x44dec0 (TitleDirector::m44dec0, matched) sets m_attract, and
       from that frame update @0x44df60 ticks m_82c - Title_Outro\Intro.str,
       attached with the loop flag CLEAR so it plays once - in place of the
       prompt, and the screen ends when that chart reports done (`if
       (c->isDone()) soundBank->v0(1)`). The background and the logo keep
       running underneath, because update ticks them before the branch.
       The clip carries its own black layers (0_black.bmp on three of its
       six), so it fades itself out and wants no fade of ours over it. */
    if (ez2_vfs_resolve(root, "system\\title\\Title_Outro\\Intro.str",
                        path, sizeof path))
        outro = ez2_bga_clip_open(path);
    if (ez2_vfs_resolve(root, "system\\title\\Title.ssf", path, sizeof path))
        bgm = ezSoundLoad(path);
    /* THE START SOUND. m44e680 @0x44e680 (TitleDirector::m44e680, matched -
       src/titleseat.cpp) is what a START press reaches, and after it seats
       the player and runs the handoff it PLAYS the sample the ctor made from
       "start.wav": `m_14e8->s4(0)`, slot 4 being play. The tree ships it as
       system\title\start.ssf, the same .wav -> .ssf redirection the
       textures get. */
    if (ez2_vfs_resolve(root, "system\\title\\start.ssf", path, sizeof path))
        snd_start = ezSoundLoad(path);
    /* The ctor starts Title.wav only with `AdvSound == 1` or coins in;
     * update2 re-issues the play every frame while `have != 0` (1.11). */
    if (bgm && (g_adv_sound == 1 || g_credit.have != 0))
        ezSoundPlay(bgm, 1);

    if (g_title_probe)
        printf("title: charts bg=%d logo=%d prompt=%d outro=%d\n",
               loop != 0, logo != 0, press != 0, outro != 0);

    fade_reset(&fd);

    while (ezPlatformPump()) {
        EzInputEvent ev[32];
        int nev, k;

        ez2_lights_title_seated(seat[0] || seat[1]);
        lights_frame(EZ2_LIGHTS_TITLE, 0);
        if (go && outro && ez2_bga_clip_frames(outro) > 0) {
            int n = ez2_bga_clip_frames(outro);

            if (frames - go_frame >= n)
                break;
            /* THE TAIL IS A HOLD, and it is the original's hold: the chart
               runs 240 frames but its moving layer (41 cells) has its last
               pose at 81, so the corridor rush finishes in ~1.4s and the
               remaining ~2.6s is the last frame held until isDone. The
               engine covers that with the ScrFader m44dec0 orders at START
               (@0x450420, a 2->2 fade); the port's own fade is ten frames,
               so starting it at START would simply hide the animation.
               Running it over the last ten frames instead keeps the
               animation visible and still leaves on a fade rather than a
               cut. The clip's three black layers do NOT black the screen
               here: the corridor layer above them draws with ONE/ZERO and
               overwrites them. */
            if (frames - go_frame >= n - FADE_OUT_FRAMES)
                fade_leave(&fd, frames);
        } else if (go && fade_gone(&fd, frames)) {
            break;
        }
        if (!go && auto_go && frames >= (g_title_probe ? 120 : 30)) {
            go = 1;
            go_frame = frames;
            title_start(bgm, snd_start);
            snd_bgm_after   = bgm ? ezSoundPlaying(bgm) : -1;
            snd_start_after = snd_start ? ezSoundPlaying(snd_start) : -1;
            if (!outro)
                fade_leave(&fd, frames);
        }

        ezBeginFrame();
        fill_screen(0xff000000);
        /* The road and the scanline over it are the backdrop; the logo, the
         * version plate and the START prompt are the screen's own. */
        ezPushAnchor(g_bg_anchor);
        if (loop && ez2_bga_clip_frames(loop) > 0)
            ez2_bga_clip_draw(loop, frames % ez2_bga_clip_frames(loop));
        ezPopAnchor();
        if (coin_intro && coin_intro_frame < ez2_bga_clip_frames(coin_intro)) {
            ez2_bga_clip_draw(coin_intro, coin_intro_frame);
            coin_intro_frame++;
        }
        if (logo && ez2_bga_clip_frames(logo) > 0)
            ez2_bga_clip_draw(logo, frames % ez2_bga_clip_frames(logo));
        /* update @0x44df60's order: background, coin chart, logo, THEN the
         * version plate, then the attract chart or the prompt. */
        if (ver && ez2_bga_clip_frames(ver) > 0)
            ez2_bga_clip_draw(ver, frames % ez2_bga_clip_frames(ver));
        /* The prompt until START, the closing chart after it - the same
           either/or the original's update makes on m_attract. */
        if (go && outro && ez2_bga_clip_frames(outro) > 0)
            ez2_bga_clip_draw(outro, frames - go_frame);
        else {
            ez2_bga_clip *pr = ez2_credit_enough(&g_credit) || !insert ? press
                                                                       : insert;

            if (pr && ez2_bga_clip_frames(pr) > 0)
                ez2_bga_clip_draw(pr, frames % ez2_bga_clip_frames(pr));
            if (coin && coin_frame >= 0 && coin_frame < ez2_bga_clip_frames(coin)) {
                ez2_bga_clip_draw(coin, coin_frame);
                coin_frame++;
            }
        }
        if (!loop)
            ezDrawText(240, 220, "EZ2PORT - PRESS START", 0xffffffff);
        credit_plate_draw(root);
        draw_fade(fade_level(&fd, frames));
        ezEndFrame();
        take_shot(shot);          /* --screen title --shot FILE [--shot-skip N] */
        if (g_title_probe) {
            int lv = ezFrameLuma();

            if (lv >= 0) {
                luma_read++;
                if (lv < luma_min) luma_min = lv;
                if (lv > luma_max) luma_max = lv;
                if (luma_prev >= 0) {
                    if (!go) {
                        idle_frames++;
                        if (lv != luma_prev)
                            idle_moved++;
                    }
                    /* THE COLOUR-KEY DEFECT'S SIGNATURE IS A JUMP, not a
                       level. The attract background is a slow pan: with the
                       key right, consecutive frames sit within about 4% of
                       each other (measured: a smooth 129..139 walk with no
                       step over 5). With bright art being keyed away, whole
                       cells drop out and the series swings - 131, 89, ...,
                       132, 89, 134 - steps of ~32% and ~50%. 25% is clear of
                       both. Counted only while IDLE (the closing chart
                       darkens on purpose) and only after the fade-IN has
                       finished, which ramps 0 to 130 in twelve frames and is
                       nothing but large steps. */
                    if (!go && frames > 20 && luma_prev >= 20) {
                        int d = lv - luma_prev;

                        if (d < 0)
                            d = -d;
                        if (d * 4 > luma_prev)
                            luma_jumps++;
                    }
                }
                /* EZ2_LUMA_TRACE=1 prints the series a failure is read
                   from - it is how the thresholds above were chosen, and it
                   is the first thing to look at when this test goes red. */
                if (getenv("EZ2_LUMA_TRACE"))
                    printf("LUMA %d %d\n", frames, lv);
                luma_prev = lv;
            }
        }
        if (frames == 25)
            take_shot(shot);
        ezPresent();
        frames++;

        nev = menu_events(ev, 32, TT_NONE);
        credit_pump(ev, nev);
        /* A coin landed (g_coinInserted): Common\Coin.str restarts over the
         * prompt in coin mode (`m_1638 == 0`), and a silent title starts
         * its song (update2's `have != 0` arm). */
        if (ez2_credit_take_inserted(&g_credit)) {
            if (g_credit.need != 0)
                coin_frame = 0;
            if (bgm && !go && !ezSoundPlaying(bgm))
                ezSoundPlay(bgm, 1);
        }
        if (!go && !attract && g_credit.need != 0 && g_credit.have == 0 &&
            frames >= 46 * 60) {
            attract = 1;
            fd.out_frames = 128;
            fade_leave(&fd, frames);
        }
        if (attract && fade_gone(&fd, frames))
            break;
        for (k = 0; k < nev; k++) {
            /* THE TEST BUTTON, from the attract screen - where an operator
             * presses it on the cabinet: the title leaves with code 2,
             * runGame runs the test screen and builds a NEW title round
             * (the dtor @0x44dcc0 stops the samples; the song restarts). */
            if (ev[k].down && ev[k].channel == EZ_IN_TEST) {
                restart = 1;
                break;
            }
            /* EITHER SIDE STARTS, AND BOTH CAN. update2 @0x44f4d0 tests
               `getState(4) == 2` and `getState(5) == 2` independently every
               frame, each into m44e680 @0x44e680 (src/titleseat.cpp) with
               that side's slot - and that path refuses a side already in
               list A, refuses when consume() @0x418890 says no, and
               otherwise seats it, stops the song and plays start.wav. So a
               second START on the OTHER side while the outro plays seats
               the second player and the mode runs two-player from the
               title. Two gates sit in front of the tests: they live in the
               `have != 0` arm (a counter never bumped ignores START even in
               free play - ez2/credit.h) and behind `m_104 >= 0x14`, twenty
               frames. The seat the port plays is always the P1 side; a
               credit opened from P2's START alone is played there too. */
            if (ev[k].down &&
                (ev[k].channel == EZ_IN_START ||
                 ev[k].channel == EZ_IN_P2_START)) {
                int side = ev[k].channel == EZ_IN_P2_START;
                int handed = go && (!outro ||
                                    frames - go_frame >=
                                        ez2_bga_clip_frames(outro));

                if (g_credit.have == 0 || frames < 20 || seat[side] ||
                    handed || !ez2_credit_consume(&g_credit))
                    continue;
                seat[side] = 1;
                title_start(bgm, snd_start);
                if (!go) {
                    go = 1;
                    g_seat = side;
                    go_frame = frames;
                    snd_bgm_after   = bgm ? ezSoundPlaying(bgm) : -1;
                    snd_start_after = snd_start ? ezSoundPlaying(snd_start) : -1;
                    if (!outro)
                        fade_leave(&fd, frames);
                } else {
                    g_p2_join = 1;
                }
            }
        }
        if (restart)
            break;
        /* --fast keeps every frame but stops waiting for it, so the closing
           chart's four seconds do not land on the test suite's wall clock. */
        frame_pace();
    }
    if (bgm) {
        ezSoundStop(bgm);
        ezSoundFree(bgm);
    }
    if (snd_start) {
        ezSoundStop(snd_start);
        ezSoundFree(snd_start);
    }
    if (g_title_probe) {
        const char *why = 0;

        printf("title: %d frames, luma %d..%d over %d reads, idle %d/%d "
               "moved, jumps %d\n", frames,
               luma_min > luma_max ? -1 : luma_min, luma_max, luma_read,
               idle_moved, idle_frames, luma_jumps);
        printf("title: on start - song playing %d, trigger playing %d\n",
               snd_bgm_after, snd_start_after);

        /* Each test is one of the three defects this screen shipped with. */
        if (!loop || !logo || !press || !outro)
            why = "a chart did not open";          /* the missing logo */
        else if (luma_read < 30)
            why = "the framebuffer could not be read";
        else if (luma_max < 20)
            why = "the screen is black";
        /* The background cycles half a cell per frame, so a working idle
           phase changes the picture on roughly every second frame. A third
           of them is a wide margin under that and still nowhere near what a
           frozen background produces, which is zero. */
        else if (idle_frames < 60 || idle_moved * 3 < idle_frames)
            why = "the picture never changes";     /* the frozen animation */
        else if (luma_jumps > 0)
            why = "the picture jumps";             /* the colour-key flicker */
        /* m44e680 @0x44e680 stops the attract song and plays the trigger.
           Neither is visible in a frame, and both were wrong. */
        else if (snd_start_after != 1)
            why = "the start sound did not play";
        else if (snd_bgm_after == 1)
            why = "the attract song kept playing";

        if (why)
            printf("title: FAIL - %s\n", why);
        else
            printf("title: ok\n");
    }

    ez2_bga_clip_free(loop);
    ez2_bga_clip_free(scan);
    ez2_bga_clip_free(logo);
    ez2_bga_clip_free(ver);
    ez2_bga_clip_free(press);
    ez2_bga_clip_free(outro);
    ez2_bga_clip_free(coin_intro);
    ez2_bga_clip_free(insert);
    ez2_bga_clip_free(coin);
    if (!ezPlatformPump())
        return 0;
    if (restart)
        return 2;
    if (attract)
        return 3;
    return go;
}

/* MODE SELECT - the screen the launcher used to replace with an argument.
 * The real backdrop movie and BGM, the mode's own text plate (the same
 * modetext%02d the intro composites), the scratch to turn, START to
 * confirm. Writes the chosen mode's canonical name and returns 1; 0 when
 * the window closed. */
/* THE MODE SELECT'S OWN CONFIRM HOLD - ModeSelectDirector states 2 and 3
 * (update2 @0x44c860:590-665, SCREEN-AUDIT.md 2.4): state 2 fades to black
 * at -30 a frame while `m_1a40` (Mode_Intro.str) takes the mode's mask and
 * plate (cells 4 and 5 here - see the note at the store); state 3 plays ModeIntro.wav, pumps f9434
 * by 0x14 a frame while it plays, and leaves when the chart is done and
 * f9434 >= 0x1a4. CV2 (mode 12) holds `cv2mix\title\intro.str` with
 * `CV2Mix\title\start.wav` and leaves at f9434 >= 0xc8. No input is read.
 * This, not DrawModeIntroDirector, is the intro a player sees on the way
 * in; the runner never calls runModeIntro before the first song select. */
static int run_mode_hold(const char *root, int mode_index,
                         int frame_limit, const char *shot)
{
    char path[2048], snd[2048], img[96];
    ez2_bga_clip *clip = 0;
    int rc;

    if (mode_index == (int)EZ2_MODE_CV2) {
        if (ez2_vfs_resolve(root, "system\\cv2mix\\title\\intro.str", path,
                            sizeof path))
            clip = ez2_bga_clip_open(path);
        if (!ez2_vfs_resolve(root, "system\\CV2Mix\\title\\start.ssf", snd,
                             sizeof snd))
            snd[0] = 0;
    } else {
        if (ez2_vfs_resolve(root, "system\\modeselect\\VF_ModeInout\\Mode_Intro.str",
                            path, sizeof path))
            clip = ez2_bga_clip_open(path);
        if (clip && mode_index >= 0 && mode_index < 12) {
            /* THE MASK GOES IN CELL 4, NOT CELL 1. ModeSelectDirector's
             * state 2 stores it with setCell(1, 0, ...) (update2
             * @0x44c860:594) and the port copied that - but Mode_Intro.str's
             * layer 1 is 00_black, the full-screen plate at DESTCOLOR that
             * blacks the frame out, and its layer 4 is the mask slot, which
             * the file fills with 5K ONLY's mask. Stored that way, every
             * mode but the first drew 5K ONLY's dark cutout under its own
             * plate through the burst - "a strange shadow that doesn't line
             * up with the text" (the owner, 2026-09-04) - and the frame
             * lost its black-out. DrawModeIntroDirector's ctor @0x46a260
             * fills the same clip with setCell(4, 0, mask) / (5, 0, plate),
             * which is what the file's layers mean; the port follows that
             * here and treats the mode select's cell 1 as the original's own
             * slip, visible on the cabinet only as far as the burst is
             * bright behind it. */
            snprintf(img, sizeof img,
                     "system\\modeselect\\VF_ModeInOut\\modetext%02d_m.bmp",
                     mode_index + 1);
            ez2_bga_clip_set_texture(clip, 4, 0, img);
            snprintf(img, sizeof img,
                     "system\\modeselect\\VF_ModeInOut\\modetext%02d.bmp",
                     mode_index + 1);
            ez2_bga_clip_set_texture(clip, 5, 0, img);
        }
        if (!ez2_vfs_resolve(root, "system\\modeselect\\ModeIntro.ssf", snd,
                             sizeof snd))
            snd[0] = 0;
    }
    if (!clip)
        return 1;
    rc = run_clip_screen(clip, snd[0] ? snd : 0, 0, 0, frame_limit, shot);
    ez2_bga_clip_free(clip);
    return rc;
}

static int run_mode_select(const char *root, char *mode_out, size_t mode_n,
                           const char *shot, int auto_go)
{
    g_screen = "mode"; trace_screen();
    lights_off();
    char path[2048];
    ez2_bga_video *bg = 0;
    EzSound *bgm = 0, *snd_hidden = 0;
    /* THE FOUR THE SCREEN ACTUALLY USES. The ctor @0x448550 makes eight
       samples and update2 @0x44c860 plays them: select.wav on every wheel
       step, ModeTap_fx.wav on the page cycle, decide.wav on the confirm,
       and timecount.wav once a second over the last ten. The port had only
       the BGM and the hidden-code sting, so nothing a player pressed made
       a sound. */
    EzSound *snd_move = 0, *snd_tap = 0, *snd_decide = 0, *snd_tick = 0;
    int last_tick_secs = -1;
    Fade fd;
    int frames = 0, cur = 0 /* the basic page's own seed: 5KeyMix */;
    int go = 0, page = 0, i, j;
    /* The page that is LEAVING: update @0x4491b0 grows its ease by 2.6 a
     * frame (cap 512) and drops its three channels by 0x32 while drawing
     * it at `x - ease` (SCREEN-AUDIT.md 2.11). */
    int prev_page = -1;
    /* The five `CategoryGlow\category_glow_<name>.str` charts (ctor
     * @0x44b8f0:390-396): the current page's runs every frame, looping
     * from frame 0x1e, the previous page's is reset (2.12). The table that
     * names them is placeholder .rdata; the tree's five names are mapped
     * to the pages by the STRIP'S OWN ORDER - LIGHT, STANDARD, COURSE,
     * CASUAL, SPECIAL left to right, which is the order FX1 walks the
     * pages: the basic modes (5K Only, Ruby, Street) are the LIGHT tab and
     * the 5K..14K standard page the STANDARD one. It was the other way
     * round, and FX1 lit STANDARD, then LIGHT, then COURSE - "the order of
     * the tabs is messed up" (the owner, 2026-09-05). */
    static const char *const kGlowName[5] = {
        "Light", "standard", "course", "casual", "special"
    };
    ez2_bga_clip *glow[5] = { 0, 0, 0, 0, 0 };
    int glow_frame = 0;
    EzTexture *plate[5][4];
    EzTexture *bgGrad = 0, *timeFont[10], *cateSpecial = 0, *cateSpecialM = 0;
    ez2_bga_clip *layout = 0, *scanline = 0, *prompt = 0, *seated = 0;
    ez2_bga_clip *seated2 = 0, *prompt_coin = 0;
    /* The slide and the colour ramp, one set per page. */
    float ease[5];
    int c0[5], c1[5], c2[5];
    /* THE PAGE GRAPH - update2 @0x44c860's own walk. FIVE pages, not four:
     * the page-cycle chord runs f9628 0..4 and seeds f18 per page (0 basic,
     * 2 stco, 6 course, 0xa casual - catch is 1P-only, so a 2P build seeds
     * ScratchMix instead - 0xc special), and the wheel steps f18 inside each
     * page's own caps (@0x44c860's arms: stco 2..5, course 6..9, casual
     * 10..11, CV2 alone; 2P halves the first two at 3 and 7). This used to
     * be four pages with basic and stco merged into one 0..5 range, which is
     * why the screen could not lay them out the way the original does. */
    static const int kPageSeed[5] = { 0, 2, 6, 10, 12 };
    static const int kPageLo[5]   = { 0, 2, 6, 10, 12 };
    static const int kPageHi[5]   = { 2, 5, 9, 11, 12 };
    /* TWO PLAYERS IS A DIFFERENT GRAPH, not the same one with a mode
     * greyed out. update2 @0x44c860's page chord caps f9628 at 3 rather
     * than 4 - FOUR pages, no special page at all - and its page-3 arm
     * seeds 0xb, ScratchMix, where a solo cabinet seeds 0xa, EZ2Catch.
     * The per-page wheel arms halve two more ranges: stco stops at 3
     * instead of 5, course at 7 instead of 9, and the casual page is
     * PINNED to 0xb in both directions rather than walking 0xa..0xb.
     * (The port carried all of this in a comment and none of it in
     * code, so a duo session could reach Catch, which is 1P-only, and
     * the CV2 special page.) */
    static const int kPageSeed2[4] = { 0, 2, 6, 11 };
    static const int kPageLo2[4]   = { 0, 2, 6, 11 };
    static const int kPageHi2[4]   = { 2, 3, 7, 11 };
    const int *pgSeed, *pgLo, *pgHi;
    int npages;
    /* WHERE THE PLATES GO, from ModeSelectDirector::update @0x4491b0
     * (matched, ../../src/modeselectupdate.cpp). The basic, casual and
     * special pages are a vertical STACK at x = ease + 64; stco and course
     * are a horizontal ROW at y = 211 across x = ease + 91/214/337/460.
     * Every one slides in from the right on its page's own ease. */
    static const struct {
        int         count;
        int         mode[4];
        const char *leaf[4];       /* under System\ModeSelect\ModeText */
        float       x[4], y[4];
    } kPages[5] = {
        { 3, { 0, 1, 2 },
          { "basicmode_5KeyMix", "basicmode_RubyMix", "basicmode_StreetMix" },
          {  64.0f,  64.0f,  64.0f }, { 131.0f, 212.0f, 293.0f } },
        { 4, { 2, 3, 4, 5 },
          { "stco_5k", "stco_7k", "stco_10k", "stco_14k" },
          {  91.0f, 214.0f, 337.0f, 460.0f },
          { 211.0f, 211.0f, 211.0f, 211.0f } },
        { 4, { 6, 7, 8, 9 },
          { "course_5k", "course_7k", "course_10k", "course_14k" },
          {  91.0f, 214.0f, 337.0f, 460.0f },
          { 211.0f, 211.0f, 211.0f, 211.0f } },
        { 2, { 10, 11 },
          { "casual_EZ2Catch", "casual_ScratchMix" },
          {  64.0f,  64.0f }, { 161.0f, 242.0f } },
        { 1, { 12 }, { "speicalmode_cv2mix" }, { 64.0f }, { 208.0f } },
    };
    /* THE HIDDEN BUTTON CODES - ModeSelectDirector::m44c690 @0x44c690: a
     * prefix-matched key stream against the three pads at 0x4adde8 - code 0
     * is buttons 6,7,8,9 (it raises the e_rank flag and swaps the secret
     * tables in), code 1 is 6,7,6,7 (the sound only), code 2 is empty. A
     * false start restarts the stream from the key that broke it.
     *
     * CAB INPUTS 6..9 ARE THE EFFECTOR ROW. This used to say the map was
     * unread and put the codes on KEY1..KEY4; src/effectorinput.cpp reads
     * getState(6)/(7)/(8)/(9) as its four buttons, which names them. So the
     * codes are FX1..FX4 and the pads are typed here in cab numbering with
     * the channels derived, rather than renumbered by hand. */
    static const int kCode0[] = { 6, 7, 8, 9, -1 };
    static const int kCode1[] = { 6, 7, 6, 7, -1 };
    const int *codes[2];
    int cmdbuf[20], cmdlen = 0, cmddone[2] = { 0, 0 };

    codes[0] = kCode0;
    codes[1] = kCode1;

    if (ez2_vfs_resolve(root, "system\\modeselect\\bg\\Modeselect_BG.spv",
                        path, sizeof path))
        bg = ez2_bga_video_open(path);
    if (ez2_vfs_resolve(root, "system\\modeselect\\Modeselect_BGM.ssf",
                        path, sizeof path))
        bgm = ezSoundLoad(path);
    if (ez2_vfs_resolve(root, "system\\ModeSelect\\hiddencmd.ssf", path,
                        sizeof path) ||
        ez2_vfs_resolve(root, "system\\ModeSelect\\hiddencmd.wav", path,
                        sizeof path))
        snd_hidden = ezSoundLoad(path);
    /* The screen's own backdrop, in the order update @0x4491b0 draws it:
       the movie, the scanline chart, the gradient, then the layout chart. */
    if (ez2_vfs_resolve(root, "system\\modeselect\\bg\\Scanline.str",
                        path, sizeof path))
        scanline = ez2_bga_clip_open(path);
    if (ez2_vfs_resolve(root, "system\\modeselect\\ModeSelect_Layout.str",
                        path, sizeof path))
        layout = ez2_bga_clip_open(path);
    /* THE PROMPTS, from the block update @0x4491b0 falls into after the
       page arms. The ctor loads eight charts out of System\common and the
       draw picks between them: with ONE player seated and f18 in 0..6 it
       runs the press-start chart for that side when there are enough
       credits (m_24cc = 1PLAYERPressStart.str on getListAF8() == 1, m_26e8
       = 2PLAYER... on 0) and the insert-coin chart when there are not; and
       it runs 1Player.str / 2Player.str for whichever side is seated.
       `getListAF8()` is the SEATED side, so with P1 seated (the port's
       case) the prompt is the invitation to P2 - 2PLAYERPressStart.str, or
       2PLAYERInsertCoin.str while `have < need`. The port used to show the
       1PLAYER chart, which is the P2-seated arm (SCREEN-AUDIT.md 2.1). */
    if (ez2_vfs_resolve(root, "system\\Common\\2PLAYERPressStart.str",
                        path, sizeof path))
        prompt = ez2_bga_clip_open(path);
    if (ez2_vfs_resolve(root, "system\\Common\\2PLAYERInsertCoin.str",
                        path, sizeof path))
        prompt_coin = ez2_bga_clip_open(path);
    if (ez2_vfs_resolve(root, "system\\Common\\1Player.str",
                        path, sizeof path))
        seated = ez2_bga_clip_open(path);
    /* AND THE OTHER SIDE'S. update @0x4491b0's tail runs one per seated
       player - `if (findListA(0)) m_3174.m403940(); if (findListA(1))
       m_3390.m403940();` - m_3174 being 1Player.str and m_3390
       2Player.str. The port opened only the first, so a joined P2 made its
       sound and put nothing on screen. */
    if (ez2_vfs_resolve(root, "system\\Common\\2Player.str",
                        path, sizeof path))
        seated2 = ez2_bga_clip_open(path);
    for (i = 0; i < 5; i++) {
        snprintf(path, sizeof path,
                 "system\\ModeSelect\\CategoryGlow\\category_glow_%s.str",
                 kGlowName[i]);
        if (ez2_vfs_resolve(root, path, path, sizeof path))
            glow[i] = ez2_bga_clip_open(path);
    }
    bgGrad = ezTextureLoad("system\\modeselect\\bg\\bg_grad.bmp");
    cateSpecial = ezTextureLoad("system\\Modeselect\\t_cate_special.bmp");
    cateSpecialM = ezTextureLoad("system\\Modeselect\\t_cate_special_m.bmp");
    /* The countdown digits - Time_0..9, the ctor's own names. */
    for (i = 0; i < 10; i++) {
        snprintf(path, sizeof path,
                 "system\\ModeSelect\\TimeFont\\Time_%d.bmp", i);
        timeFont[i] = ezTextureLoad(path);
    }
    /* THE PLATES, LOADED ONCE. This used to ezTextureLoad and ezTextureFree
       the selected plate on every single frame. */
    for (i = 0; i < 5; i++) {
        ease[i] = 512.0f;
        c0[i] = c1[i] = c2[i] = 0;
        for (j = 0; j < 4; j++) {
            plate[i][j] = 0;
            if (j >= kPages[i].count)
                continue;
            snprintf(path, sizeof path,
                     "system\\ModeSelect\\ModeText\\%s.bmp",
                     kPages[i].leaf[j]);
            plate[i][j] = ezTextureLoad(path);
        }
    }

    if (ez2_vfs_resolve(root, "system\\ModeSelect\\select.ssf", path,
                        sizeof path))
        snd_move = ezSoundLoad(path);
    if (ez2_vfs_resolve(root, "system\\ModeSelect\\ModeTap_fx.ssf", path,
                        sizeof path))
        snd_tap = ezSoundLoad(path);
    if (ez2_vfs_resolve(root, "system\\ModeSelect\\decide.ssf", path,
                        sizeof path))
        snd_decide = ezSoundLoad(path);
    if (ez2_vfs_resolve(root, "system\\ModeSelect\\timecount.ssf", path,
                        sizeof path))
        snd_tick = ezSoundLoad(path);

    if (bgm)
        ezSoundPlay(bgm, 1);

    fade_reset(&fd);
    /* State 0 fades in at +10 a frame (update2 @0x44c860:192), 25 frames;
       state 2 out at -30 (:598), 9 frames. */
    fd.in_frames = 25;
    fd.out_frames = 9;

    while (ezPlatformPump()) {
        EzInputEvent ev[32];
        int nev, k;
        /* f95d8, seeded 0x28 by the ctor, and m44b750 @0x44b750 runs only
           from state 1 - AFTER the 25-frame fade-in - so the clock starts
           there (SCREEN-AUDIT.md 2.8). */
        int clock = frames - 25 < 0 ? 0 : frames - 25;
        int secs = 40 - clock / 60;

        lights_frame(EZ2_LIGHTS_MODESELECT, 0);
        if (secs < 0)
            secs = 0;
        /* m44b750 plays the tick on the second's edge: `f95d8 -= 1; if
           (f95d8 <= 0) f95fc = 1; if (f95fc == 0 && f95d8 < 10) play` -
           the confirm latch is raised BEFORE the test, so 9..1 tick and 0
           does not. */
        if (!go && secs > 0 && secs < 10 && secs != last_tick_secs) {
            if (snd_tick) {
                ezSoundStop(snd_tick);
                ezSoundPlay(snd_tick, 0);
            }
            last_tick_secs = secs;
        }
        if (go && fade_gone(&fd, frames)) {
            /* State 3: the plate hold, on the black state 2 faded to. */
            if (!run_mode_hold(root, cur, auto_go ? 150 : -1, shot))
                return 0;
            break;
        }
        /* The countdown confirms for you - m44b750 sets f95fc and the
           screen decides on whatever f18 is holding, with the DECIDE voice
           (`sndDecide->s4(0)` right after setModeName). */
        if (!go && (secs == 0 || (auto_go && frames >= 30))) {
            go = 1;
            if (snd_decide)
                ezSoundPlay(snd_decide, 0);
            /* State 2 of update2 @0x44c860 stops the BGM on its first
             * tick - the fade toward the confirmed state starts in
             * silence but for the DECIDE voice (the owner, 2026-09-03). */
            if (bgm)
                ezSoundStop(bgm);
            fade_leave(&fd, frames);
        }

        /* One page eases in and ramps up; the rest are parked off-screen
           right with their channels at zero (the ctor's 512 / 0). */
        for (i = 0; i < 5; i++) {
            if (i == page) {
                ease[i] -= ease[i] * 0.16666667f;
                if (ease[i] <= 0.01f)
                    ease[i] = 0.01f;
                c0[i] += 0x14; if (c0[i] > 0xfe) c0[i] = 0xff;
                c1[i] += 0x14; if (c1[i] > 0x45) c1[i] = 0x46;
                c2[i] += 0x14; if (c2[i] > 0xe0) c2[i] = 0xe1;
            } else if (i == prev_page) {
                ease[i] *= 2.6f;
                if (ease[i] >= 512.0f) {
                    ease[i] = 512.0f;
                    prev_page = -1;
                }
                c0[i] -= 0x32; if (c0[i] < 0) c0[i] = 0;
                c1[i] -= 0x32; if (c1[i] < 0) c1[i] = 0;
                c2[i] -= 0x32; if (c2[i] < 0) c2[i] = 0;
            } else {
                ease[i] = 512.0f;
                c0[i] = c1[i] = c2[i] = 0;
            }
        }

        ezBeginFrame();
        fill_screen(0xff101018);
        /* The backdrop, and only the backdrop, takes the canvas. */
        ezPushAnchor(g_bg_anchor);
        if (bg)
            ez2_bga_video_draw(bg, frames / 60.0);
        if (scanline && ez2_bga_clip_frames(scanline) > 0)
            ez2_bga_clip_draw(scanline,
                              frames % ez2_bga_clip_frames(scanline));
        ezPopAnchor();
        if (bgGrad) {
            ezSetBlend(9, 6);
            draw_texture(bgGrad, 0.0f, 100.0f, 0.0f, 0.0f, 0x96969696);
            ezSetBlend(5, 6);
        }
        if (layout && ez2_bga_clip_frames(layout) > 0)
            ez2_bga_clip_draw(layout, frames % ez2_bga_clip_frames(layout));

        /* THE PAGE'S PLATES, all of them, on the page's own slide. The
         * selected one takes the ramp's full triple and the rest take its
         * first channel in all four - update @0x4491b0 builds the word as
         * `c = r; c = c<<8|g; c = c<<8|b; c = c<<8|r` for the selection and
         * `r` four times for everything else, so the pick reads as a tint
         * against white rather than as a highlight. Additive, as there. */
        if (glow[page] && ez2_bga_clip_frames(glow[page]) > 0) {
            int gn = ez2_bga_clip_frames(glow[page]);

            if (glow_frame >= gn)
                glow_frame = (gn > 0x1e) ? 0x1e : 0;
            ez2_bga_clip_draw(glow[page], glow_frame);
            glow_frame++;
        }
        ezSetBlend(2, 2);
        if (prev_page >= 0 && prev_page != page) {
            for (i = 0; i < kPages[prev_page].count; i++) {
                unsigned int col = ((unsigned int)c0[prev_page] << 24) |
                                   ((unsigned int)c0[prev_page] << 16) |
                                   ((unsigned int)c0[prev_page] <<  8) |
                                    (unsigned int)c0[prev_page];

                if (plate[prev_page][i] == 0 ||
                    (g_p2_join && kPages[prev_page].mode[i] == 10))
                    continue;
                draw_texture(plate[prev_page][i],
                             kPages[prev_page].x[i] - ease[prev_page],
                             kPages[prev_page].y[i], 0.0f, 0.0f, col);
            }
        }
        for (i = 0; i < kPages[page].count; i++) {
            unsigned int col;

            if (plate[page][i] == 0)
                continue;
            /* CATCH'S PLATE DOES NOT DRAW FOR TWO PLAYERS. update
             * @0x4491b0's casual arm: with f18 == 11 and countListA() == 2
             * only the ScratchMix plate is blitted, carrying the full
             * highlight - Catch is 1P-only and is simply absent, not
             * greyed. (The f18 == 10 arm draws both, and a duo session
             * cannot reach f18 == 10 at all now.) */
            if (g_p2_join && kPages[page].mode[i] == 10)
                continue;
            if (kPages[page].mode[i] == cur)
                col = ((unsigned int)c0[page] << 24) |
                      ((unsigned int)c1[page] << 16) |
                      ((unsigned int)c2[page] <<  8) |
                       (unsigned int)c0[page];
            else
                col = ((unsigned int)c0[page] << 24) |
                      ((unsigned int)c0[page] << 16) |
                      ((unsigned int)c0[page] <<  8) |
                       (unsigned int)c0[page];
            draw_texture(plate[page][i], ease[page] + kPages[page].x[i],
                         kPages[page].y[i], 0.0f, 0.0f, col);
        }
        /* The special page's category header, where update @0x4491b0
         * draws it (../../src/modeselectupdate.cpp:52): the _m mask first
         * under DESTCOLOR / INVSRCALPHA, white - it darkens the backdrop
         * to the text's shape - then the plate additive at 0x66. The port
         * drew the plate alone, so the header sat on the raw backdrop. */
        if (page == 4 && cateSpecial) {
            if (cateSpecialM) {
                ezSetBlend(9, 6);
                draw_texture(cateSpecialM, 471.0f, 403.0f, 0.0f, 0.0f,
                             0xffffffff);
                ezSetBlend(2, 2);
            }
            draw_texture(cateSpecial, 471.0f, 403.0f, 0.0f, 0.0f, 0x66666666);
        }
        /* The countdown, top right - update's own coordinates and size. */
        if (timeFont[secs / 10 % 10])
            draw_texture(timeFont[secs / 10 % 10], 568.0f, 20.0f, 32.0f,
                         32.0f, 0xffffffff);
        if (timeFont[secs % 10])
            draw_texture(timeFont[secs % 10], 590.0f, 20.0f, 32.0f, 32.0f,
                         0xffffffff);
        ezSetBlend(5, 6);

        /* The press-start prompt is gated on the mode - modes 0..6 only,
           which is where the original tests `f18 >= 0 && f18 <= 6`. */
        /* `countListA() == 1` on the prompt's arm: it is the invitation to
           the OTHER side, so it goes once both are in. */
        if (!g_p2_join && cur <= 6) {
            ez2_bga_clip *pr = ez2_credit_enough(&g_credit) ? prompt
                                                             : prompt_coin;

            if (pr && ez2_bga_clip_frames(pr) > 0)
                ez2_bga_clip_draw(pr, frames % ez2_bga_clip_frames(pr));
        }
        if (seated && ez2_bga_clip_frames(seated) > 0)
            ez2_bga_clip_draw(seated, frames % ez2_bga_clip_frames(seated));
        if (g_p2_join && seated2 && ez2_bga_clip_frames(seated2) > 0)
            ez2_bga_clip_draw(seated2, frames % ez2_bga_clip_frames(seated2));

        /* The port's key hint used to live here. It sits exactly where
           1Player.str puts PLAYER 1, and now that the screen draws its own
           prompt art the hint is the thing that does not belong. The keys
           are in README.md and in ez2port.sh's header. */
        credit_plate_draw(root);
        draw_fade(fade_level(&fd, frames));
        ezEndFrame();
        if (frames == 25)
            take_shot(shot);
        ezPresent();
        frames++;

        nev = menu_events(ev, 32, TT_MODE_SELECT);
        credit_pump(ev, nev);
        for (k = 0; k < nev; k++) {
            if (!ev[k].down || go)
                continue;
            /* The code pad rides every key press: KEY1..KEY7 feed the
             * stream as cab codes 6..12 (m44c690's matcher, transcribed -
             * any prefix keeps the stream, a full match at the terminator
             * fires once, no prefix restarts from this key alone). */
            /* clearCommand @0x44c7f0 walks g_modeSelectKeys = {10..14,
             * 18..22, 6..9}: the white keys feed the stream too, and since
             * the pads hold only effector codes a white key breaks it
             * (SCREEN-AUDIT.md 2.14). */
            if ((ev[k].channel >= EZ_IN_EFFECT1 &&
                 ev[k].channel <= EZ_IN_EFFECT4) ||
                (ev[k].channel >= EZ_IN_KEY1 && ev[k].channel <= EZ_IN_KEY5) ||
                (ev[k].channel >= EZ_IN_P2_KEY1 &&
                 ev[k].channel <= EZ_IN_P2_KEY5)) {
                int code = ev[k].channel <= EZ_IN_KEY5
                               ? 10 + (ev[k].channel - EZ_IN_KEY1)
                           : ev[k].channel >= EZ_IN_P2_KEY1
                               ? 18 + (ev[k].channel - EZ_IN_P2_KEY1)
                               : 6 + (ev[k].channel - EZ_IN_EFFECT1);
                int keep = 0, ci2, m;

                if (cmdlen < 20)
                    cmdbuf[cmdlen++] = code;
                for (ci2 = 0; ci2 < 2; ci2++) {
                    int pre = 1;

                    for (m = 0; m < cmdlen; m++)
                        if (codes[ci2][m] != cmdbuf[m]) {
                            pre = 0;
                            break;
                        }
                    if (pre) {
                        keep = 1;
                        if (codes[ci2][cmdlen] == -1 && !cmddone[ci2]) {
                            cmddone[ci2] = 1;
                            if (snd_hidden) {
                                ezSoundStop(snd_hidden);
                                ezSoundPlay(snd_hidden, 0);
                            }
                            if (ci2 == 0)
                                ez2_ranking_set_alt(1);
                        }
                    }
                }
                if (!keep) {
                    cmdbuf[0] = code;
                    cmdlen = 1;
                }
            }
            /* Which graph is live follows countListA() every frame, the
             * way the original re-tests it in each arm - a START join
             * mid-screen switches it, and the page reset that join does
             * lands the cursor back on a legal mode. */
            if (g_p2_join) {
                pgSeed = kPageSeed2; pgLo = kPageLo2; pgHi = kPageHi2;
                npages = 4;
            } else {
                pgSeed = kPageSeed; pgLo = kPageLo; pgHi = kPageHi;
                npages = 5;
            }
            if (page >= npages)
                page = 0;
            switch (ev[k].channel) {
            case EZ_IN_EFFECT1:
                /* THE PAGE CYCLE IS FX1. update2 @0x44c860 spells the chord
                   `getState(6) == 2` with neither join key (4, 1P start, and
                   5, 2P start) down or held - cab input 6, which
                   src/effectorinput.cpp names as the first effector button.
                   The port had it on the pedal, which is not a thing the
                   cabinet's mode select reads at all. */
                /* `getState(4) != 2/3 && getState(5) != 2/3`: the chord is
                 * refused while either START is down (2.15). */
                if (ezInputDown(EZ_IN_START) || ezInputDown(EZ_IN_P2_START))
                    break;
                prev_page = page;
                glow_frame = 0;
                page = (page + 1) % npages;
                cur = pgSeed[page];
                if (snd_tap) {
                    ezSoundStop(snd_tap);
                    ezSoundPlay(snd_tap, 0);
                }
                break;
            /* THE WHEEL CLAMPS; IT DOES NOT WRAP. Every arm of update2
             * @0x44c860's per-page walk is a bounded step written twice -
             * `if (f18 < hi) f18 += 1; if (f18 >= hi) f18 = hi;` going up
             * and the mirror going down - in the held-repeat block and in
             * all four edge blocks alike. The port wrapped, so scrolling
             * up off StreetMix rolled round to 5KeyMix, which the cabinet
             * will not do. */
            case EZ_IN_SCRATCH_UP:
                if (cur < pgHi[page]) {
                    cur++;
                    if (cur > pgHi[page])
                        cur = pgHi[page];
                }
                if (snd_move) {
                    ezSoundStop(snd_move);
                    ezSoundPlay(snd_move, 0);
                }
                break;
            case EZ_IN_SCRATCH_DOWN:
                if (cur > pgLo[page])
                    cur--;
                if (cur < pgLo[page])
                    cur = pgLo[page];
                if (snd_move) {
                    ezSoundStop(snd_move);
                    ezSoundPlay(snd_move, 0);
                }
                break;
            /* THE WHITE KEYS CONFIRM, not START. update2 @0x44c860:
             * `getState(0xa) || getState(0xc) || getState(0xe)` sounds
             * sndDecide and sets f95e4 = 2, which is the decide. B1/B3/B5,
             * the same three that run the song select's flow. */
            case EZ_IN_KEY1: case EZ_IN_KEY3: case EZ_IN_KEY5:
                go = 1;
                if (snd_decide)
                    ezSoundPlay(snd_decide, 0);
                if (bgm)                 /* state 2's first tick, as above */
                    ezSoundStop(bgm);
                fade_leave(&fd, frames);
                break;
            /* AND START IS THE JOIN - OF A FREE SIDE, ON A CREDIT. update2
             * @0x44c860's join block honours a START only when that side is
             * free (`getListAF8() == 1 && countListA() == 1`, or nobody
             * seated) and m44b290 @0x44b290 seats it only if consume()
             * @0x418890 says yes; only then `f9628 = 0; f18 = 0`. P1 is
             * seated here, so P1's START does nothing, and P2's joins once
             * and resets the wheel. The port used to reset the wheel on
             * every START of either side (SCREEN-AUDIT.md 2.6). The join
             * plays no sound itself; the wheel's own blip fires from the
             * cursor change. */
            case EZ_IN_P2_START:
                if (g_p2_join || !ez2_credit_consume(&g_credit))
                    break;
                g_p2_join = 1;
                prev_page = page;
                glow_frame = 0;
                page = 0;
                cur = kPageSeed[0];   /* page 0 seeds 0 on both graphs */
                if (snd_move) {
                    ezSoundStop(snd_move);
                    ezSoundPlay(snd_move, 0);
                }
                break;
            case EZ_IN_START:
                break;
            default:
                break;
            }
        }
        frame_pace();
    }
    if (bgm) {
        ezSoundStop(bgm);
        ezSoundFree(bgm);
    }
    if (snd_hidden) { ezSoundStop(snd_hidden); ezSoundFree(snd_hidden); }
    if (snd_move)   { ezSoundStop(snd_move);   ezSoundFree(snd_move); }
    if (snd_tap)    { ezSoundStop(snd_tap);    ezSoundFree(snd_tap); }
    if (snd_decide) { ezSoundStop(snd_decide); ezSoundFree(snd_decide); }
    if (snd_tick)   { ezSoundStop(snd_tick);   ezSoundFree(snd_tick); }

    ez2_bga_video_free(bg);
    ez2_bga_clip_free(scanline);
    ez2_bga_clip_free(layout);
    ez2_bga_clip_free(prompt);
    ez2_bga_clip_free(prompt_coin);
    for (i = 0; i < 5; i++)
        ez2_bga_clip_free(glow[i]);
    ez2_bga_clip_free(seated);
    ez2_bga_clip_free(seated2);
    if (bgGrad) ezTextureFree(bgGrad);
    if (cateSpecial) ezTextureFree(cateSpecial);
    if (cateSpecialM) ezTextureFree(cateSpecialM);
    for (i = 0; i < 10; i++)
        if (timeFont[i]) ezTextureFree(timeFont[i]);
    for (i = 0; i < 5; i++)
        for (j = 0; j < 4; j++)
            if (plate[i][j]) ezTextureFree(plate[i][j]);
    if (go)
        snprintf(mode_out, mode_n, "%s", ez2_mode_name((ez2_mode)cur));
    return go && ezPlatformPump();
}

/* THE GAME OVER: the gameover directory's own clip and sound, played as-is. */
/* Obj40C180::anyPlayHeld @0x4188c0: a press on any of the two banks' play
 * controls (cabinet slots 0x0a..0x19: keys, scratch, pedal, both sides) or
 * slot 0. Not the STARTs, not the effectors. */
static int any_play_key(const EzInputEvent *ev)
{
    int ch = ev->channel;

    if (!ev->down)
        return 0;
    return (ch >= EZ_IN_KEY1 && ch <= EZ_IN_PEDAL) ||
           (ch >= EZ_IN_P2_KEY1 && ch <= EZ_IN_P2_PEDAL);
}

/* THE TOTAL RESULT - the radio runners' SECOND runResult after the fourth
 * stage (`if (countListA() != 2 && g_elemCount >= 3) { g_1b2e7c4 = 1;
 * runResult(); }`, moderunner.cpp:1114-1119), which Screen48D380::s5
 * @0x450620 turns into a TotalResultDirector. Ctor @0x454990, update2
 * @0x454800, update @0x4546e0 (SCREEN-AUDIT.md 6.9, 13). The radio arm:
 *   bg\TRCourse_bg.spv behind BG_R.str (looped) and result_grad at
 *   (-5,-1) 645 wide, blend (9,6); totalresult_R.str with the mode icon in
 *   cell 7; TotalR_csName_R.str with the channel tag (Channel_Tag\<fam>\
 *   <channel>) in cell 1 and the course level (LvFont\lv%02d) in cell 2,
 *   looping from frame 0x33; totalresult_scR.str carrying the readouts -
 *   per-stage rate x10 in cells 9, 0xd, 0x11, 0x3b (small font), the
 *   stage scores in 0x15, 0x1c, 0x23 and 0x3f (the last reads stage 3's
 *   score again - as the ctor has it), the course rate x10 in 0x2a and the
 *   total in 0x2e (big font), the last stage's max combo clamped 9999 in
 *   0x47, the rank art in 0x38 and the per-stage art in 0x35..0x37, 0x46;
 *   TotalR_SongName_R.str with the four trimmed song names in cells 1..4
 *   and their discs in 5..8; TotalR_Allcombo_R.str looping from 0x5a with
 *   AllCombo_not(_m) in cells 3i+1..3i+3 for every stage that was not a
 *   full combo. The four R clips sit at (-18, 0). The course rate is the
 *   four rates x 0.025, graded on the eleven-step 55..100 ladder;
 *   TotalResult_bgm loops from the ctor; the screen fades in ten a tick,
 *   holds for 0x438 = 1080 ticks or any play/START key (m4191c0), then
 *   decide.wav and a fade out ten a tick to a floor of one. The rank and
 *   stage art tables (@0x4ae318..) are placeholder .rdata in the decomp;
 *   the folder names them rank_<grade> and srank_f_<grade> (the failed set
 *   - the cleared per-stage art's names are not recoverable from the
 *   placeholder, so a cleared stage keeps the clip's own cell). */
typedef struct {
    long  score;
    int   rate10;                   /* g_1b2ebf8: rate x 10 */
    int   max_combo;
    int   failed;                   /* g_1b2efc0 */
    int   allcombo;                 /* g_1b2f070 */
    int   grade;                    /* the stage's rank index */
    char  stem[EZ2_STAGE_NAME];
} StageRec;

static void tres_trim(char *out, size_t n, const char *name)
{
    /* m4544f0 @0x4544f0: a `-xx`, `-xxx` or `-xxxx` variant suffix is cut. */
    size_t len;

    snprintf(out, n, "%s", name);
    len = strlen(out);
    if (len >= 3 && out[len - 3] == '-')      out[len - 3] = 0;
    else if (len >= 4 && out[len - 4] == '-') out[len - 4] = 0;
    else if (len >= 5 && out[len - 5] == '-') out[len - 5] = 0;
}

static void tres_number(ez2_bga_clip *clip, const char *root, int cell,
                        long value, int width, const char *family)
{
    char digits[32], rel[160], full[2048];
    int len, i, c;

    if (!clip)
        return;
    snprintf(digits, sizeof digits, "%0*ld", width, value);
    len = (int)strlen(digits);
    for (i = len - 1, c = cell; i >= 0; i--, c++) {
        snprintf(rel, sizeof rel, "system\\TotalResult\\font\\%s%c.abm",
                 family, digits[i]);
        if (ez2_vfs_resolve(root, rel, full, sizeof full))
            ez2_bga_clip_set_texture(clip, c, 0, full);
    }
}

static int run_total_result(const char *root, const char *mode_name,
                            const char *channel, int channel_level,
                            const StageRec *st, int n, long total,
                            int frame_limit, const char *shot)
{
    g_screen = "totalresult"; trace_screen();
    static const char *const kGrade[11] = {
        "f", "e", "d", "c", "b", "a", "s", "s1", "s2", "s3", "s4"
    };
    const char *fam = radio_family(ez2_mode_from_name(mode_name));
    char pp[2048], rel[300];
    ez2_bga_video *bgvid = 0;
    ez2_bga_clip *bg = 0, *main_clip = 0, *csname = 0, *sc = 0, *songs = 0,
                 *allc = 0;
    EzTexture *grad = 0;
    EzSound *bgm = 0, *decide = 0;
    int frames = 0, phase = 0, level = 0, hold = 0, i, sum = 0, grade;
    float pct;

    if (!fam)
        return 1;
    if (ez2_vfs_resolve(root, "system\\TotalResult\\BG\\TRCourse_bg.spv", pp, sizeof pp))
        bgvid = ez2_bga_video_open(pp);
    if (ez2_vfs_resolve(root, "system\\TotalResult\\BG_R.str", pp, sizeof pp))
        bg = ez2_bga_clip_open(pp);
    if (ez2_vfs_resolve(root, "system\\TotalResult\\totalresult_R.str", pp, sizeof pp))
        main_clip = ez2_bga_clip_open(pp);
    if (ez2_vfs_resolve(root, "system\\TotalResult\\TotalR_csName_R.str", pp, sizeof pp))
        csname = ez2_bga_clip_open(pp);
    if (ez2_vfs_resolve(root, "system\\TotalResult\\totalresult_scR.str", pp, sizeof pp))
        sc = ez2_bga_clip_open(pp);
    if (ez2_vfs_resolve(root, "system\\TotalResult\\TotalR_SongName_R.str", pp, sizeof pp))
        songs = ez2_bga_clip_open(pp);
    if (ez2_vfs_resolve(root, "system\\TotalResult\\TotalR_Allcombo_R.str", pp, sizeof pp))
        allc = ez2_bga_clip_open(pp);
    if (!main_clip && !sc) {
        puts("(total result: clips missing - skipped)");
        ez2_bga_video_free(bgvid);
        ez2_bga_clip_free(bg);
        ez2_bga_clip_free(csname);
        ez2_bga_clip_free(songs);
        ez2_bga_clip_free(allc);
        return 1;
    }
    grad = ezTextureLoad("system\\result\\result_grad.bmp");

    snprintf(rel, sizeof rel, "System\\result\\ModeIcon\\Icon_%s.bmp", mode_name);
    if (main_clip) ez2_bga_clip_set_texture(main_clip, 7, 0, rel);
    if (csname) {
        snprintf(rel, sizeof rel, "System\\Channel_Tag\\%s\\%s.bmp", fam, channel);
        ez2_bga_clip_set_texture(csname, 1, 0, rel);
        snprintf(rel, sizeof rel, "System\\TotalResult\\LvFont\\lv%02d.bmp",
                 channel_level >= 0 && channel_level < 48 ? channel_level : 0);
        ez2_bga_clip_set_texture(csname, 2, 0, rel);
    }
    for (i = 0; i < n && i < 4; i++)
        sum += st[i].rate10;
    pct = (float)sum * 0.025f;
    grade = pct >= 100.0f ? 10 : pct >= 95.0f ? 9 : pct >= 90.0f ? 8
          : pct >= 85.0f ? 7 : pct >= 80.0f ? 6 : pct >= 75.0f ? 5
          : pct >= 70.0f ? 4 : pct >= 65.0f ? 3 : pct >= 60.0f ? 2
          : pct >= 55.0f ? 1 : 0;
    if (sc) {
        static const int kRateCell[4]  = { 9, 0xd, 0x11, 0x3b };
        static const int kScoreCell[3] = { 0x15, 0x1c, 0x23 };
        static const int kArtCell[4]   = { 0x35, 0x36, 0x37, 0x46 };

        for (i = 0; i < n && i < 4; i++)
            tres_number(sc, root, kRateCell[i], st[i].rate10, 4, "SmlFnt_");
        for (i = 0; i < n && i < 3; i++)
            tres_number(sc, root, kScoreCell[i], st[i].score, 7, "SmlFnt_");
        if (n >= 3)
            tres_number(sc, root, 0x3f, st[2].score, 7, "SmlFnt_");
        tres_number(sc, root, 0x2a, (long)(pct * 10.0f), 4, "BigFnt_");
        tres_number(sc, root, 0x2e, total, 7, "BigFnt_");
        if (n > 0) {
            long mc = st[n - 1].max_combo;

            tres_number(sc, root, 0x47, mc >= 9999 ? 9999 : mc, 4, "SmlFnt_");
        }
        snprintf(rel, sizeof rel, "system\\TotalResult\\rank_%s.bmp", kGrade[grade]);
        ez2_bga_clip_set_texture(sc, 0x38, 0, rel);
        for (i = 0; i < n && i < 4; i++)
            if (st[i].failed) {
                int g = st[i].grade >= 0 && st[i].grade < 11 ? st[i].grade : 0;

                snprintf(rel, sizeof rel, "system\\TotalResult\\srank_f_%s.bmp",
                         kGrade[g]);
                ez2_bga_clip_set_texture(sc, kArtCell[i], 0, rel);
            }
    }
    if (songs) {
        for (i = 0; i < n && i < 4; i++) {
            char trimmed[EZ2_STAGE_NAME];

            tres_trim(trimmed, sizeof trimmed, st[i].stem);
            snprintf(rel, sizeof rel, "system\\SongName\\%s.bmp", trimmed);
            ez2_bga_clip_set_texture(songs, 1 + i, 0, rel);
            snprintf(rel, sizeof rel, "system\\disc\\%s.bmp", trimmed);
            ez2_bga_clip_set_texture(songs, 5 + i, 0, rel);
        }
    }
    if (allc) {
        for (i = 0; i < n && i < 4; i++)
            if (!st[i].allcombo) {
                ez2_bga_clip_set_texture(allc, 3 * i + 1, 0,
                    "System\\TotalResult\\AllCombo_not_m.bmp");
                ez2_bga_clip_set_texture(allc, 3 * i + 2, 0,
                    "System\\TotalResult\\AllCombo_not.bmp");
                ez2_bga_clip_set_texture(allc, 3 * i + 3, 0,
                    "System\\TotalResult\\AllCombo_not.bmp");
            }
    }
    if (ez2_vfs_resolve(root, "system\\TotalResult\\TotalResult_bgm.ssf", pp, sizeof pp))
        bgm = ezSoundLoad(pp);
    if (ez2_vfs_resolve(root, "system\\modeselect\\decide.ssf", pp, sizeof pp))
        decide = ezSoundLoad(pp);
    if (bgm)
        ezSoundPlay(bgm, 1);

    while (ezPlatformPump()) {
        EzInputEvent ev[32];
        int nev, k, key = 0;

        if (frame_limit >= 0 && frames >= frame_limit)
            break;
        ezBeginFrame();
        fill_screen(0xff000000);
        ezPushAnchor(g_bg_anchor);
        if (bgvid)
            ez2_bga_video_draw(bgvid, frames / 60.0);
        ezPopAnchor();
        if (grad) {
            int gw = 0, gh = 0;

            ezTextureSize(grad, &gw, &gh);
            ezSetCombiner(0);
            ezSetBlend(9, 6);
            draw_texture(grad, -5.0f, -1.0f, 645.0f, (float)gh, 0xffffffff);
            ezSetBlend(5, 6);
        }
        if (bg && ez2_bga_clip_frames(bg) > 0)
            ez2_bga_clip_draw(bg, frames % ez2_bga_clip_frames(bg));
        if (main_clip && ez2_bga_clip_frames(main_clip) > 0) {
            int m = ez2_bga_clip_frames(main_clip);
            ez2_bga_clip_draw(main_clip, frames < m ? frames : m - 1);
        }
        if (sc && ez2_bga_clip_frames(sc) > 0) {
            int m = ez2_bga_clip_frames(sc);
            ez2_bga_clip_draw_at(sc, frames < m ? frames : m - 1, -18.0f, 0.0f);
        }
        if (songs && ez2_bga_clip_frames(songs) > 0) {
            int m = ez2_bga_clip_frames(songs);
            ez2_bga_clip_draw_at(songs, frames < m ? frames : m - 1, -18.0f, 0.0f);
        }
        if (csname && ez2_bga_clip_frames(csname) > 0) {
            int m = ez2_bga_clip_frames(csname), fr = frames;

            if (fr >= m)
                fr = (m > 0x33) ? 0x33 + (fr - m) % (m - 0x33) : m - 1;
            ez2_bga_clip_draw_at(csname, fr, -18.0f, 0.0f);
        }
        if (allc && ez2_bga_clip_frames(allc) > 0) {
            int m = ez2_bga_clip_frames(allc), fr = frames;

            if (fr >= m)
                fr = (m > 0x5a) ? 0x5a + (fr - m) % (m - 0x5a) : m - 1;
            ez2_bga_clip_draw_at(allc, fr, -18.0f, 0.0f);
        }
        draw_fade(level);
        ezEndFrame();
        if (frame_limit > 0 && frames == frame_limit - 1)
            take_shot(shot);
        ezPresent();
        frames++;

        nev = menu_events(ev, 32, TT_NONE);
        for (k = 0; k < nev; k++)
            if (any_play_key(&ev[k]) ||
                (ev[k].down && (ev[k].channel == EZ_IN_START ||
                                ev[k].channel == EZ_IN_P2_START)))
                key = 1;
        if (phase == 0) {
            level += 10;
            if (level > 0xfe) {
                level = 0xff;
                phase = 1;
            }
        } else if (phase == 1) {
            hold++;
            if (key || hold >= 0x438) {
                phase = 3;
                if (decide)
                    ezSoundPlay(decide, 0);
            }
        } else {
            level -= 10;
            if (level < 1) {
                take_shot(shot);
                break;
            }
        }
        frame_pace();
    }
    if (bgm) { ezSoundStop(bgm); ezSoundFree(bgm); }
    if (decide) ezSoundFree(decide);
    if (grad) ezTextureFree(grad);
    ez2_bga_video_free(bgvid);
    ez2_bga_clip_free(bg);
    ez2_bga_clip_free(main_clip);
    ez2_bga_clip_free(csname);
    ez2_bga_clip_free(sc);
    ez2_bga_clip_free(songs);
    ez2_bga_clip_free(allc);
    return ezPlatformPump();
}

/* THE GAME OVER SCREEN - GameOverDirector @0x44da30 / update @0x44d9c0 /
 * update2 @0x44db70 / m44d9d0 @0x44d9d0 (SCREEN-AUDIT.md 6.10):
 *   - System\Gameover\gameover.str attached loop = 0, ticked once per frame
 *     and then HELD on its last frame; EZ2Catch's own c_gameover.str and
 *     CV2's cv2mix\Gameover\gameover.str in their modes;
 *   - gameover.wav looped;
 *   - from tick 61 any play key leaves at once (`q00(0)`);
 *   - at tick 200 a ScrFader(2, 7): the frame fades out seven a tick from
 *     255, and its completion is the hand-over (`q00(2)`) - about 237 ticks
 *     in all. The port used to end at the clip's end with no hold and no
 *     fade, on START only. */
static int run_game_over(const char *root, const char *mode_name,
                         int frame_limit, const char *shot)
{
    g_screen = "gameover"; trace_screen();
    char path[2048], snd[2048];
    ez2_bga_clip *clip = 0;
    EzSound *sample = 0;
    ez2_mode m = ez2_mode_from_name(mode_name);
    const char *str_ref = m == EZ2_MODE_CATCH
                              ? "System\\EZ2Catch\\Gameover\\c_gameover.str"
                          : m == EZ2_MODE_CV2
                              ? "System\\cv2mix\\Gameover\\gameover.str"
                              : "System\\Gameover\\gameover.str";
    int frames = 0, total, level = 255, fading = 0;

    if (ez2_vfs_resolve(root, str_ref, path, sizeof path))
        clip = ez2_bga_clip_open(path);
    if (!clip) {
        puts("(game over screen: clip missing - skipped)");
        return 1;
    }
    total = ez2_bga_clip_frames(clip);
    if (ez2_vfs_resolve(root, m == EZ2_MODE_CV2
                                  ? "system\\cv2mix\\gameover\\gameover.ssf"
                                  : "system\\gameover\\gameover.ssf",
                        snd, sizeof snd))
        sample = ezSoundLoad(snd);
    if (sample)
        ezSoundPlay(sample, 1);

    while (ezPlatformPump()) {
        EzInputEvent ev[32];
        int nev, i, leave = 0;

        if (frame_limit >= 0 && frames >= frame_limit)
            break;
        ezBeginFrame();
        fill_screen(0xff000000);
        ez2_bga_clip_draw(clip, (total > 0 && frames >= total) ? total - 1
                                                                : frames);
        draw_fade(level);
        ezEndFrame();
        if (frame_limit > 0 && frames == frame_limit - 1)
            take_shot(shot);
        ezPresent();
        frames++;                       /* m_14 += 1 */

        nev = menu_events(ev, 32, TT_NONE);
        if (frames > 0x3c)
            for (i = 0; i < nev; i++)
                if (any_play_key(&ev[i]))
                    leave = 1;
        if (frames == 0xc8)
            fading = 1;
        if (fading) {
            level -= 7;
            if (level <= 0)
                leave = 1;
        }
        if (leave) {
            take_shot(shot);            /* the screen's last frame */
            break;
        }
        frame_pace();
    }
    if (sample) {
        ezSoundStop(sample);
        ezSoundFree(sample);
    }
    ez2_bga_clip_free(clip);
    return ezPlatformPump();
}

/* THE ENDING - runEnding @0x415db0 at every runner's tail, EndingDirector
 * @0x455df0 / update2 @0x455ce0 / update @0x455c30 (SCREEN-AUDIT.md 6.11):
 * a black frame; phase 1 ticks System\Ending\Ending.str until it is done
 * or a play key is pressed, and at least 0x78 = 120 ticks; phase 2 the
 * same with gameover.str from the SAME folder and 0x32 = 50 ticks; phase 3
 * fades the last picture out ten a tick and hands over below zero.
 * ending.wav loops under all of it. CV2 reads System\cv2mix\ending. The
 * runner also blanks the credited players' initials and score, which the
 * port keeps nowhere. The ctor ends itself under g_testModeFlag (test mode
 * was left this credit) - not modelled. The port used to play the song
 * select's entry clip, Mode_Outro.str, here. */
static int run_ending(const char *root, const char *mode_name,
                      int frame_limit, const char *shot)
{
    g_screen = "ending"; trace_screen();
    char path[2048];
    ez2_bga_clip *first = 0, *second = 0;
    EzSound *sample = 0;
    const char *dir = ez2_mode_from_name(mode_name) == EZ2_MODE_CV2
                          ? "System\\cv2mix\\ending" : "System\\Ending";
    int frames = 0, phase = 1, age = 0, level = 255;

    snprintf(path, sizeof path, "%s\\Ending.str", dir);
    if (ez2_vfs_resolve(root, path, path, sizeof path))
        first = ez2_bga_clip_open(path);
    snprintf(path, sizeof path, "%s\\gameover.str", dir);
    if (ez2_vfs_resolve(root, path, path, sizeof path))
        second = ez2_bga_clip_open(path);
    if (!first && !second) {
        puts("(ending: clips missing - skipped)");
        return 1;
    }
    snprintf(path, sizeof path, "%s\\ending.ssf", dir);
    if (ez2_vfs_resolve(root, path, path, sizeof path))
        sample = ezSoundLoad(path);
    if (sample)
        ezSoundPlay(sample, 1);

    while (ezPlatformPump()) {
        EzInputEvent ev[32];
        ez2_bga_clip *cur = phase == 1 ? first : second;
        int n = cur ? ez2_bga_clip_frames(cur) : 0;
        int nev, i, pressed = 0, done;

        if (frame_limit >= 0 && frames >= frame_limit)
            break;
        ezBeginFrame();
        fill_screen(0xff000000);
        if (cur && n > 0 && (phase != 3 || level > 0))
            ez2_bga_clip_draw(cur, age < n ? age : n - 1);
        if (phase == 3)
            draw_fade(level > 0 ? level : 0);
        ezEndFrame();
        if (frame_limit > 0 && frames == frame_limit - 1)
            take_shot(shot);
        ezPresent();
        frames++;
        age++;                          /* f450 += 1 */

        nev = menu_events(ev, 32, TT_NONE);
        for (i = 0; i < nev; i++)
            if (any_play_key(&ev[i]))
                pressed = 1;
        done = !cur || n <= 0 || age >= n;
        if (phase == 1 && (pressed || done) && age > 0x78) {
            phase = 2;
            age = 0;
        } else if (phase == 2 && (pressed || done) && age > 0x32) {
            phase = 3;
        } else if (phase == 3) {
            level -= 10;
            if (level < 0)
                break;
        }
        frame_pace();
    }
    if (sample) {
        ezSoundStop(sample);
        ezSoundFree(sample);
    }
    ez2_bga_clip_free(first);
    ez2_bga_clip_free(second);
    return ezPlatformPump();
}

/* THE ATTRACT CYCLE'S OTHER HALF - Screen48D428 / WarningShortDirector
 * @0x469b00 / update @0x469a80 / update2 @0x469ac0: System\WarningShort\
 * Warning_Short.str once (240 frames), ended on its last frame, on cabinet
 * slot 0, or AT ONCE when a coin has landed (`have != 0`). runGame then
 * builds a fresh title (SCREEN-AUDIT.md 1.9). */
static int run_warning_short(const char *root, int frame_limit,
                             const char *shot)
{
    g_screen = "warningshort"; trace_screen();
    char path[2048];
    ez2_bga_clip *clip = 0;
    int frames = 0, total;

    if (ez2_vfs_resolve(root, "System\\WarningShort\\Warning_Short.str",
                        path, sizeof path))
        clip = ez2_bga_clip_open(path);
    if (!clip)
        return 1;
    total = ez2_bga_clip_frames(clip);
    while (ezPlatformPump()) {
        EzInputEvent ev[16];
        int nev;

        if ((frame_limit >= 0 && frames >= frame_limit) ||
            (total > 0 && frames >= total) || g_credit.have != 0)
            break;
        ezBeginFrame();
        fill_screen(0xff000000);
        ez2_bga_clip_draw(clip, frames);
        ezEndFrame();
        if (frame_limit > 0 && frames == frame_limit - 1)
            take_shot(shot);
        ezPresent();
        frames++;
        nev = menu_events(ev, 16, TT_NONE);
        credit_pump(ev, nev);
        frame_pace();
    }
    ez2_bga_clip_free(clip);
    return ezPlatformPump();
}

/* THE BOOT WARNING - Screen48D40C / WarningDirector @0x45c320, run ONCE per
 * process before the first title (EZ2AC::runGame @0x417e90, `m_f18`):
 * a black frame under System\main_loading.str (attached loop = 1, 600
 * frames = ten seconds), ended the frame the chart reports done (update
 * @0x45c240) or on cabinet slot 0 (update2 @0x45c2b0). System\warning.bmp
 * is loaded and never drawn by the matched update. SCREEN-AUDIT.md 1.1. */
static int run_warning(const char *root, int frame_limit, const char *shot)
{
    g_screen = "warning"; trace_screen();
    char path[2048];
    ez2_bga_clip *clip = 0;

    if (ez2_vfs_resolve(root, "System\\main_loading.str", path, sizeof path))
        clip = ez2_bga_clip_open(path);
    if (!clip) {
        puts("(warning screen: main_loading.str missing - skipped)");
        return 1;
    }
    {
        int rc = run_clip_screen(clip, 0, 0, 0, frame_limit, shot);

        ez2_bga_clip_free(clip);
        return rc;
    }
}

/* ---- one chart, start to finish ----------------------------------------- */

/* What the PREVIOUS chart left behind. The note arrays are a fixed-size arena
 * rather than an allocation, so a second chart needs only its counts reset -
 * but the sounds are real handles, and not freeing them is how a session loop
 * ends up playing the last song's keysounds over the next one. */
static void reset_chart_state(void)
{
    int i;

    /* THE CHANNELS GO FIRST. They borrow a loaded sound's PCM, so a voice
     * still bound to one must be torn down before the sound it points at. */
    for (i = 0; i < EZ2_MAX_LANES; i++)
        if (g_lane_voice[i]) {
            ezSoundFree(g_lane_voice[i]);
            g_lane_voice[i] = 0;
        }
    for (i = 0; i < EZ2_EZI_SLOTS; i++)
        if (g_samples[i]) {
            ezSoundFree(g_samples[i]);
            g_samples[i] = 0;
        }
    g_note_count  = 0;
    g_auto_count  = 0;
    g_scrollpt_count = 0;
    g_scrollpt_at    = 0;
    /* PER CHART. A session plays several, and a split left set from a duo
     * stage would be read by the next one with a stale lane map. */
    g_scroll_split   = 0;
    memset(g_lane_player, 0, sizeof g_lane_player);
    g_chart_mult     = 1.0f;
    ez2_tempo_free(&g_tempo);
}

/* 0 played it, 1 something was wrong, 77 ctest's skip. The platform and the
 * audio device belong to the CALLER - they outlive any one chart. */
static int play_chart(const PlayOpts *o, PlayResult *res)
{
    const char *exe = o->exe, *root = o->root, *chart_path = o->chart_path;
    const char *shot = o->shot, *player = o->player;
    const char *rank_key;
    int auto_play = o->auto_play, fast = o->fast, save = o->save;
    int frame_limit = o->frame_limit;

    /* THE LIVE SPEED - the effector row's own stepper (m45f640 @0x45f640:
     * +-25 with the -24-at-the-999-cap asymmetry, clamped 50..999 - the
     * arithmetic ez2_speed_step_percent already carries). EFFECT1/2 step it
     * mid-song and the scroll recomputes, which is what the cabinet's
     * panel does; the readout flashes for a moment. */
    int live_pct2 = -1;
    /* THE TWO SIDES' OPTIONS, RESOLVED ONCE, HERE.
     *
     * `o->opts[1]` arrives unset wherever 2P never chose, so it is resolved
     * against 1P's set before anything reads it: a side that opened no panel
     * comes out identical to 1P, `same` is 1, and every path below is the one
     * that ran before per-player options existed. That is the fidelity rule
     * ez2/playeropts.h states, and this is the single place it is applied -
     * nothing downstream may read `o->opts` directly. */
    ez2_player_opts po[EZ2_PLAYERS];
    int same;
    int live_pct;
    double vclock = 0.0;
    double now_tick = 0.0;                     /* the scroll's cursor */
    int    o_bga = 1;                          /* resolved from the ini */
    int    sample_count = 0;
    /* THE READY COUNT - see the block above the load below. */
    ez2_bga_clip *ready_clip = 0;
    EzSound      *ready_a = 0, *ready_b = 0;
    int           ready_frame = 0, ready_total = 0;
    double        ready_ms = 0.0, ready_at = -1.0;
    int           ready_cue[3];
    int           ready_fired[3];
    int           counting = 0;
    /* Last frame's instalments-owed per lane - a fall means the pump paid
     * one, which is when the held note's effect re-fires. */
    long   hold_owed[24];
    /* WHAT THE PORT ACTUALLY SAW. `held_peak` is the most lanes it ever had
     * down at once and `hold_broken` how many holds ended because their key
     * came up with instalments still owed. Reported so "more than two held
     * long notes give misses" can be told apart: if the peak never reaches
     * three while three keys are held, the presses never arrived and the
     * keyboard is ghosting (few boards do 3+ simultaneous keys in one matrix
     * region); if it does reach three and holds still break, it is here. */
    int    held_peak = 0;
    long   hold_broken = 0;
    /* THE INPUT PATH, MEASURED. `age` is how long a key edge sat between the
     * timestamp SDL gave it and the frame that processed it - the part of the
     * latency the port can see. It says whether reading evdev directly would
     * be worth the permission story: the frame-sampling term is gone now, so
     * what is left here is the compositor's queueing plus SDL's own poll. */
    unsigned long age_n = 0, age_sum = 0, age_max = 0;
    double miss_window_ms = 0.0;               /* the widest MISS window on the chart */
    char sibling[2048];
    unsigned char *chart_bytes = 0, *ini_text = 0, *ezi_text = 0;
    size_t n = 0;
    ez2_chart chart;
    ez2_song_ini ini;
    ez2_ezi index;
    ez2_chart_id id;
    ez2_gds gds;
    const char *gds_mode;
    int gds_ok = 0;
    ez2_score sc;
    /* Player 2's book on a shared field (ClubMix/SpaceMix): the lanes route
     * by their .gds key bank, each side judged on its own half. */
    ez2_score sc2;
    int duo = 0;
    int lane_player[EZ2_MAX_LANES];
    long total_p2 = 0;
    /* The battle meter - BattleMode::m41c060 @0x41c060's needle state
     * (f20/f24/f28/f2c) and m41bca0 @0x41bca0's winner banner, drawn only
     * in duo. */
    EzTexture *bt_needle = 0, *bt_win[3] = { 0, 0, 0 };
    float bm_target = 0.0f, bm_base = 0.0f, bm_step = 0.0f;
    int bm_phase = 0;
    /* The effector panel and its input state (update2 @0x41e620): START held
     * arms the speed section, and every action replays the pop-up. */
    FxPanel fx;
    /* ONE PER SIDE. This was a single flag fed by BOTH starts, and the dial
     * it armed was 1P's - so in a two-player credit, 2P holding their own
     * START and turning their own turntable changed 1P's note speed. The
     * gesture is the game's own (update2 @0x41e620: START arms the speed
     * section, START + turntable is the 0.01 dial); what was missing is that
     * it belongs to whoever pressed START. */
    int    start_held[EZ2_PLAYERS] = { 0, 0 };
    int lanes[EZ2_MAX_LANES], lane_count = 0, lane_down[EZ2_MAX_LANES];
    /* EZ2CATCH IS NOT A KEYS MODE. You do not press a lane; you move a
     * PADDLE across the field, and a lane the paddle covers catches whatever
     * falls down it. CatchMainGameDirector::m46d360 @0x46d360 is the whole
     * of it - the mover and the lane-open test both. */
    int   catch_mode = 0;
    /* SCRATCHMIX IS A FRET-AND-STRUM GAME - see the block at the judge. */
    int   scratch_mode = 0;
    double strum_until = -1.0;
    float paddle_x = 0.0f, paddle_half = 65.0f;
    int   paddle_open[EZ2_MAX_LANES];
    long total_notes = 0;
    const char *last_judge = 0;
    double last_judge_at = -1e9;
    int i, t, j, frames = 0, running = 1, use_wall = 0, quit = 0;
    ez2_bga *bga = 0;
    double last_now = 0.0;
    double start_ms = 0.0;             /* the stage clock's zero, fractional */
    int next_auto = 0;
    double end_ms = 0.0;
    double end_all_ms = 0.0;          /* the last record of ANY type */
    int end_all_type = 0;
    int end_ramp = 0;                 /* the end-of-round fade's tick count */
    /* THE GAUGE-OVER RAMP. An empty gauge does not stop the stage at once:
     * Panel::m429170 @0x429170 latches b118 when the filled-segment count
     * reaches zero and raises the gauge-over flag g_1b2eba4 once the stage
     * is past fifty ticks of g_1b5f19c (a stage-AGE counter - m420570
     * @0x420570 uses the same fifty as a start-up guard, so it is not a
     * grace period). update2 @0x4249e0 then ramps g_1b2e898 one a tick and
     * at 0x78 - 120 - fires the leave and clears the flag. The port let a
     * dead gauge play the chart out to its last note. */
    int dead_ticks = 0;               /* the stage's own age, in 60 Hz ticks */
    int dead_ramp = -1;               /* -1 until the gauge-over is raised */
    /* Effector6thStyle::update2 @0x41e620 plays System\GaugeOver\GaugeOver
     * .wav on the ramp's FIRST tick (`g_1b2e898 == 1`), and in RubyMix
     * alone update @0x41d920 draws GaugeOver.str over the field while the
     * flag is up (SCREEN-AUDIT.md 5.2). */
    EzSound *snd_gaugeover = 0;
    ez2_bga_clip *gaugeover_clip = 0;
    int gaugeover_frame = 0;
    /* THE STAGE'S TICK. Every counter above and below is an update2
     * @0x4249e0 step, and update2 runs once a frame at 60 Hz (Obj401780::run
     * @0x401930 paces 17/17/16 ms). This loop is deliberately unpaced (see
     * the READY note further down: ~770 iterations a second), so a counter
     * that steps "once per iteration" runs a dozen times too fast - the
     * gauge-over ramp's two seconds were a fifth of one, the effector pop-up
     * flashed past, the press beam snapped. GAMEPLAY-AUDIT.md converted the
     * READY count and the lamps to the clock and wrote the rule down;
     * SCREEN-AUDIT.md 5.1 found the six it left. `tick` is derived from the
     * stage clock `now` - zero through the READY hold, re-based when the
     * song starts, virtual under --fast - and `dticks` is how many ticks
     * this iteration crossed: 0 on most, 1 now and then, never more than a
     * second's worth after a stall. */
    int tick = 0, tick_prev = 0, dticks = 0;
    /* And ONE counter that runs from the director's construction, READY
     * hold included: the fade-in below is ordered by the ctor and steps
     * once a frame from the first frame, while `tick` is zero until the
     * song starts. Same time base as the READY count (60 Hz off the real
     * clock; one frame an iteration under --fast). */
    double entry_at = -1.0, entry_ms = 0.0;
    int entry_tick = 0;
    int stage_failed = 0;

    /* BEFORE ANYTHING READS AN OPTION. See the declaration above.
     *
     * ON A ONE-PLAYER CREDIT THERE IS NO SECOND SIDE TO RESOLVE. Player two's
     * set is taken to BE player one's, so `same` holds and not one of the
     * paths below can be reached - a stray `--p2-speed` on a solo run is not
     * a difference, because there is nobody it could differ from. */
    po[0] = o->opts[0];
    po[1] = (o->players >= 2) ? o->opts[1] : o->opts[0];
    ez2_player_opts_resolve(&po[1], &po[0]);
    same = ez2_player_opts_equal(&po[0], &po[1]);
    live_pct = (po[0].speed_index >= 0) ? ez2_speed_percent(po[0].speed_index)
                                        : 100;

    memset(res, 0, sizeof *res);
    memset(hold_owed, 0, sizeof hold_owed);
    memset(paddle_open, 0, sizeof paddle_open);
    g_catch_paddle = 0;
    res->place = -1;

    /* --- chart, rules and lanes --- */
    if (!load_keys(exe))
        return 1;
    chart_bytes = ez2_file_read_decrypted(chart_path, exe, EZ2_KEY_EZ, &n);
    if (!chart_bytes || ez2_chart_parse(chart_bytes, n, &chart) != EZ2_CHART_OK) {
        if (getenv("EZ2_SKIP_IF_ABSENT")) {
            fprintf(stdout, "SKIP: cannot read %s\n", chart_path);
            return 77;
        }
        fprintf(stderr, "ez2play: cannot read %s as a chart\n", chart_path);
        return 1;
    }
    ez2_chart_id_parse(chart_path, &id);
    /* An explicit --mode wins over the filename. It has to name the layout
     * actually played, so for a CV2 chart that is the SUB-mode. */
    if (o->mode_name && o->mode_name[0]) {
        ez2_mode m = ez2_mode_from_name(o->mode_name);

        snprintf(id.mode_name, sizeof id.mode_name, "%s", o->mode_name);
        if (m != EZ2_MODE_UNKNOWN)
            id.mode = m;
    }

    /* THE MODE'S .gds IS THE AUTHORITY ON LANE ORDER, and on which key drives
     * which lane (docs/gds-slots.md). ez2_mode_lanes has the right SET but
     * sorts it ascending, which puts the scratch mid-row. Falling back keeps
     * a rootless run playable. */
    /* A CV2 CHART'S LAYOUT IS NOT CV2MIX'S - there is no such descriptor. The
     * song table's `kind` byte names one of ten sub-modes (ez2/mode.h), and
     * that is where the lanes come from. */
    gds_mode = id.mode_name;
    if (id.mode == EZ2_MODE_CV2 && root && exe) {
        const char *sub = ez2_songdb_cv2_submode(root, exe, id.song);
        if (sub)
            gds_mode = sub;
    }
    if (root && ez2_gds_load_for_mode(root, gds_mode, &gds) == EZ2_GDS_OK)
        lane_count = ez2_gds_lanes(&gds, 0, lanes, EZ2_MAX_LANES);
    if (lane_count > 0)
        gds_ok = 1;
    else
        lane_count = ez2_mode_lanes(id.mode, lanes, EZ2_MAX_LANES);
    memset(lane_player, 0, sizeof lane_player);
    /* THE PADDLE'S HALF-WIDTH, m46d360's own ladder: 65 by default, 47 in
     * extreme mode, and the hidden/race arms the port does not expose. */
    catch_mode = (id.mode == EZ2_MODE_CATCH);
    scratch_mode = (id.mode == EZ2_MODE_SCRATCH);
    paddle_half = 65.0f;
    /* WHETHER TWO PEOPLE CAN PLAY THIS MODE AT ALL, and the port had the test
     * exactly inverted.
     *
     * It read "this mode's .gds uses keys 18..25, so its lanes can be split
     * between two players" and enabled a shared-field duo on precisely the
     * modes where that is wrong. A mode that uses PLAYER 2'S KEY BANK is a
     * WIDE ONE-PLAYER LAYOUT - one person spanning both halves of the
     * cabinet - and the shipped art says so without ambiguity:
     *
     *     mode          _1 fields   P2-bank keys
     *     ClubMix           0            6
     *     SpaceMix          0            8
     *     10RadioMix        0            6
     *     14RadioMix        0            8
     *     EZ2Catch         10            6
     *     StreetMix        46            0
     *     5KeyMix          44            0     (and 7Street, Ruby,
     *     ...                                   5Radio, Radio, Scratch)
     *
     * The four wide modes ship NO second player's field - `STYLE_<mode>N_1.pvi`
     * does not exist for them - while every mode two people can share ships
     * one for every style. Catch has the art but is one-player too.
     *
     * So the old test enabled "two players" on the five modes that cannot
     * have them, and disabled it on all seven that can. What it produced on
     * ClubMix was one player's own 10-key field cut down the middle and
     * scored as two people. */
    duo = 0;
    if (o->players >= 2 && gds_ok) {
        if (mode_is_one_player(&gds, lane_count)) {
            /* Asked for two on a wide layout. One person plays it; saying so
             * is better than quietly halving their field. */
            printf("  %s is a ONE-PLAYER mode (it uses both halves of the "
                   "cabinet) - playing it as one\n", id.mode_name);
        } else {
            /* TWO PLAYERS IS TWO FIELDS, AND THE PORT HAS ONE.
             *
             * Each player needs their own `STYLE_<mode>N_<player>.pvi` - the
             * game ships the pair for every mode two people can share - their
             * own scroll, their own score, and the same lanes fed from their
             * own key bank. The port loads one skin with `player` hard-coded
             * to 0 and keeps one set of note states, so a second player has
             * nowhere to play.
             *
             * It used to enter a shared-field "duo" here, which scored every
             * lane to 1P and then announced P1 WINS against 2P's nothing.
             * A missing feature that says so beats a game that pretends. */
            printf("  two players needs a second field (STYLE_%s1_1.pvi and "
                   "its own scroll and score), which the port does not draw "
                   "yet - playing as one\n", id.mode_name);
        }
    }
    if (duo) {
        /* The overlay's own art, System\BattleMode\ (the ctor changes into
         * that directory for its loads - src/gfpanelctor.cpp). */
        bt_needle = ezTextureLoad("system\\BattleMode\\battle_counter.abm");
        bt_win[0] = ezTextureLoad("system\\BattleMode\\battle_1pwin.abm");
        bt_win[1] = ezTextureLoad("system\\BattleMode\\battle_2pwin.abm");
        bt_win[2] = ezTextureLoad("system\\BattleMode\\battle_3pwin.abm");
    }
    if (lane_count == 0) {
        /* THE MODE CAME FROM THE FILENAME, and two conventions in the library
         * do not carry one this way. Measured over all 12,360 charts: 112
         * CV2Mix charts name the container rather than the sub-mode whose
         * layout they play, and 10 use a `#<tag>-<song>.ez` spelling
         * (#5k, #7k, #7s, #o2christ, #12yog) instead of `<mode>1p-<song>.ez`.
         * All of those songs carry 23 or more ordinary charts beside them, so
         * nothing is unreachable in a real session - this only bites when a
         * chart is handed to ez2play by PATH, which is a developer's way in.
         * Say so rather than leaving a bare '?'. */
        fprintf(stderr, "ez2play: no lane set for mode '%s'\n",
                id.mode_name[0] ? id.mode_name : "?");
        fprintf(stderr, "  the mode is inferred from the chart's filename, "
                        "and this one does not spell it as <mode>1p-<song>.ez\n"
                        "  pass --mode NAME to say which layout to play "
                        "(CV2Mix charts need their SUB-mode, e.g. "
                        "--mode AndromedaMix)\n");
        return 1;
    }

    /* The skin: the game's own field for this mode, if the tree has it. */
    if (g_skin) { ez2_skin_free(g_skin); g_skin = 0; }

    if (root) {
        /* The mode's canonical name (the filename spells EZ2CATCH "catch"),
         * or the CV2 sub-mode's. */
        int cv2 = (id.mode == EZ2_MODE_CV2);
        const char *skin_mode = (cv2 && gds_mode != id.mode_name)
                              ? gds_mode : ez2_mode_name(id.mode);
        /* THE CV2 PANEL, AND ITS STYLE IS FIXED AT ONE. The keys player's
         * setup @0x430b50 builds `STYLE_%s1_` from the CV2 style tag and the
         * scratch player's @0x465d90 hard-codes `STYLE_ScratchMix1_%d.pvi` -
         * neither consults the style cycler, which is the song select's and
         * belongs to the ordinary modes. Passing the cycler here asked for a
         * variant CV2 does not ship. */
        int style = cv2 ? 1 : g_mix_style + 1;

        /* a one-player credit on the 2P side plays the MIRRORED field,
         * STYLE_<mode>1_1.pvi - the input banks are swapped for the credit,
         * so the lanes still read 1P's channels */
        g_skin = ez2_skin_load_ex(root, skin_mode, (g_seat && !duo) ? 1 : 0, po[0].black,
                                  po[0].note_style, style, cv2);
        if (g_skin)
            printf("skin: %s's own STYLE_%s%d_0.pvi%s - the game's field\n",
                   skin_mode, skin_mode, style, cv2 ? " (CV2Mix's)" : "");
    }
    /* WHICH EDGE THIS FIELD BELONGS TO. Two-player modes put 1P hard against
     * the left edge and 2P against the right; single-field modes sit centred.
     * The .pvi says which, so the skin classifies itself - see
     * ../WIDESCREEN.md part 2. At Wide = 0 the answer costs nothing either
     * way, since every anchor is the identity. */
    {
        int fl = 0, fr = 0;

        g_field_anchor = EZ2_ANCHOR_CENTER;
        if (g_skin && ez2_skin_field_bounds(g_skin, &fl, &fr)) {
            g_field_anchor = ez2_layout_anchor_for_box(fl, fr);
            if (g_layout.gutter)
                printf("layout: field %d..%d -> %s\n", fl, fr,
                       g_field_anchor == EZ2_ANCHOR_LEFT   ? "LEFT" :
                       g_field_anchor == EZ2_ANCHOR_RIGHT  ? "RIGHT" : "CENTER");
        }
    }

    /* The effector panel - by the mode the lanes came from, which for CV2
     * charts is the sub-mode (the descriptor rule above). */
    /* THE DIAL. CV2Mix runs the 0..20 index and every other mode the
     * 50..999 percent - m422f20 @0x422f20 gates on the CV2 flag, and
     * ez2/speed.h had the two the wrong way round until 2026-08-30.
     * --speed-index keeps naming an index because that is its documented
     * interface; on a non-CV2 mode it is converted to the percent the
     * game's own dial would carry.
     *
     * DECIDED HERE, above the effector's first stamp, because that stamp
     * SHOWS the dial and was reading the pre-dial default of 100. */
    if (po[0].speed_pct > 0) {
        live_pct = ez2_speed_step_by(po[0].speed_pct, 0);   /* clamp only */
    } else if (po[0].speed_index >= 0) {
        /* THE ONE PER-SONG FLOOR (m422f20's CV2 step-down arm): on 11ambit
         * the index cannot go below 2. It lives in the INDEX branch, so on
         * the cabinet it is CV2Mix's rule; --speed-index is that same index
         * offered on every mode as a convenience, so the floor travels with
         * it. The game compares g_songInfoName, the variant-trimmed name
         * (m430f50 @0x430f50), so "cv2mix1p-11ambit-5s1" has to become
         * "11ambit" first - what strip_variant does for the titles. */
        char stem[160];
        int ix;

        snprintf(stem, sizeof stem, "%s", id.stem);
        strip_variant(stem);
        ix = ez2_speed_step_song(po[0].speed_index, 0, EZ2_SPEED_STEPS - 1,
                                 stem);
        live_pct = ez2_speed_percent(ix);
    } else if (!ez2_speed_uses_index(id.mode)) {
        live_pct = EZ2_SPEED_PCT_DEFAULT;
    }

    fx_load(&fx, root, gds_mode);
    {
        char gop[2048];

        if (ez2_vfs_resolve(root, "system\\gaugeover\\Gaugeover.ssf", gop, sizeof gop))
            snd_gaugeover = ezSoundLoad(gop);
        if (ez2_mode_from_name(o->mode_name) == EZ2_MODE_RUBY &&
            ez2_vfs_resolve(root, "system\\gaugeover\\gaugeover.str", gop, sizeof gop))
            gaugeover_clip = ez2_bga_clip_open(gop);
    }
    fx_stamp(&fx, (int)(chart.bpm + 0.5f), live_pct,
             ez2_scroll_bpm((int)(chart.bpm + 0.5f), live_pct));

    /* The note order rewrites which TRACK each lane plays, so it runs once the
     * lanes are resolved and before anything reads the chart - the keysound
     * index, the scroll, the judge. The `.gds` map is what the four mirrors
     * need, because they select lanes by CONTROL ID, not by position. */
    if (po[0].order != EZ2_OPT_NONE) {
        ez2_lane_map lm;
        ez2_rng orng = EZ2_RNG_INIT;
        int swaps;

        if (gds_ok) {
            ez2_lane_map_from_gds(&gds, 0, &lm);
        } else {
            memset(&lm, 0, sizeof lm);
            lm.count = lane_count;
            for (i = 0; i < lane_count; i++) {
                lm.track[i]   = lanes[i];
                lm.control[i] = -1;
            }
        }
        if (!ez2_order_option_available(id.mode, (ez2_order_option)po[0].order))
            printf("order: note - %s's own menu does not offer %s "
                   "(its cycler skips that value); applying it anyway\n",
                   ez2_mode_name(id.mode),
                   ez2_order_option_name((ez2_order_option)po[0].order));
        ez2_rng_seed(&orng, po[0].order_seed_set ? po[0].order_seed : 1u);
        swaps = ez2_note_order_apply_option(&chart, &lm,
                                            (ez2_order_option)po[0].order,
                                            id.mode, &orng);
        printf("order: %s -> %d swap%s%s\n",
               ez2_order_option_name((ez2_order_option)po[0].order),
               swaps < 0 ? 0 : swaps, swaps == 1 ? "" : "s",
               gds_ok ? "" : "  (no .gds: control ids unknown, "
                             "the mirrors by id are no-ops)");
    }

    /* "....ez" -> "....ini": the extension GROWS by one, so this cannot be a
     * two-character overwrite. Getting that wrong silently opened "....in". */
    snprintf(sibling, sizeof sibling, "%s", chart_path);
    { size_t l = strlen(sibling);
      if (l > 3 && l + 2 < sizeof sibling) strcpy(sibling + l - 2, "ini"); }
    ini_text = ez2_file_read_decrypted(sibling, exe, EZ2_KEY_INI, &n);
    if (ini_text) ez2_song_ini_parse((const char *)ini_text, n, &ini);
    else          ez2_song_ini_defaults(&ini);
    /* The game judges with the file's windows PLUS 3 ticks (@0x430793), never
     * with the raw ones. Normal mode, so +3. */
    ez2_song_ini_apply_judge_widening(&ini, 0);
    /* And the gauge rates get the director's per-mode adjustments before
     * anything reads them: 14-key bonus, catch's GOOD zero (@0x4206e0 /
     * @0x46c2b0 - PORT-DELTAS finding 15). The mode is the SELECTED one, so a
     * CV2 chart (mode 12) gets no bonus even when its sub-mode would. */
    ez2_song_ini_apply_mode_bonus(&ini, id.mode);
    /* AND THE MEASURE SCALE, which nothing called until the playfield needed
     * it: m420640 @0x420640 FORCES the .gds/.ini value to 1.6 outside modes
     * 6/7/8/9/12, so a chart that says 1.0 - or says nothing - still scrolls
     * at 1.6. It is the lane's base scroll rate (resetLanes @0x427680). */
    ez2_song_ini_apply_measure_scale(&ini, id.mode);

    ez2_tempo_build(&chart, &g_tempo);
    g_tpm = chart.ticks_per_measure;
    miss_window_ms = (double)ini.miss_ticks * ez2_tick_ms(ez2_tempo_slowest(&g_tempo));

    /* THE GAME'S SPEED IS A MULTIPLIER ON THE CHART'S BPM, not a pixel rate.
     * update2 @0x41e76e reads `songBpm * percent / 100` and the notes move at
     * that; the effector's readout is that BPM. So an index picks a scroll
     * that means the same thing on every chart, where a raw --speed does not.
     *
     * The pixels-per-millisecond this loop wants is then just the scroll BPM
     * scaled by a constant of the playfield's choosing - kept at the old
     * default's value so --speed and --speed-index agree at index 5. */

    /* THE BGA IS ON BY DEFAULT, and it was not - it sat behind an opt-in
     * --bga, so a real session (ez2port.sh passes neither) never showed one.
     * The game has no per-run switch: EZ2DJMainGameDirector::m420a60
     * @0x420a60 opens with
     *
     *     (a quoted block of the reconstruction is left out of this copy)
     *
     * and then loads the song's scene unconditionally. The only control is
     * the OPERATOR's EZ2AC.ini, which ships with UseBackground = 1.
     *
     * 283 of the library's 436 songs have one, so absent is the normal case
     * and not worth a warning. Its clock is the same `now` the notes use,
     * minus the lead-in: the scene starts when the chart does, not when the
     * window opens. */
    if (o->bga < 0)
        o_bga = ez2_operator_ini_int(root, exe, "UseBackground", 1);
    else
        o_bga = o->bga;
    /* THE BACKGROUND IS KEYED BY THE SONG'S FOLDER, not by the chart's
     * stem: bgload.cpp changes into `BG\<g_songInfoName>`, the song info
     * name being the directory the chart lives in. The two differ for a
     * radio stage - `5radiomix1p-5lom-dd.ez` in `sound\5lom\` has the stem
     * `5lom-dd` (the variant tag is part of the name, ez2/mode.c) and the
     * background `bg\5lom\5lom.scr` - which is why every radio stage said
     * "this song has none" (the owner, 2026-09-03). */
    {
        char bgkey[128];
        const char *p, *slash = 0, *prev = 0;

        bgkey[0] = 0;
        for (p = chart_path; *p; p++)
            if (*p == '/' || *p == '\\') { prev = slash; slash = p; }
        if (prev && slash > prev + 1 && (size_t)(slash - prev - 1) < sizeof bgkey) {
            memcpy(bgkey, prev + 1, (size_t)(slash - prev - 1));
            bgkey[slash - prev - 1] = 0;
        }
        if (!bgkey[0])
            snprintf(bgkey, sizeof bgkey, "%s", id.stem);
        if (o_bga && root && bgkey[0]) {
            char mpath[2048];
            int start_ms = 0;

            /* A user-song package's movie, started at the bmson's first
             * bga event (usersongs.h); otherwise the game tree's scene. */
            if (ez2_usersongs_bga(bgkey, mpath, sizeof mpath, &start_ms)) {
                if (ez2_bga_open_movie(mpath, start_ms / 1000.0, &bga) != EZ2_BGA_OK) {
                    bga = 0;
                    printf("background: movie %s did not open (codec?)\n", mpath);
                } else
                    printf("background: movie %s from %d ms\n", mpath, start_ms);
            } else if (ez2_bga_open(root, bgkey, &bga) != EZ2_BGA_OK) {
                bga = 0;
                printf("background: none for %s\n", bgkey);
            } else {
                /* THE WHOLE SCENE NOW, not a clip at a time during play:
                 * see ez2_bga_preload. Under --fast the loads are free. */
                unsigned t0 = ezTimeMs();
                int clips = 0, texs = 0;

                if (ez2_bga_preload(bga, &clips, &texs))
                    printf("background: scene %s, %d clip%s / %d texture%s loaded in %u ms\n",
                           bgkey, clips, clips == 1 ? "" : "s", texs, texs == 1 ? "" : "s",
                           ezTimeMs() - t0);
                else
                    printf("background: %s\n", bgkey);
            }
        }
    }

    /* --- THE READY COUNT, and the stage waits for it ------------------------
     *
     * A stage does not begin on the frame it is loaded. `BattleMode` @0x41c1a0
     * is created alongside the director (src/maingame.cpp, three sites) as its
     * `pending` object, and EZ2DJMainGameDirector::update2 @0x4249e0 opens:
     *
     *     (a quoted block of the reconstruction is left out of this copy)
     *
     * so until the overlay says it is done, nothing ticks: no clock, no
     * scroll, no keysound, no judgement. `pending->ready` is BattleMode's
     * `m_f2d`, and update @0x41c8e0 latches it when its chart0 reports done.
     *
     * chart0 is the countdown clip, picked by the ctor (src/panels.cpp):
     * `BATTLE_READY.str` for a real two-up keys battle (`countListA() > 1 &&
     * g_modeIndex != 1`), `READYCOUNT.str` otherwise. Both are 380 frames at
     * 60 fps - 6.3 seconds - and their layers are the art: READY, the 3-2-1
     * numerals off `count.bmp`, then START (or FIGHT on the battle one).
     *
     * The three voice cues are update2 @0x41c660's, off chart0's own frame:
     * Battle-01 at 205, Battle-01 AGAIN at 265 (stopped and rewound first),
     * Battle-02 at 325 - sixty frames apart, one a second, which is what
     * makes it a count of three. Under the CV2 flag the clip is 196 frames
     * and the cues are 25/85/145; the same three sounds, the same spacing.
     *
     * NOT for CV2Mix's own style (g_mixStyle == 7), where update @0x41c8e0
     * latches m_f2d outright and there is no count at all. */
    {
        static const char *const kReadyDir[2] = {
            "system\\BattleMode\\", "system\\CV2Mix\\BattleMode\\"
        };
        int cv2 = (id.mode == EZ2_MODE_CV2);
        char leaf[256], full[2048];

        /* countListA() > 1 && g_modeIndex != 1 - a real two-up keys battle
         * gets FIGHT where one player gets START. RubyMix (1) is excluded by
         * the original, which is why the test is on the mode and not just on
         * the count. */
        snprintf(leaf, sizeof leaf, "%s%s", kReadyDir[cv2],
                 (duo && game_mode_index(gds_mode) != 1) ? "BATTLE_READY.str"
                                                         : "READYCOUNT.str");
        if (root && ez2_vfs_resolve(root, leaf, full, sizeof full))
            ready_clip = ez2_bga_clip_open(full);
        if (ready_clip) {
            ready_total = ez2_bga_clip_frames(ready_clip);
            if (ready_total <= 0) {
                ez2_bga_clip_free(ready_clip);
                ready_clip = 0;
            }
        }
        if (ready_clip) {
            ready_cue[0] = cv2 ? 0x19 : 0xcd;
            ready_cue[1] = cv2 ? 0x55 : 0x109;
            ready_cue[2] = cv2 ? 0x91 : 0x145;
            ready_fired[0] = ready_fired[1] = ready_fired[2] = 0;
            snprintf(leaf, sizeof leaf, "%sBattle-01.ssf", kReadyDir[cv2]);
            if (ez2_vfs_resolve(root, leaf, full, sizeof full))
                ready_a = ezSoundLoad(full);
            snprintf(leaf, sizeof leaf, "%sBattle-02.ssf", kReadyDir[cv2]);
            if (ez2_vfs_resolve(root, leaf, full, sizeof full))
                ready_b = ezSoundLoad(full);
            counting = 1;
            printf("  ready count: %d frames, cues at %d/%d/%d\n",
                   ready_total, ready_cue[0], ready_cue[1], ready_cue[2]);
        }
    }

    /* --- split the chart into lanes and backing --- */
    for (t = 0; t < chart.track_count; t++) {
        int lane = -1;
        for (i = 0; i < lane_count; i++)
            if (lanes[i] == t) { lane = i; break; }

        for (j = 0; j < chart.tracks[t].note_count; j++) {
            const ez2_note *e = &chart.tracks[t].notes[j];
            double when;

            /* THE SCROLL EVENTS COME FIRST - they are not notes, and the
             * note filter below would drop them. On-disk type 6 becomes
             * runtime event kind 7 through NoteConvert @0x410ef0, and that
             * arm is `g_1b2e708 = ev->v.fvalue` (../../src/kezplayer.cpp:175)
             * - a FLOAT, where ez2/chart.h files the payload as a u32. 6333
             * of them appear across 24 of the 12,359 shipped charts. */
            if (e->type == EZ2_NOTE_T6) {
                if (g_scrollpt_count < (int)(sizeof g_scrollpts /
                                             sizeof g_scrollpts[0])) {
                    ScrollPoint *sp = &g_scrollpts[g_scrollpt_count++];

                    sp->tick = e->tick;
                    memcpy(&sp->mult, &e->raw[0], sizeof sp->mult);
                }
                continue;
            }
            /* EVERY RECORD IS PART OF THE WALK. drainQueue @0x40fd70 ends
             * the run when the cursor passes the LAST RECORD of the merged
             * list, whatever its type - a trailing volume, BPM, mark or
             * type-8 record after the last note keeps the stage open until
             * its own tick. The port ended at the last note or sample and
             * cut such songs short (the owner, 2026-09-03). */
            {
                double w = ez2_tempo_ms(&g_tempo, e->tick,
                                        chart.ticks_per_measure) + LEAD_IN_MS;

                if (w > end_all_ms) {
                    end_all_ms = w;
                    end_all_type = e->type;
                }
            }
            if (e->type != EZ2_NOTE_NOTE)
                continue;
            when = ez2_tempo_ms(&g_tempo, e->tick, chart.ticks_per_measure) + LEAD_IN_MS;

            if (lane >= 0 && g_note_count < MAX_NOTES) {
                PlayNote *p = &g_notes[g_note_count++];
                p->time_ms   = when;
                p->lane      = lane;
                p->track     = t;
                p->key_index = e->key_index;
                p->velocity  = e->velocity;
                p->pan       = e->pan;
                p->tick      = e->tick;
                p->hold_ticks = ez2_note_hold_ticks(e);
                p->hold_ms   = p->hold_ticks
                             ? ez2_tempo_ms(&g_tempo, e->tick + p->hold_ticks,
                                            chart.ticks_per_measure)
                               + LEAD_IN_MS - when
                             : 0.0;
                p->kind      = e->unknown;
                p->tick_ms_size = ez2_tick_ms(ez2_tempo_bpm_at(&g_tempo, e->tick));
                p->judged    = 0;
                /* THE GAME'S NOTE TOTAL COUNTS A HOLD'S INSTALMENTS - each
                 * one is a scored note through the sink (see ez2/score.h),
                 * and +0xe105bc came out as 242 heads + 309 instalments on
                 * the traced stage. So does the maximum, and so does the
                 * rate. The counter is the game's own @0x42f2d0. */
                total_notes += ez2_note_counted(p->kind, chart.ticks_per_measure,
                                                (unsigned)e->length, 0);
                if (duo && lane_player[lane])
                    total_p2 += ez2_note_counted(p->kind,
                                                 chart.ticks_per_measure,
                                                 (unsigned)e->length, 0);
            } else if (lane < 0 && g_auto_count < MAX_NOTES) {
                AutoNote *a = &g_auto[g_auto_count++];
                a->time_ms   = when;
                a->key_index = e->key_index;
                a->velocity  = e->velocity;
                a->pan       = e->pan;
                a->fired     = 0;
            }
        }
    }
    qsort(g_notes, (size_t)g_note_count, sizeof g_notes[0], cmp_note);
    qsort(g_auto,  (size_t)g_auto_count,  sizeof g_auto[0],  cmp_auto);
    qsort(g_scrollpts, (size_t)g_scrollpt_count, sizeof g_scrollpts[0],
          cmp_scrollpt);

    /* AND THE GEOMETRY, once the chart's own scroll events are collected.
     * MeasureScale is the lane's base rate (resetLanes @0x427680 out of the
     * director's f320), forced to 1.6 outside modes 6/7/8/9/12 by m420640
     * @0x420640 - ez2_song_ini_apply_measure_scale has already done that. */
    ez2_scroll_init(&g_scroll[0], ini.measure_scale, EZ2_SCROLL_BEAT,
                    ez2_scroll_target(live_pct, g_chart_mult));

    /* PLAYER TWO'S OWN OPTIONS, and what can be done with them today.
     *
     * `same` is the fidelity switch and it was decided at the top of this
     * function, from the two RESOLVED sets. When it holds - every one-player
     * run, and every credit where 2P opened no panel - nothing here happens,
     * `g_scroll_split` stays clear, the second scroll is never consulted, and
     * the field is drawn exactly as it was before per-player options existed.
     * ez2/playeropts.h states that rule; this is where it is kept.
     *
     * When the two sides DO differ, only what lives per LANE can be honoured
     * while there is one field. The dial can: the draw paths take a lane's own
     * scroll. The note skin can: it is stored per lane. The arrangement cannot
     * - it rewrites the one chart both sides read - and neither can the black
     * panel, which IS the field. Those wait for the second field, and saying
     * so beats quietly playing 1P's. */
    live_pct2 = live_pct;
    if (!same) {
        if (po[1].speed_pct > 0)
            live_pct2 = ez2_speed_step_by(po[1].speed_pct, 0);  /* clamp only */
        else if (po[1].speed_index >= 0)
            live_pct2 = ez2_speed_percent(po[1].speed_index);

        if (!duo) {
            /* The commonest case by far right now: the port draws one field,
             * so a 2P who set anything is a 2P whose settings are being
             * ignored. That is worth a line - it is the difference between a
             * missing feature and a panel that does nothing for no reason. */
            printf("  2P set their own options, and this stage has one field "
                   "- they do not apply yet\n");
        } else {
            if (po[1].order != po[0].order)
                printf("  2P asked for %s where 1P has %s: the arrangement "
                       "rewrites the one chart both sides read, so both play "
                       "1P's until there are two fields\n",
                       ez2_order_option_name((ez2_order_option)po[1].order),
                       ez2_order_option_name((ez2_order_option)po[0].order));
            if (po[1].black != po[0].black)
                printf("  2P asked for the %s panel: the panel IS the field, "
                       "so it waits for the second one\n",
                       po[1].black ? "Black" : "ordinary");
            g_scroll_split = (live_pct2 != live_pct);
        }
    }
    ez2_scroll_init(&g_scroll[1], ini.measure_scale, EZ2_SCROLL_BEAT,
                    ez2_scroll_target(live_pct2, g_chart_mult));
    /* NO OPTION PANEL OVER THE FIELD. The song select's EffectPanel.str was
     * drawn here for a while and it was the wrong asset: the original has a
     * DEDICATED, reduced in-play panel - system\InGameEffector\ - and the
     * port already draws it (FxPanel, fx_load/fx_stamp above). It carries
     * what belongs in a song: the speed readout and the two boosts. The
     * select panel's arrangement, fade and BG rows are pre-song choices, and
     * a 363 px page over the play field to show them was covering the notes
     * the player was trying to hit. */
    if (g_scroll_split) {
        int li;

        /* The map the file-scope draw helpers read. `lane_player[]` is this
         * function's local and they cannot see it. */
        for (li = 0; li < EZ2_MAX_LANES; li++)
            g_lane_player[li] = (unsigned char)(lane_player[li] ? 1 : 0);
        printf("  scroll: 2P runs %d%% where 1P runs %d%% - the field is "
               "split\n", live_pct2, live_pct);
    }

    /* AND 2P'S OWN NOTES, on 2P's own lanes. Independent of the scroll split:
     * two players can share a speed and want different notes, or the reverse.
     * Nothing else about the field is touched - one bed, one key panel, one
     * front plate, because there is one field. */
    if (duo && !same && g_skin && po[1].note_style != po[0].note_style) {
        int li, done = 0;

        for (li = 0; li < lane_count && li < EZ2_MAX_LANES; li++)
            if (lane_player[li] && ez2_skin_lane_note_style(g_skin, li,
                                                            po[1].note_style))
                done++;
        if (done)
            printf("  skin: 2P's notes are style %d on %d lane%s\n",
                   po[1].note_style, done, done == 1 ? "" : "s");
        else
            printf("  skin: 2P asked for note style %d and this field has no "
                   "such style - both sides keep style %d\n",
                   po[1].note_style, po[0].note_style);
    }
    printf("  scroll: %d%% x MeasureScale %.2f = %.2f px/tick, "
           "%d BPM readout%s\n",
           live_pct, (double)ini.measure_scale,
           (double)ez2_scroll_offset(&g_scroll[0], 1.0, 0.0, 1.0f, 1.0f),
           ez2_scroll_bpm_scaled((int)(chart.bpm + 0.5f), live_pct,
                                 ini.measure_scale),
           g_scrollpt_count ? " (the chart moves it)" : "");

    /* WHEN THE STAGE IS OVER: when the player's walk runs off the end of
     * the chart (drainQueue @0x40fd70 drops the playing flag, update2
     * @0x4249e0 reads it back as `notify->v27() == 0` and calls m424830,
     * which orders the 26-tick fade @0x450420 and nothing else - no tail,
     * no held-key gate; SCREEN-AUDIT.md 5.3). The end is the last record. */
    for (i = 0; i < g_note_count; i++) {
        double e = g_notes[i].time_ms + g_notes[i].hold_ms;
        if (e > end_ms) end_ms = e;
    }
    for (i = 0; i < g_auto_count; i++)
        if (g_auto[i].time_ms > end_ms) end_ms = g_auto[i].time_ms;
    if (end_all_ms > end_ms) {
        printf("  song end: last record is type %d at %.1f s, %.1f s after "
               "the last note or sample\n", end_all_type, end_all_ms / 1000.0,
               (end_all_ms - end_ms) / 1000.0);
        end_ms = end_all_ms;
    }

    /* --- samples --- */
    if (!ez2_vfs_sibling(chart_path, "ezi", sibling, sizeof sibling))
        snprintf(sibling, sizeof sibling, "%s", chart_path);
    ezi_text = ez2_file_read_decrypted(sibling, exe, EZ2_KEY_EZI, &n);
    if (ezi_text && ez2_ezi_parse((const char *)ezi_text, n, &index) == EZ2_EZI_OK) {
        char dir[1024], swapped[EZ2_EZI_NAME], full[2048];
        const char *slash = strrchr(chart_path, '/');
        snprintf(dir, sizeof dir, "%.*s",
                 slash ? (int)(slash - chart_path) : 1, slash ? chart_path : ".");
        for (i = 0; i < index.count; i++) {
            const ez2_ezi_entry *e = &index.entries[i];
            if (e->note < 0 || e->note >= EZ2_EZI_SLOTS || g_samples[e->note])
                continue;
            if (!ez2_ezi_resolve(e->name, swapped, sizeof swapped))
                continue;
            /* The .ezi may name another song's folder with a relative path,
             * and it names files in whatever case it likes - both of which
             * ez2_vfs_resolve handles and a bare snprintf did not. */
            if (!ez2_vfs_resolve(dir, swapped, full, sizeof full))
                snprintf(full, sizeof full, "%s/%s", dir, swapped);
            g_samples[e->note] = ezSoundLoad(full);
            if (g_samples[e->note])
                sample_count++;
        }
        printf("  samples: %d of %d named by the .ezi\n",
               sample_count, index.count);
        ez2_ezi_free(&index);
    }

    /* One channel per lane, opened once the layout is known. */
    for (i = 0; i < lane_count && i < EZ2_MAX_LANES; i++)
        if (!g_lane_voice[i])
            g_lane_voice[i] = ezSoundChannel();

    /* A carried gauge is never zero (a dead stage is game over), so zero -
     * a caller that filled PlayOpts with memset - means full too. */
    ez2_score_init(&sc, o->gauge_in > 0.0f ? o->gauge_in : EZ2_GAUGE_MAX,
                   EZ2_GAUGE_MAX);
    ez2_score_init(&sc2, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    /* EZ2CATCH scores by a different model, not a different constant - see
     * ez2/score.h. Chosen from the chart's own mode. */
    if (id.mode == EZ2_MODE_CATCH) {
        ez2_score_set_model(&sc, EZ2_SCORE_CATCH);
        ez2_score_set_model(&sc2, EZ2_SCORE_CATCH);
    }
    /* AND CV2MIX IS A THIRD MODEL, not a keys mode with different constants:
     * `runCv2Mix` @0x417a3f sets the global that the sink @0x42e620 and the
     * rank @0x42e190 both branch on, which changes the note values, adds a
     * combo multiplier, drops GOOD from the combo and swaps the grade ladder.
     * See ez2/score.h. */
    else if (id.mode == EZ2_MODE_CV2) {
        ez2_score_set_model(&sc, EZ2_SCORE_CV2);
        ez2_score_set_model(&sc2, EZ2_SCORE_CV2);
    }
    memset(lane_down, 0, sizeof lane_down);

    printf("%s\n  %s %s, %d lanes, %ld notes, %d backing  (%s)\n", chart_path,
           ez2_mode_name(id.mode), ez2_tier_name(id.tier), lane_count,
           total_notes, g_auto_count,
           gds_ok ? "lane order and key map from the mode's .gds"
                  : "no .gds - lane order is a guess");
    printf("  windows %d/%d/%d/%d ticks (+3 widened) = %.0f/%.0f/%.0f/%.0f ms "
           "at %.1f bpm\n",
           ini.kool_ticks, ini.cool_ticks, ini.good_ticks, ini.miss_ticks,
           ini.kool_ticks * ez2_tick_ms(chart.bpm),
           ini.cool_ticks * ez2_tick_ms(chart.bpm),
           ini.good_ticks * ez2_tick_ms(chart.bpm),
           ini.miss_ticks * ez2_tick_ms(chart.bpm), chart.bpm);
    {
        /* Say when the mode's field spans PLAYER 2's bank - one Club/Space
         * slot covers both key banks, and the right half answers only to
         * the P2 channels. */
        int has_p2 = 0, pk;

        for (pk = 18; pk <= 25 && gds_ok; pk++)
            if (ez2_gds_lane_for_key(&gds, 0, pk) >= 0)
                has_p2 = 1;
        printf(has_p2
                   ? "  keys: S D F J K, A/Q scratch, SPACE pedal"
                     "  +P2: C V B N M, UP/DOWN scratch, RSHIFT pedal\n"
                   : "  keys: S D F J K, A/Q scratch, SPACE pedal\n");
        printf("  effector: 1/2 boosts, 3/4 speed -/+25, "
               "START+scratch the 0.01 dial, START+D/J -/+10\n");
    }
    if (o_bga && bga == 0)
        printf("  bga: this song has none\n");
    else if (!o_bga)
        printf("  bga: off (%s)\n",
               o->bga < 0 ? "UseBackground = 0" : "--no-bga");
    else
        printf("  bga: %s%s%s\n",
               ez2_bga_has_scene(bga) ? "scene" : "",
               (ez2_bga_has_scene(bga) && ez2_bga_has_video(bga)) ? " + " : "",
               ez2_bga_has_video(bga) ? "video" : "");
    if (g_note_count)
        printf("  first note at %.1f s, last at %.1f s (%d ms lead-in)\n",
               g_notes[0].time_ms / 1000.0,
               g_notes[g_note_count - 1].time_ms / 1000.0, LEAD_IN_MS);

    /* WHICH CLOCK. The audio device is the right one - a rhythm game's "now"
     * is what the player hears - but it only advances if a device is actually
     * consuming frames. With no audio (a headless run, SDL_AUDIODRIVER=dummy)
     * it sits at zero forever and no note ever arrives, which is exactly how
     * the first headless run scored nothing. So: audio when it is moving,
     * wall clock when it is not, and a virtual clock under --fast so a whole
     * chart can be checked in a second instead of two minutes. */
    start_ms = ezAudioTimeMsF();
    {
        unsigned int t0 = ezTimeMs();
        ezSleepMs(30);
        if (ezAudioTimeMsF() == start_ms) {
            use_wall = 1;
            start_ms = ezTimeMsF();
            printf("  (no audio clock - using the wall clock)\n");
        }
        (void)t0;
    }

    lights_off();
    /* THE LATE PRESENT. Under vsync the swap paces this loop to the screen,
     * and a press pumped at the top of the pass is then heard a refresh
     * late - up to 16.7 ms on the cabinet's 60 Hz, 8 on average, where the
     * unsynchronised loop measured ~1 (LATENCY.md). With this on, ezPresent
     * skips a swap the refresh is not yet close to and the pass comes round
     * again - pump, judge, keysound, redraw - so the sound follows the key
     * within a loop period and the swap blocks only for its last few
     * milliseconds (platform/common/ezlate.h). Not under --fast or a frame
     * budget: those count every pass as a frame and expect it shown. */
    if (frame_limit < 0 && !fast)
        ezSetLatePresent(1);
    while (running && (frame_limit < 0 || frames < frame_limit)) {
        double now, disp;
        EzInputEvent ev[32];
        int nev;

        ezBeginFrame();
        if (entry_at < 0.0)
            entry_at = fast ? 0.0 : (double)ezTimeMs();
        if (fast)
            entry_ms += 1000.0 / 60.0;
        else
            entry_ms = (double)ezTimeMs() - entry_at;
        entry_tick = (int)(entry_ms * 60.0 / 1000.0);
        ez2_lights_ready(counting && ready_frame >= 0xcd);
        lights_frame(EZ2_LIGHTS_PLAY, gds_mode);
        /* THE STAGE ENDING IS NOT THE PLAYER LEAVING, and conflating them made
         * the result screen unreachable: every normal finish looked like a
         * quit. Only the pump saying so is a quit. */
        if (!ezPlatformPump()) {
            running = 0;
            quit = 1;
        }
        /* TEST in-game: runMainGame @0x416320 returns 6, the runner runs
         * the test screen, drains the seats and moves to the next round
         * with no result (moderunner.cpp:1084; SCREEN-AUDIT.md 8.10). */
        if (ezInputDown(EZ_IN_TEST)) {
            running = 0;
            res->test = 1;
        }
        if (fast) {
            vclock += 8.0;                       /* 8 ms a frame, virtual */
            now = vclock;
        } else {
            now = (use_wall ? ezTimeMsF() : ezAudioTimeMsF()) - start_ms;
        }

        /* THE READY COUNT holds the whole stage, exactly as @0x4249e0's
         * `if (pending->ready == 0) return;` does: the clock is re-based every
         * frame so `now` stays at zero, which is what keeps the scroll still,
         * the backing silent and every note unaged. Only the overlay moves. */
        if (counting) {
            int c;

            if (fast)
                vclock = 0.0;
            else
                start_ms = use_wall ? ezTimeMsF() : ezAudioTimeMsF();
            now = 0.0;

            /* THE CLIP IS AUTHORED AT 60 fps AND THIS LOOP IS NOT PACED.
             *
             * Every other screen is paced to 60 Hz (`frame_pace()` -
             * "the clip's own frame rate"); the PLAY loop deliberately does
             * not, so the picture is as fresh as the compositor will take it.
             * LATENCY.md measures the result: ~770 iterations a second, and on
             * a 240 Hz screen even a vsynced loop would be four times 60.
             *
             * So one clip frame per iteration is not a frame rate, it is
             * whatever the machine happens to manage - here it burned all 380
             * frames in about half a second, which is what "way too fast"
             * was. The count advances on a REAL clock instead, and the frame
             * is derived from elapsed milliseconds at the clip's own 60. */
            if (ready_at < 0.0)
                ready_at = fast ? 0.0 : (double)ezTimeMs();
            if (fast)
                ready_ms += 1000.0 / 60.0;   /* one clip frame an iteration */
            else
                ready_ms = (double)ezTimeMs() - ready_at;
            ready_frame = (int)(ready_ms * 60.0 / 1000.0);

            for (c = 0; c < 3; c++) {
                EzSound *snd = (c == 2) ? ready_b : ready_a;

                if (ready_fired[c] || ready_frame < ready_cue[c] || !snd)
                    continue;
                ready_fired[c] = 1;
                /* The second cue STOPS AND REWINDS the first sample before
                 * replaying it - update2 @0x41c660 spells that out, and it
                 * matters because Battle-01 is 311 ms and the cues are a
                 * second apart, so the two never overlap anyway; doing it the
                 * original's way costs nothing and keeps the shape. */
                ezSoundStop(snd);
                ezSoundPlay(snd, 0);
            }
            if (ready_frame >= ready_total) {
                counting = 0;
                /* start() fires on the frame after the latch, so the song's
                 * clock begins here and not when the stage was loaded. */
                if (fast)
                    vclock = 0.0;
                else
                    start_ms = use_wall ? ezTimeMsF() : ezAudioTimeMsF();
            }
        }

        /* NO "START HELD FIVE SECONDS" LEAVE. update2 @0x4249e0 does have
         * one (heldFor(4/5) >= 5000), but inside `if (g_1b2eb44 != 0)` -
         * the tutorial flag, whose only writers anywhere (src and both
         * Ghidra dumps) are `= 0`. A dead path in the cabinet; the port's
         * copy of it was deleted (SCREEN-AUDIT.md 5.4, Reachability). */

        /* --- backing audio, fired as its time arrives --- */
        /* NOT DURING THE READY COUNT. The chart clock is held at zero while
         * the count runs, and `time_ms <= now` is true at zero for a sample
         * at tick 0 - which on an old song is the whole backing track. It
         * fired on the count's first frame, five seconds before the chart:
         * BLUE's rap came in three measures early and its track ran out
         * before the last notes (the owner, 2026-09-04/05). The original
         * restarts the pump only when the count is over (update2 @0x4249e0
         * returns until pending->ready, then start() @0x41fa10 restarts
         * it), so nothing plays before then. */
        while (!counting && next_auto < g_auto_count &&
               g_auto[next_auto].time_ms <= now) {
            AutoNote *a = &g_auto[next_auto++];
            EzSound *s = (a->key_index < EZ2_EZI_SLOTS) ? g_samples[a->key_index] : 0;
            if (getenv("EZ2_TRACE_SCREENS") && a->time_ms < 1.0)
                printf("backing: key %d fires at chart %.1f ms, frame %d\n",
                       a->key_index, now, frames);
            if (s) {
                /* THE MATCHED SETTERS, not a paraphrase of them. This path
                 * had its own hand-rolled arithmetic - `(v - 127)/127 *
                 * 5000` for the level - where the press path already used
                 * ez2_ds_level / ez2_ds_pan, which ARE setVolume @0x40f4a0
                 * and setPan @0x40f550 and which port/oracle/run.sh checks
                 * against the original's own object over every note volume
                 * 0..127 and five pan positions. Two spellings of one thing
                 * is how they drift; the backing was quieter than the game's
                 * across most of the range. */
                ezSoundVolume(s, ez2_ds_level(EZ2_MIX_UNITY, EZ2_MIX_UNITY,
                                              EZ2_MIX_UNITY, a->velocity));
                ezSoundPan(s, ez2_ds_pan(EZ2_PAN_CENTRE, a->pan));
                ezSoundPlay(s, 0);
            }
        }

        /* --- input --- */
        nev = ezInputEvents(ev, 32);
        for (i = 0; i < nev; i++) {
            int lane = -1;
            /* Which lanes this event actually plays. One, normally; in
             * ScratchMix a strum fires every fret that is down. */
            int fire[EZ2_MAX_LANES], nfire = 0, fi;

            /* Channel to lane. The scratch is two directions onto one lane;
             * beyond that this is positional and follows mode.c's order,
             * which is the part that is NOT verified - see mode.h. */
            /* The effector row rides above the lane mapping - update2
             * @0x41e620's model. START arms the speed section; effector
             * keys 1/2 toggle the boosts (control ids 6/7); the turntable
             * with START held is the speed dial (commands 0x22/0x23,
             * handlers +/-25 @0x422f48/0x422fd7 = ez2_speed_step_percent).
             * EFFECT3/4 keep the port's bare +/- for scripting. */
            if (ev[i].channel == EZ_IN_START ||
                (duo && ev[i].channel == EZ_IN_P2_START)) {
                int side = (ev[i].channel == EZ_IN_P2_START) ? 1 : 0;

                start_held[side] = ev[i].down;
                continue;
            }

            /* PER MODE, per Effector6thStyle::update2 @0x41e620 (SCREEN-
             * AUDIT.md 5.6): in 7StreetMix and StreetMix (3/7) nothing on
             * the effector row fires unless a seated side holds START; in
             * SpaceMix and 14RadioMix (5/9) the row jumps to its radio
             * ladder before keys 8/9 are read, so effector 3/4 do nothing
             * and the +-25 is on the PEDALS (0x11 down, 0x19 up) without
             * START - and with START held the pedals are the boosts. */
            {
                ez2_mode em = ez2_mode_from_name(o->mode_name);
                int start_any = start_held[0] || (duo && start_held[1]);
                int is37 = em == EZ2_MODE_7STREET || em == EZ2_MODE_RADIO;
                int is59 = em == EZ2_MODE_SPACE || em == EZ2_MODE_14RADIO;

                if (is37 && !start_any &&
                    ev[i].channel >= EZ_IN_EFFECT1 &&
                    ev[i].channel <= EZ_IN_EFFECT4)
                    continue;
                if (is59 && ev[i].down &&
                    (ev[i].channel == EZ_IN_EFFECT3 ||
                     ev[i].channel == EZ_IN_EFFECT4))
                    continue;
                if (is59 && ev[i].down &&
                    (ev[i].channel == EZ_IN_PEDAL ||
                     ev[i].channel == EZ_IN_P2_PEDAL)) {
                    if (start_any) {
                        if (ev[i].channel == EZ_IN_PEDAL)
                            fx.bass_on = !fx.bass_on;
                        else
                            fx.treble_on = !fx.treble_on;
                        fx_stamp(&fx, (int)(chart.bpm + 0.5f), live_pct,
                                 ez2_scroll_bpm((int)(chart.bpm + 0.5f), live_pct));
                        fx.frame = 0;
                    } else {
                        live_pct = ez2_speed_step_by(live_pct,
                                       ev[i].channel == EZ_IN_PEDAL ? -25 : 25);
                        fx_stamp(&fx, (int)(chart.bpm + 0.5f), live_pct,
                                 ez2_scroll_bpm((int)(chart.bpm + 0.5f), live_pct));
                        fx.frame = 0;
                    }
                    /* the pedal is still a lane in these modes: fall on */
                }
            }
            if (ev[i].down && (ev[i].channel == EZ_IN_EFFECT1 ||
                               ev[i].channel == EZ_IN_EFFECT2)) {
                /* Effector keys 1/2 (control ids 6/7): the boost toggles
                 * (commands 0x1b/0x1c). Stamped only - the EQ itself is DSP
                 * the port does not have yet. */
                if (ev[i].channel == EZ_IN_EFFECT1)
                    fx.bass_on = !fx.bass_on;
                else
                    fx.treble_on = !fx.treble_on;
                fx_stamp(&fx, (int)(chart.bpm + 0.5f), live_pct,
                         ez2_scroll_bpm((int)(chart.bpm + 0.5f), live_pct));
                fx.frame = 0;
                continue;
            }
            {
                /* The speed ladder, the sink @0x422f20's own arms:
                 * effector 3/4 = -/+25 (commands 0xa/9), START + the
                 * turntable = the 0.01 dial, -/+1 (0x23/0x22), START +
                 * keys 2/4 = -/+10 (0x25/0x24). Every consumed event is
                 * an effector gesture, not a note hit. */
                int sd = 0;

                int side = 0;   /* whose dial this gesture turns */

                if (ev[i].down) {
                    /* The effector row is 1P's hardware - there is no second
                     * one on the cabinet (platform.h's channel list), so
                     * these stay 1P's. */
                    if (ev[i].channel == EZ_IN_EFFECT4)      sd =  25;
                    else if (ev[i].channel == EZ_IN_EFFECT3) sd = -25;
                    else if (start_held[0]) {
                        if (ev[i].channel == EZ_IN_SCRATCH_UP)        sd = 1;
                        else if (ev[i].channel == EZ_IN_SCRATCH_DOWN) sd = -1;
                        else if (ev[i].channel == EZ_IN_KEY4)         sd = 10;
                        else if (ev[i].channel == EZ_IN_KEY2)         sd = -10;
                    }
                    /* AND 2P'S OWN, off 2P's own bank. Checked second so a
                     * 1P gesture is never reattributed; the two banks are
                     * disjoint channels, so nothing can match both. */
                    if (sd == 0 && duo && start_held[1]) {
                        if (ev[i].channel == EZ_IN_P2_SCRATCH_UP)        sd = 1;
                        else if (ev[i].channel == EZ_IN_P2_SCRATCH_DOWN) sd = -1;
                        else if (ev[i].channel == EZ_IN_P2_KEY4)         sd = 10;
                        else if (ev[i].channel == EZ_IN_P2_KEY2)         sd = -10;
                        if (sd != 0)
                            side = 1;
                    }
                }
                if (sd != 0 && side == 1) {
                    /* 2P's dial, and turning it SPLITS the field if it was
                     * not split already - the decision is not only made at
                     * load time, because this is exactly the moment a player
                     * asks for their own speed. */
                    int li;

                    /* UNLESS THERE IS NOTHING TO SPLIT. With one field 2P has
                     * no scroll of their own, and the one thing this must not
                     * do is fall through and turn 1P's dial instead - which is
                     * what a single shared flag used to do. So the gesture is
                     * dropped, not redirected. */
                    if (!duo)
                        continue;

                    live_pct2 = ez2_speed_step_by(live_pct2, sd);
                    if (live_pct2 != live_pct && !g_scroll_split) {
                        for (li = 0; li < EZ2_MAX_LANES; li++)
                            g_lane_player[li] =
                                (unsigned char)(lane_player[li] ? 1 : 0);
                        g_scroll_split = 1;
                    }
                    continue;
                }
                if (sd != 0) {
                    live_pct = ez2_speed_step_by(live_pct, sd);
                    /* The rate EASES to the new dial - the panels chase it a
                     * tenth of the gap per tick rather than jumping. Nothing
                     * to do here but move the dial; the frame loop's
                     * ez2_scroll_tick does the rest. */
                    fx_stamp(&fx, (int)(chart.bpm + 0.5f), live_pct,
                             ez2_scroll_bpm((int)(chart.bpm + 0.5f),
                                            live_pct));
                    fx.frame = 0;
                    continue;
                }
            }
            if (start_held[0] &&
                (ev[i].channel == EZ_IN_SCRATCH_UP ||
                 ev[i].channel == EZ_IN_SCRATCH_DOWN ||
                 ev[i].channel == EZ_IN_KEY2 || ev[i].channel == EZ_IN_KEY4))
                continue;   /* held START makes these the dial, not hits */
            if (start_held[1] &&
                (ev[i].channel == EZ_IN_P2_SCRATCH_UP ||
                 ev[i].channel == EZ_IN_P2_SCRATCH_DOWN ||
                 ev[i].channel == EZ_IN_P2_KEY2 ||
                 ev[i].channel == EZ_IN_P2_KEY4))
                continue;   /* and the same for 2P, on 2P's own bank */
            switch (ev[i].channel) {
            case EZ_IN_KEY1: case EZ_IN_KEY2: case EZ_IN_KEY3:
            case EZ_IN_KEY4: case EZ_IN_KEY5:
                lane = ev[i].channel - EZ_IN_KEY1;
                break;
            case EZ_IN_KEY6: lane = 5; break;
            case EZ_IN_KEY7: lane = 6; break;
            case EZ_IN_SCRATCH_UP: case EZ_IN_SCRATCH_DOWN:
                lane = lane_count - 2; break;
            case EZ_IN_PEDAL:
                lane = lane_count - 1; break;
            default: break;
            }
            /* With a descriptor, the map is DATA: translate the seam's channel
             * to the game's own and let the .gds say which lane it drives.
             * Both scratch directions resolve to the one turntable lane
             * because the file gives that entry two keys. */
            if (gds_ok) {
                int gk = gds_key_for_channel(ev[i].channel);
                int gl = (gk >= 0) ? ez2_gds_lane_for_key(&gds, 0, gk) : -1;
                if (gl >= 0)
                    lane = gl;
            }
            if (lane < 0 || lane >= lane_count)
                continue;
            lane_down[lane] = ev[i].down;
            /* NOTHING JUDGES AND NOTHING SOUNDS while the count runs -
             * update2 @0x4249e0 returns before any of it. Hammering the keys
             * over the countdown must not spend the notes waiting behind
             * it. */
            if (counting)
                continue;
            if (!ev[i].down || auto_play)
                continue;
            /* IN EZ2CATCH A KEY IS NOT A NOTE. m46d360 @0x46d360 reads keys
             * 0xa / 0xc / 0xe only as a 0.8 / 1.2 / 1.5 scale on the
             * paddle's speed WHILE HELD, and nothing in the mode hands a
             * press to the judge or to a channel - the catching is done by
             * the paddle covering a lane. So no keysound and no judgement
             * here, which is the reported "pressing keys triggers sounds
             * when it should not". */
            if (catch_mode)
                continue;

            /* --- SCRATCHMIX IS A FRET-AND-STRUM GAME -------------------
             *
             * GFMainGameDirector::m45d200 @0x45d200 is the mode's own input
             * scanner and it is not a keys game at all. Two roles:
             *
             *   the TURNTABLE is the STRUM. Codes 0x0f/0x10 (and 0x17/0x18
             *   for side two) are read as a pair and drive `pick`, with a
             *   latch that counts up while held and expires past six frames;
             *   the entry is marked on the judge (`setF0(lane, 1)`) and
             *   never judged as a lane of its own.
             *
             *   the FIVE KEYS are FRETS, and alone they do nothing. The arm
             *   forces a held fret's state to 1 whenever no strum is latched
             *   (`if (bx[0] == 0 && bx[2] == 0) st = 1;`) - so it never
             *   CHANGES, and the dispatcher below it only fires on a change.
             *   A press reaches the player exactly when a fresh strum lands
             *   with the fret held: `if (pick == 2) if (st == 2) if (bx[0] >
             *   0 || bx[2] > 0) handleEvent(i, 1)` - kind 1, judgePress
             *   (PlayerRecord::handleEvent @0x466da0).
             *
             * The shipped charts agree: ScratchMix's five Lines carry every
             * note, its turntable and pedal tracks are EMPTY, and there is
             * not one hold in them - the "hold" is the fret key in your hand
             * while you scratch.
             *
             * So the fret's own press sounds nothing and judges nothing; the
             * strum below does both, for every fret held at that moment. */
            nfire = 0;
            if (scratch_mode) {
                int strum = (ev[i].channel == EZ_IN_SCRATCH_UP ||
                             ev[i].channel == EZ_IN_SCRATCH_DOWN ||
                             ev[i].channel == EZ_IN_P2_SCRATCH_UP ||
                             ev[i].channel == EZ_IN_P2_SCRATCH_DOWN);

                if (strum) {
                    /* The strum: arm the latch, then play and judge every
                     * fret already down. The turntable's own lane carries no
                     * notes and is not judged here. */
                    int L;
                    /* The PEDAL is not a fret. m45d200's arm excludes codes
                     * 0x11 and 0x19 outright (`code != 0x11 && code != 0x19`)
                     * - they are the effector chord in race mode - and the
                     * shipped charts put nothing on that lane anyway, so
                     * firing it would only sound a note that is not there. */
                    int pedal = gds_ok
                              ? ez2_gds_lane_for_key(&gds, 0, EZ2_GDS_PEDAL)
                              : -1;

                    strum_until = now + STRUM_WINDOW_MS;
                    for (L = 0; L < lane_count && nfire < EZ2_MAX_LANES; L++)
                        if (L != lane && L != pedal && lane_down[L])
                            fire[nfire++] = L;
                } else if (ev[i].channel == EZ_IN_PEDAL ||
                           ev[i].channel == EZ_IN_P2_PEDAL) {
                    continue;   /* not a fret - see the strum arm above */
                } else if (strum_until >= 0.0 && now <= strum_until) {
                    /* A fret pressed INSIDE the latch still counts - it stays
                     * up for six frames after the scratch, so fretting a
                     * moment late is a hit rather than a miss. */
                    fire[nfire++] = lane;
                } else {
                    continue;   /* a fret alone is silent and unjudged */
                }
            } else {
                fire[nfire++] = lane;
            }

            /* THE KEYSOUND FIRES FIRST, and unconditionally - reseedLane
             * @0x40ffa0 has no window, so a press between notes still
             * sounds the nearer neighbour. Judgement is a separate
             * question, decided below.
             *
             * ON THIS LANE'S OWN CHANNEL, in reseedLane's own order: bind
             * the record's sample (m40fbf0), then its volume, then its pan,
             * then retrigger (m40f520). Two lanes carrying the same sample
             * at opposite pans are then two voices rather than one fought
             * over, which is what 11stargazer's paired long notes need. */
            for (fi = 0; fi < nfire; fi++) {
              int lane = fire[fi];
              {
                int k = keysound_pick(lane, now);
                EzSound *src = (k >= 0 && g_notes[k].key_index < EZ2_EZI_SLOTS)
                             ? g_samples[g_notes[k].key_index] : 0;
                EzSound *v = (lane < EZ2_MAX_LANES) ? g_lane_voice[lane] : 0;

                if (src && v && ezSoundChannelBind(v, src)) {
                    ezSoundVolume(v, ez2_ds_level(EZ2_MIX_UNITY, EZ2_MIX_UNITY,
                                                  EZ2_MIX_UNITY,
                                                  g_notes[k].velocity));
                    ezSoundPan(v, ez2_ds_pan(EZ2_PAN_CENTRE, g_notes[k].pan));
                    ezSoundStop(v);
                    ezSoundPlay(v, 0);
                }
            }

            /* The nearest unjudged note in this lane. */
            {
                /* JUDGE AT THE KEY'S OWN EDGE, not at the frame that noticed
                 * it. The events have carried an SDL timestamp since the
                 * input layer was written - `ezInputEvents - timestamped
                 * press/release EVENTS. What judgement needs, because a
                 * level polled once a frame cannot resolve a 6 ms window at
                 * 16.7 ms of granularity' - and judgement then threw it away
                 * and used the frame clock, so every press carried 0..16.7 ms
                 * of delay, all of it LATE, averaging about 8.
                 *
                 * The event's timestamp is on SDL's tick clock and `now` is
                 * on the AUDIO clock, so the two cannot be compared directly;
                 * what transfers is the event's AGE, which both clocks
                 * measure in real milliseconds.
                 *
                 * ../../docs/judge-timing.md describes this exactly: the
                 * original stamps a press with the song clock AT PROCESSING
                 * TIME minus a fixed 5 ticks, "sized like the average
                 * frame-sampling delay (~8 ms) - the devs compensated the
                 * input path's mean latency", and says a backdating patch is
                 * "both meaningful and cleanly implementable". This is that
                 * patch. The original's -5 is deliberately NOT also applied:
                 * it exists to cancel the very delay this removes, and doing
                 * both would bias every press early instead of late. */
                double press = now;
                unsigned int age = ezTimeMs() - ev[i].time_ms;

                if (age <= 200u) {              /* a sane, positive age */
                    press = now - (double)age;
                    age_n++;
                    age_sum += age;
                    if (age > age_max)
                        age_max = age;
                }
                int best = -1;
                double best_dt = 1e9;

                for (j = 0; j < g_note_count; j++) {
                    PlayNote *p = &g_notes[j];
                    double dt, win;
                    if (p->judged || p->lane != lane)
                        continue;
                    dt = press - p->time_ms;
                    /* The early exit uses the chart's widest possible window;
                     * candidacy uses this note's own, because a tick is worth
                     * a different number of milliseconds at every BPM. */
                    if (dt < -miss_window_ms) break;        /* sorted by time */
                    win = (double)ini.miss_ticks * p->tick_ms_size;
                    if (dt > win || dt < -win) continue;
                    if (dt < 0 ? -dt : dt) {
                        double a = dt < 0 ? -dt : dt;
                        if (a < best_dt) { best_dt = a; best = j; }
                    } else { best_dt = 0; best = j; }
                }
                if (best >= 0) {
                    ez2_judgement v = ez2_judge(
                        (press - g_notes[best].time_ms) / g_notes[best].tick_ms_size,
                        &ini);
                    if (v != EZ2_J_NONE) {
                        g_notes[best].judged = 1;
                        if (v != EZ2_J_MISS && g_notes[best].hold_ticks) {
                            /* The head commits like a tap and the hold
                             * starts: instalments then pay while held and
                             * FAIL while released - see ez2/score.h. */
                            ez2_score_hold_press(duo && lane_player[lane] ? &sc2 : &sc, lane, v,
                                                 g_notes[best].hold_ticks + 6,
                                                 g_notes[best].tick,
                                                 g_notes[best].kind,
                                                 chart.ticks_per_measure, &ini);
                        } else {
                            ez2_score_apply(duo && lane_player[lane] ? &sc2 : &sc, v, &ini);
                        }
                        ez2_skin_on_judge(g_skin, v, lane,
                                          press < g_notes[best].time_ms ? 1 : 0);
                        last_judge = ez2_judgement_name(v);
                        last_judge_at = now;
                    }
                }
              }
            }
        }

        /* --- notes that aged out, and auto-play --- */
        for (j = 0; j < g_note_count; j++) {
            PlayNote *p = &g_notes[j];
            if (p->judged)
                continue;
            if (auto_play || catch_mode) {
                if (now < p->time_ms)
                    break;                       /* sorted */
                /* CATCH JUDGES BY POSITION. m46d360 sets each lane's
                 * JudgeLane flag from whether the paddle covers it, and
                 * `tick() @0x426ab0 then grades every hit 5 AT ITS START
                 * with no input at all` (include/judge.h) - so a note on an
                 * open lane is caught and one on a closed lane is not. */
                if (catch_mode && !auto_play &&
                    (p->lane >= EZ2_MAX_LANES || !paddle_open[p->lane])) {
                    p->judged = 1;
                    ez2_score_apply(duo && lane_player[p->lane] ? &sc2 : &sc,
                                    EZ2_JUDGE_UNHIT, &ini);
                    ez2_skin_on_judge(g_skin, EZ2_JUDGE_UNHIT, p->lane, -1);
                    last_judge = "MISS";
                    last_judge_at = now;
                    continue;
                }
                p->judged = 1;
                /* A CAUGHT NOTE SOUNDS. In the keys modes the keysound rides
                 * the PRESS (reseedLane @0x40ffa0, above); EZ2Catch has no
                 * press - the paddle covering the lane is the hit - so
                 * nothing here ever bound a sample and the fruit landed in
                 * silence. The notes ARE the song's keysounds, so the whole
                 * melody went missing.
                 *
                 * Same idiom as the press path, on the note's own lane
                 * channel: bind (m40fbf0), volume, pan, retrigger (m40f520).
                 * Autoplay already sounds notes through its own path, so
                 * this is the catch case only. */
                if (catch_mode && !auto_play && p->lane < EZ2_MAX_LANES &&
                    p->key_index < EZ2_EZI_SLOTS) {
                    EzSound *src = g_samples[p->key_index];
                    EzSound *v   = g_lane_voice[p->lane];

                    if (src && v && ezSoundChannelBind(v, src)) {
                        ezSoundVolume(v, ez2_ds_level(EZ2_MIX_UNITY,
                                                      EZ2_MIX_UNITY,
                                                      EZ2_MIX_UNITY,
                                                      p->velocity));
                        ezSoundPan(v, ez2_ds_pan(EZ2_PAN_CENTRE, p->pan));
                        ezSoundStop(v);
                        ezSoundPlay(v, 0);
                    }
                }
                if (p->hold_ticks)
                    ez2_score_hold_press(duo && lane_player[p->lane] ? &sc2 : &sc, p->lane, EZ2_J_KOOL,
                                         p->hold_ticks + 6, p->tick, p->kind,
                                         chart.ticks_per_measure, &ini);
                else
                    ez2_score_apply(duo && lane_player[p->lane] ? &sc2 : &sc, EZ2_J_KOOL, &ini);
                ez2_skin_on_judge(g_skin, EZ2_J_KOOL, p->lane, -1);
                last_judge = "KOOL";
                last_judge_at = now;
            } else if (now - p->time_ms > (double)ini.miss_ticks * p->tick_ms_size) {
                p->judged = 1;
                if (p->hold_ticks) {
                    /* An unhit hold starts its hold at MISS (the game's
                     * expiry scan goes through the press commit): the
                     * remaining instalments tick out as MISSes while the
                     * key stays up, and holding it late recovers GOOD. */
                    ez2_score_hold_press(duo && lane_player[p->lane] ? &sc2 : &sc, p->lane, EZ2_JUDGE_UNHIT,
                                         p->hold_ticks + 6, p->tick, p->kind,
                                         chart.ticks_per_measure, &ini);
                    ez2_score_hold_set_held(duo && lane_player[p->lane] ? &sc2 : &sc, p->lane, lane_down[p->lane]);
                } else {
                    ez2_score_apply(duo && lane_player[p->lane] ? &sc2 : &sc, EZ2_JUDGE_UNHIT, &ini);
                }
                ez2_skin_on_judge(g_skin, EZ2_JUDGE_UNHIT, p->lane, -1);
                last_judge = "MISS";
                last_judge_at = now;
            } else {
                break;                           /* sorted */
            }
            /* AUTOPLAY ALONE SOUNDS A NOTE ON SCHEDULE. The option gives
             * the player's handles kind 2, which puts them back inside
             * applyEvent's `!= 1` gate and lets the song clock play them -
             * that IS what autoplay is. A MISS sounds nothing: the walk
             * skipped the note and no press reseeded it. The port used to
             * sound both, on the reasoning that "the notes ARE the music,
             * so a missed note must not silence the song" - which is true
             * of the auto lanes, and they are handled above. */
            if (auto_play) {
                EzSound *s = (p->key_index < EZ2_EZI_SLOTS)
                           ? g_samples[p->key_index] : 0;
                if (s) {
                    /* The matched setters' arithmetic, not a float paraphrase
                     * of it - two truncating integer divisions in order. The
                     * paraphrase was one lsb low across most of the range;
                     * port/oracle checks this against @0x40f4a0 / @0x40f550
                     * themselves. Unity mix: the port has no per-lane mixer. */
                    ezSoundVolume(s, ez2_ds_level(EZ2_MIX_UNITY, EZ2_MIX_UNITY,
                                                  EZ2_MIX_UNITY, p->velocity));
                    ezSoundPan(s, ez2_ds_pan(EZ2_PAN_CENTRE, p->pan));
                    ezSoundPlay(s, 0);
                }
            }
        }

        /* The key state feeds the hold machine: a held lane pumps its
         * instalments at the head's grade, a released one ticks the rest
         * out as FAILs. AUTOPLAY never lets go, so it keeps every one - which
         * is what makes its max combo the chart's full total and lets
         * AUTOPLAY PERFECT stay a real check. The clock is the song's own,
         * in chart ticks, as the game runs it. */
        if (!auto_play)
            for (i = 0; i < lane_count; i++)
                ez2_score_hold_set_held(duo && lane_player[i] ? &sc2 : &sc, i, lane_down[i]);

        /* THE PADDLE. m46d360 @0x46d360, per side:
         *
         *   stR = getState(0x10)   the turntable one way
         *   stL = getState(0x0f)   and the other
         *   v = delta, scaled 0.8 / 1.2 / 1.5 by keys 0xa / 0xc / 0xe HELD
         *       (B1 / B3 / B5 - which is the whole of what those keys do in
         *       this mode, and why they must not sound a note)
         *   v = (5 > v) ? v*v*6 : v*30            going right
         *   v = (v > -5) ? v*v*-6 : v*30          going left
         *   x = paddle +/- v, clamped to [0, (lanes-1)*width - half]
         *
         * A cabinet feeds `delta` from a real turntable; a keyboard has one
         * bit, so a held key is a steady delta - a feel constant, not a
         * reading (NEEDS-OWNER item D.2). A delta of 1 gave 6 px a frame,
         * which the owner played and called a bit too fast (2026-09-03),
         * so the key now feeds sqrt(0.5): half the speed, 3 px a frame,
         * through the same curve so B1/B3/B5 still scale it. */
        if (catch_mode && lane_count > 0) {
            float width = (float)ez2_skin_lane_width(g_skin, lane_count);
            float v = 0.0f, hi;
            int li;

            if (ezInputDown(EZ_IN_SCRATCH_DOWN) || ezInputDown(EZ_IN_SCRATCH_UP)) {
                v = 0.70710678f;
                if (ezInputDown(EZ_IN_KEY1)) v *= 0.8f;
                if (ezInputDown(EZ_IN_KEY3)) v *= 1.2f;
                if (ezInputDown(EZ_IN_KEY5)) v *= 1.5f;
                if (ezInputDown(EZ_IN_SCRATCH_DOWN))
                    v = (5.0f > v) ? v * v * 6.0f : v * 30.0f;
                else
                    v = -((5.0f > v) ? v * v * 6.0f : v * 30.0f);
            }
            hi = (float)(lane_count - 1) * width - paddle_half;
            paddle_x += v;
            if (paddle_x > hi) paddle_x = hi;
            else if (0.0f > paddle_x) paddle_x = 0.0f;

            /* `x > lo - half && lo + width > x` - m46d360's own predicate,
             * lane by lane. An open lane catches; a closed one does not. */
            for (li = 0; li < lane_count && li < EZ2_MAX_LANES; li++) {
                float lo = (float)li * width;

                paddle_open[li] = (paddle_x > lo - paddle_half &&
                                   lo + width > paddle_x);
            }
            g_catch_paddle = 1;
            g_paddle_x = paddle_x;
            g_paddle_half = paddle_half;
            memcpy(g_paddle_open, paddle_open, sizeof g_paddle_open);
        }

        /* THE HELD NOTE'S EFFECT LOOPS. It is not one burst for the whole
         * hold: the pump pays an instalment every beat-division and each one
         * runs the press flash through the slot's sink - "the sink is paid
         * one note at that grade, the effect is drawn through the track sink
         * at +0x3cc" (src/holdtick.cpp). TrackSink::m42d370 @0x42d370 then
         * puts that lane's bomb frame back to 0:
         *
         *     (a quoted block of the reconstruction is left out of this copy)
         *
         * so a hold flashes once per instalment for as long as it is held.
         * Watching each lane's `owed` fall is the same event: score.h keeps
         * that counter per lane precisely so a HUD can flash per instalment
         * "the way the pump's effect draw (@0x42d370, trailing 1) does". */
        {
            int ndown = 0;

            for (i = 0; i < lane_count; i++)
                if (lane_down[i])
                    ndown++;
            if (ndown > held_peak)
                held_peak = ndown;
        }
        for (i = 0; i < lane_count && i < 24; i++) {
            const ez2_score *ls = (duo && lane_player[i]) ? &sc2 : &sc;
            long owed = ls->holds[i].owed;

            if (ls->holds[i].active && !ls->holds[i].held && hold_owed[i] > 0)
                hold_broken++;

            if (ls->holds[i].active && owed < hold_owed[i])
                /* THROUGH THE CONVERTER. holds[].grade is the GAME's
                 * numbering - 5 is KOOL - and ez2_judgement's 5 is MISS, so
                 * casting it straight across showed a MISS plate for every
                 * instalment of a perfectly-held note while the scorer,
                 * which does go through port_grade, stayed correct. That is
                 * the "loads of misses during long notes, but the combo
                 * never drops and the tally says two". */
                ez2_skin_on_judge(g_skin,
                                  ez2_score_judgement_of(ls->holds[i].grade),
                                  i, -1);
            hold_owed[i] = ls->holds[i].active ? owed : 0;
        }
        {
            long paid = sc.hold_paid;
            ez2_score_hold_advance(&sc, ez2_tempo_tick_at_ms(&g_tempo,
                                                              now - LEAD_IN_MS,
                                                              chart.ticks_per_measure),
                                   &ini);
            if (duo)
                ez2_score_hold_advance(&sc2, ez2_tempo_tick_at_ms(&g_tempo,
                                                              now - LEAD_IN_MS,
                                                              chart.ticks_per_measure),
                                   &ini);
            /* The pump draws a judgement per instalment; so does the HUD. */
            if (sc.hold_paid != paid) {
                last_judge = ez2_judgement_name(sc.last_hold_grade);
                last_judge_at = now;
                ez2_skin_on_judge(g_skin, sc.last_hold_grade, -1, -1);
            }
            /* The combo clip restarts on every change. */
            {
                static long shown_combo = -1;
                if (sc.combo != shown_combo) {
                    ez2_skin_on_combo(g_skin, sc.combo);
                    shown_combo = sc.combo;
                }
            }
        }

        /* Keys 8/9 fire on the edge OR every tick while held half a second
         * (`st == 2 || (st == 3 && heldFor(8) >= 500)`), outside the two
         * families above. */
        /* THE DISPLAY TIME. Under the late present the frame drawn now is
         * shown at the next refresh, a few milliseconds on; drawing the
         * field for THAT moment steps it exactly one refresh per frame,
         * which is what the original's per-vblank tick did on the CRT.
         * Judgement keeps `now`; only the picture is projected. */
        disp = (fast || counting) ? now : now + ezPresentEtaMs();

        {
            static double fx3_at = -1.0, fx4_at = -1.0;
            ez2_mode em = ez2_mode_from_name(o->mode_name);
            int start_any = start_held[0] || (duo && start_held[1]);
            int blocked = (em == EZ2_MODE_SPACE || em == EZ2_MODE_14RADIO) ||
                          ((em == EZ2_MODE_7STREET || em == EZ2_MODE_RADIO) &&
                           !start_any);
            int c;

            for (c = 0; c < 2; c++) {
                int ch = c ? EZ_IN_EFFECT4 : EZ_IN_EFFECT3;
                double *at = c ? &fx4_at : &fx3_at;

                if (ezInputDown(ch) && !counting) {
                    if (*at < 0.0)
                        *at = now;
                    else if (!blocked && now - *at >= 500.0 && dticks > 0) {
                        int t;

                        for (t = 0; t < dticks; t++)
                            live_pct = ez2_speed_step_by(live_pct, c ? 25 : -25);
                        fx_stamp(&fx, (int)(chart.bpm + 0.5f), live_pct,
                                 ez2_scroll_bpm((int)(chart.bpm + 0.5f), live_pct));
                        fx.frame = 0;
                    }
                } else {
                    *at = -1.0;
                }
            }
        }
        last_now = now;

        tick = (int)(now * 60.0 / 1000.0);
        dticks = tick - tick_prev;
        if (dticks < 0)
            dticks = 0;
        if (dticks > 60)
            dticks = 60;
        tick_prev = tick;

        /* THE GAUGE OVER, before the end-of-song gate: a stage that dies
         * does not reach its last note. In a TWO-UP game the ramp does not
         * run at all - update2 gates it `countListA() != 2` - and the sink's
         * own raise (checkBothPlayers @0x42e83e, which the oracle checks)
         * only fires when BOTH sides are down, so the port asks for both. */
        dead_ticks += dticks;
        if (dead_ramp < 0 && dead_ticks >= 50 &&
            (duo ? (sc.failed && sc2.failed) : sc.failed != 0))
            dead_ramp = 0;
        if (dead_ramp == 0 && dticks > 0 && snd_gaugeover) {
            ezSoundStop(snd_gaugeover);
            ezSoundPlay(snd_gaugeover, 0);
        }
        if (dead_ramp >= 0) {
            dead_ramp += dticks;
            gaugeover_frame += dticks;
        }
        if (dead_ramp > 120) {
            stage_failed = 1;
            running = 0;
        }

        if (now > end_ms) {
            /* m424830 @0x424830 -> ScrFader::m450420(2, 10): the frame
             * fades ten a tick from 0x100, 26 ticks, then the hand-over. */
            end_ramp += dticks;
            if (end_ramp >= 26)
                running = 0;
        }
        /* Behind everything, and on the chart's clock rather than the frame
         * loop's: the scene is authored against the song. */
        if (bga) {
            /* THE BACKGROUND FILLS THE CANVAS, and how is the one taste
             * decision in the layout - ../WIDESCREEN.md part 5 measured what
             * each costs. COVER scales it about the centre until it reaches
             * both edges (and crops 80px top and bottom at 854); NATIVE
             * leaves it 640x480 in the middle; BACKDROP is COVER with NATIVE
             * drawn over it, which is the only one that neither crops nor
             * zooms what you actually look at.
             *
             * The second pass is safe because ez2_bga_draw is a function of
             * the ABSOLUTE time it is handed - the video advances to a
             * timestamp, the scene picks a frame - so drawing the same
             * instant twice draws the same picture twice. */
            double at = (disp - LEAD_IN_MS) / 1000.0;
            int cw = SCREEN_W, ch = SCREEN_H, half;

            ezGetCanvas(&cw, &ch);
            half = (cw - SCREEN_W) / 2;

            if (g_layout.bga_mode == EZ2_BGA_COVER) {
                ezPushAnchor(EZ_ANCHOR_COVER);
                ez2_bga_draw(bga, at);
                ezPopAnchor();
            } else if (g_layout.bga_mode == EZ2_BGA_NATIVE || half <= 0) {
                ezPushAnchor(EZ_ANCHOR_CENTER);
                ez2_bga_draw(bga, at);
                ezPopAnchor();
            } else {
                /* BACKDROP: the scaled copy ONLY in the two gutter columns,
                 * then the native picture in the middle. The clip is what
                 * makes this work - a background is not opaque (its .str
                 * layers are alpha and additive), so an unclipped backdrop
                 * shows THROUGH the native copy and every sprite draws
                 * twice, offset and half-lit. That was the first attempt. */
                ezPushAnchor(EZ_ANCHOR_COVER);
                ezSetClipRect(0, 0, half, ch);
                ez2_bga_draw(bga, at);
                ezSetClipRect(half + SCREEN_W, 0, cw - half - SCREEN_W, ch);
                ez2_bga_draw(bga, at);
                ezClearClip();
                ezPopAnchor();

                ezPushAnchor(EZ_ANCHOR_CENTER);
                ez2_bga_draw(bga, at);
                ezPopAnchor();
            }
        }
        {
            /* The cursor, FRACTIONAL - a whole-tick cursor steps the field
             * 1.6px at a time. Then the chart's own multiplier catches up to
             * it and the live rate eases a tenth of the way, which is what
             * chaseKeysScrollRate does per panel tick. */
            now_tick = ez2_tempo_tick_at_ms_f(&g_tempo, disp - LEAD_IN_MS,
                                              g_tpm);
            /* update2 @0x4249e0: output 4 on for two thirds of every beat
             * (`f34c` = the 48-tick beat the sink's tempo query returns). */
            if (!counting)
                ez2_lights_beat(((int)now_tick % 48 + 48) % 48 < 32);
            scroll_mult_advance(now_tick);
            if (g_scroll_split)
                ez2_scroll_tick(&g_scroll[1],
                                ez2_scroll_target(live_pct2, g_chart_mult));
            ez2_scroll_tick(&g_scroll[0], ez2_scroll_target(live_pct,
                                                         g_chart_mult));
        }
        draw_playfield(lane_count, disp, now_tick, lane_down, &sc, &ini,
                       total_notes, last_judge, last_judge_at);

        /* The overlay, over the field the player is about to play on - which
         * is where BattleMode's charts draw, the director having drawn its
         * panels first. */
        if (counting) {
            ezPushAnchor(EZ_ANCHOR_CENTER);
            ez2_bga_clip_draw(ready_clip,
                              ready_frame < ready_total ? ready_frame
                                                        : ready_total - 1);
            ezPopAnchor();
        }

        /* The effector panel: the point chart draws every frame (it carries
         * the readouts), the main chart with it; while START is held the
         * charts park at frame 60 (update2's seek), otherwise the frame
         * runs on and the .str's own tail slides the panel away. */
        if (fx.main || fx.point) {
            if (start_held[0] && fx.frame >= 60)
                fx.frame = 60;
            /* It is the player's own panel, so it travels with the field. */
            ezPushAnchor(g_field_anchor);
            ez2_bga_clip_draw_at(fx.point, fx.frame, fx.x, fx.y);
            ez2_bga_clip_draw_at(fx.main, fx.frame, fx.x, fx.y);
            ezPopAnchor();
            if (fx.frame < 9999)
                fx.frame += dticks;      /* the clip is 60 fps: one frame a tick */
        }
        if (duo) {
            /* Player 2's book, compact - the shared field draws once and the
             * two sides keep separate score/gauge, as BattleMode's readouts
             * (g_rate1p/g_rate2p) imply on the cabinet. */
            /* THE BATTLE METER - m41c060 @0x41c060 transcribed: the target
             * deflection is the signed square root of the score difference
             * (f14 = 1P, f18 = 2P per the banner @0x41bca0), the step is
             * re-based whenever the target moves, each tick walks one degree
             * back toward it with a two-degree jitter alternating on the
             * phase, clamped to +/-135, and the needle draws additive at
             * (270, 238). */
            if (bt_needle) {
                int   bdiff = (int)(sc2.score - sc.score);
                float br = sqrtf((float)labs((long)bdiff));
                float bv = bdiff < 0 ? 0.0f - br : br, bj, bx;

                if (bv != bm_target) {
                    bm_step   = bv - bm_target;
                    bm_target = bv;
                    bm_base   = bv;
                }
                if (bm_phase) { bj =  2.0f; bm_phase = 0; }
                else          { bj = -2.0f; bm_phase = 1; }
                if (bm_step > 0.0f && bm_phase != 0) {
                    bm_step -= 1.0f;
                    bx = bm_base - bm_step;
                } else if (bm_step < 0.0f && bm_phase == 0) {
                    bm_step += 1.0f;
                    bx = bm_base - bm_step;
                } else
                    bx = bm_base;
                bx += bj;
                if (bx > 135.0f)       bx = 135.0f;
                else if (bx < -135.0f) bx = -135.0f;
                ezSetBlend(2, 2);                    /* ONE / ONE, additive */
                draw_texture_rot(bt_needle, 270.0f, 238.0f, 0.0f, 0.0f,
                                 bx, 0xffffffff);
                ezSetBlend(5, 6);
            }
            /* The winner banner - m41bca0's pick (1P ahead / 2P ahead /
             * tie); the original latches it into a layout cell whose place
             * battle_OBJ.str decides, so the position here is the port's. */
            {
                int w = sc.score > sc2.score ? 0
                      : sc.score < sc2.score ? 1 : 2;

                if (bt_win[w])
                    draw_texture(bt_win[w], 240.0f, 140.0f, 0.0f, 0.0f,
                                 0xffffffff);
            }
        }

        if (gaugeover_clip && dead_ramp >= 0 &&
            ez2_bga_clip_frames(gaugeover_clip) > 0) {
            int gn = ez2_bga_clip_frames(gaugeover_clip);

            ez2_bga_clip_draw(gaugeover_clip,
                              gaugeover_frame < gn ? gaugeover_frame : gn - 1);
        }
        /* The stage fades IN over 26 ticks: the director's ctor orders
         * `m450420(1, 10)` (src/maingame.cpp:965), a ScrFader stepping +10 a
         * tick from 0 to 0x100 - from the CTOR, so over the first 26 frames
         * of the READY hold, not of the song. (Counting `tick` here, which
         * is zero until the song starts, left the whole READY count behind
         * a black screen - the owner's 2026-09-03 report.) The ending ramps
         * with the end-of-round gate above. */
        if (entry_tick < 26)
            draw_fade(entry_tick * 10 > 255 ? 255 : entry_tick * 10);
        else if (end_ramp > 0)
            draw_fade(end_ramp * 10 >= 255 ? 0 : 255 - end_ramp * 10);

        /* No "SPEED %d%%" flash: the effector panel's own digits are the
         * game's only readout (SCREEN-AUDIT.md 5.11). */
        ezEndFrame();
        /* Capture the LAST frame, not the first: at frame 1 the lead-in has
         * not elapsed and the field is empty, which looks like a broken
         * renderer rather than a working one. */
        if (shot && frame_limit > 0 && frames == frame_limit - 1)
            printf("screenshot: %s\n", ezScreenShot(shot) ? "written" : "FAILED");
        ezPresent();
        frames++;
        if (frame_limit < 0 && !fast)
            ezSleepMs(1);
    }

    ezSetLatePresent(0);

    /* The stage is over: setFlags(0) and the three unroutes, which is what
     * MainGameDirector's teardown does (src/maingame.cpp, four sites). */
    lights_off();

    printf("  ---\n");
    printf("  %d frames, %.1f s of chart on the %s clock\n",
           frames, last_now / 1000.0,
           fast ? "virtual" : (use_wall ? "wall" : "audio"));
    printf("  KOOL %ld  COOL %ld  GOOD %ld  MISS %ld\n",
           sc.counts[EZ2_J_KOOL], sc.counts[EZ2_J_COOL],
           sc.counts[EZ2_J_GOOD], sc.counts[EZ2_J_MISS]);
    {
        /* In duo, player 1's book is judged against player 1's half - the
         * full total would understate both sides. */
        long t1 = duo ? total_notes - total_p2 : total_notes;

        printf("  max combo %ld, score %ld, rate %.2f%%, rank %s, gauge %.1f\n",
               sc.max_combo, sc.score, ez2_score_rate(&sc, t1),
               ez2_score_grade_name(&sc, ez2_score_grade(&sc, t1)),
               sc.gauge);
    }
    if (duo) {
        long t1 = total_notes - total_p2;

        printf("  P1 %ld / P2 %ld  (rates %.2f%% / %.2f%%)  %s\n",
               sc.score, sc2.score,
               ez2_score_rate(&sc, t1), ez2_score_rate(&sc2, total_p2),
               sc.score > sc2.score   ? "P1 WINS"
               : sc2.score > sc.score ? "P2 WINS" : "DRAW");
    }

    /* A machine-checkable verdict. An --auto run that reached the end of the
     * chart must have judged every note KOOL and scored exactly the maximum -
     * the same invariant test_score asserts, but through the whole loop. */
    if (auto_play && sc.counts[EZ2_J_KOOL] == total_notes && total_notes > 0 &&
        sc.score == ez2_score_max_for(ez2_score_model_of(&sc), total_notes))
        printf("AUTOPLAY PERFECT\n");

    /* RESULT -> SAVE. The last step of a session, and the first one the port
     * can take without a result screen: the chart's own top five is a
     * sixty-byte file beside the sounds, and finishing a chart is what writes
     * it. See ez2/ranking.h for the four functions that read the writer's
     * rules off the original.
     *
     * The mode name goes in as ez2_mode_name spells it (`5KeyMix`), which is
     * how BOTH of the binary's own tables spell it - the shipped files say
     * `5keyMix`, so some earlier build did not. Only a chart that has never
     * been finished can notice: ez2_ranking_path resolves an existing file
     * case-insensitively and writes back to whatever spelling it found. */
    rank_key = (o->rank_key && o->rank_key[0]) ? o->rank_key : id.stem;

    if (root && id.mode != EZ2_MODE_UNKNOWN && rank_key[0]) {
        ez2_ranking table;
        int place, k;

        if (save && !o->defer_rank) {
            place = ez2_ranking_submit(root, ez2_mode_name(id.mode), rank_key,
                                       (int)id.tier, player, (int)sc.score,
                                       &table);
        } else {
            /* The table is read, sorted (@0x450690 normalises every table
             * it opens) and the score PLACED against it without writing:
             * m456870 @0x456870's go/no-go for the name entry, and the
             * PLACE plate the result shows. The write waits for the name. */
            ez2_ranking_load(root, ez2_mode_name(id.mode), rank_key,
                             (int)id.tier, &table);
            ez2_ranking_sort(&table);
            place = save ? ez2_ranking_place(&table, (int)sc.score) : -1;
        }
        res->place = place;
        res->table = table;
        res->have_table = 1;
        snprintf(res->rank_key, sizeof res->rank_key, "%.63s", rank_key);
        res->rank_tier = (int)id.tier;
        res->order = o->opts[0].order;
        res->auto_assist = o->opts[0].auto_assist;

        if (save) {
            printf("  ---\n");
            if (place < 0)
                printf("  %ld does not make this chart's top five\n", sc.score);
            else
                printf("  placed %d of 5 as %s\n", place + 1, player);
            for (k = 0; k < EZ2_RANK_SLOTS; k++)
                printf("   %d %-8s %8d%s\n", k + 1, table.slots[k].name,
                       table.slots[k].score, k == place ? "  <-" : "");
        }
    } else if (save) {
        fprintf(stderr, "ez2play: --save needs --root and a chart whose name "
                        "gives a mode and a song\n");
    }

    if (age_n)
        printf("  input: %lu edges, mean %.1f ms behind the frame that "
               "judged them, worst %lu\n",
               age_n, (double)age_sum / (double)age_n, age_max);
    if (!auto_play)
        printf("  keys: %d lanes down at once at most (%ld hold frames with "
               "the key up)\n", held_peak, hold_broken);

    if (bga)
        ez2_bga_close(bga);
    fx_free(&fx);
    if (snd_gaugeover) { ezSoundStop(snd_gaugeover); ezSoundFree(snd_gaugeover); }
    ez2_bga_clip_free(gaugeover_clip);
    if (ready_clip) ez2_bga_clip_free(ready_clip);
    if (ready_a) { ezSoundStop(ready_a); ezSoundFree(ready_a); }
    if (ready_b) { ezSoundStop(ready_b); ezSoundFree(ready_b); }
    if (bt_needle) ezTextureFree(bt_needle);
    for (i = 0; i < 3; i++)
        if (bt_win[i]) ezTextureFree(bt_win[i]);
    ez2_chart_free(&chart);
    free(chart_bytes);
    free(ini_text);
    free(ezi_text);

    if (g_skin) { ez2_skin_free(g_skin); g_skin = 0; }

    /* CUT THE BACKING TRACK ON THE WAY OUT. reset_chart_state frees every
     * loaded sample, and ezSoundFree unregisters it from the mixer, so a
     * long auto-lane sample cannot outlive the stage. It was only called on
     * the way IN, so the backing kept playing under the result screen, under
     * the name entry, and on into the next song select - "forever", as
     * reported, because nothing else ever touched those handles.
     *
     * The game does the same thing at the same moment: KEZPlayer::stop
     * @0x40fad0 closes the gate, and drainQueue @0x40fd70 "drop the playing
     * flag and the gate, and stop every live target" when the walk runs off
     * the end of the chart. */
    reset_chart_state();
    res->stage_failed = stage_failed;
    res->sc          = sc;
    res->id          = id;
    res->total_notes = total_notes;
    res->quit        = quit;
    res->played      = 1;
    res->level       = ini.level;
    res->duo         = duo;
    res->sc2         = sc2;
    res->t1          = duo ? total_notes - total_p2 : total_notes;
    res->t2          = total_p2;
    return 0;
}


int main(int argc, char **argv)
{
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
    const char *p2_order_arg = 0;
    const char *song_arg = 0, *mode_arg = 0, *tier_arg = 0, *keys_path = 0;
    const char *songs_arg = 0, *import_arg = 0, *hd_arg = 0;
    const char *text_arg = 0, *lang_arg = 0;
    char root_here[1024];
    int  exe_found = 0;          /* discovered here, not named with --exe */
    char log_default[sizeof root_here + 32];
    const char *log_path = 0, *plugin_cmd = 0;
    char picked[1024];
    ez2_songdb db;
    /* -1 = ask the operator's EZ2AC.ini (UseBackground), which is what the
     * game does; --bga and --no-bga override it either way. */
    int select_mode = 0, have_db = 0, want_bga = -1, speed_index = -1;
    int test_menu = 0;
    int players = 1, black = 0, note_style = 0, list_audio = 0;
    /* -1 = "not named on the command line", so the settings file's value
     * stands. Every one of these has a row on the test menu's PORT SETTINGS
     * page; the flags are for a one-off run. */
    int wide = -1, bga_mode = -1, ui_mode = -1, fullscreen = -1;
    int pick_channel = 0;
    const char *order_arg = 0;
    int order_opt = EZ2_OPT_NONE, order_seed_set = 0;
    unsigned order_seed = 0;
    const char *course_arg = 0, *seed_arg = 0;
    ez2_stageini courses;
    const ez2_course *course = 0;
    int have_courses = 0;
    int i, rc;

    /* BEFORE THE ARGUMENTS ARE READ, because --p2-* writes into it. */
    ez2_player_opts_unset(&p2opts);

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--exe") == 0 && i + 1 < argc)        exe = argv[++i];
        else if (strcmp(argv[i], "--song") == 0 && i + 1 < argc) song_arg = argv[++i];
        else if (strcmp(argv[i], "--mode") == 0 && i + 1 < argc) mode_arg = argv[++i];
        else if (strcmp(argv[i], "--songs") == 0 && i + 1 < argc) songs_arg = argv[++i];
        else if (strcmp(argv[i], "--import") == 0 && i + 1 < argc) import_arg = argv[++i];
        else if (strcmp(argv[i], "--hd") == 0 && i + 1 < argc)     hd_arg = argv[++i];
        else if (strcmp(argv[i], "--text") == 0 && i + 1 < argc)   text_arg = argv[++i];
        else if (strcmp(argv[i], "--lang") == 0 && i + 1 < argc)   lang_arg = argv[++i];
        else if (strcmp(argv[i], "--tier") == 0 && i + 1 < argc) tier_arg = argv[++i];
        else if (strcmp(argv[i], "--root") == 0 && i + 1 < argc)  root = argv[++i];
        else if (strcmp(argv[i], "--speed") == 0 && i + 1 < argc) {
            double v = atof(argv[++i]);
            speed_pct = (int)(v < 50.0 ? v * 100.0 + 0.5 : v + 0.5);
        }
        else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) frame_limit = atoi(argv[++i]);
        else if (strcmp(argv[i], "--shot") == 0 && i + 1 < argc)  shot = argv[++i];
        else if (strcmp(argv[i], "--shot-skip") == 0 && i + 1 < argc)
            g_shot_skip = atoi(argv[++i]);
        else if (strcmp(argv[i], "--screen") == 0 && i + 1 < argc)
            g_screen_want = argv[++i];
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
        else if (strcmp(argv[i], "--fast") == 0)                  fast = g_pace_fast = 1;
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
        else if (strcmp(argv[i], "--order-seed") == 0 && i + 1 < argc) {
            order_seed = (unsigned)strtoul(argv[++i], 0, 0);
            order_seed_set = 1;
        }
        else if (strcmp(argv[i], "--keys") == 0 && i + 1 < argc)  keys_path = argv[++i];
        else if (strcmp(argv[i], "--log") == 0 && i + 1 < argc)   log_path = argv[++i];
        else if (strcmp(argv[i], "--plugin") == 0 && i + 1 < argc) plugin_cmd = argv[++i];
        else if (strcmp(argv[i], "--p2-note-style") == 0 && i + 1 < argc)
            p2opts.note_style = atoi(argv[++i]);
        else if (strcmp(argv[i], "--p2-order") == 0 && i + 1 < argc)
            p2_order_arg = argv[++i];
        else if (strcmp(argv[i], "--p2-black") == 0)
            p2opts.black = 1;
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
    /* THE HD PACK: --hd DIR, else `hd/` beside the executable when it exists
     * (UPSCALING.md route C; tools/hdpack.py builds one). Never required,
     * never replacing the game's files. */
    {
        char hd[1024], probe[1024];

        if (hd_arg)
            snprintf(hd, sizeof hd, "%s", hd_arg);
        else
            snprintf(hd, sizeof hd, "%s/hd", g_exe_dir[0] ? g_exe_dir : ".");
        if (hd_arg || ez2_vfs_subdirs(hd, probe, sizeof probe, 1) > 0) {
            ezHdPackSet(hd);
            printf("hd pack: %s\n", hd);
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
        if (!text_arg || strcmp(text_arg, "none") != 0)
            n = ez2_textspec_load(g_text_dir, lang);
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
        if (songs_dir[0]) {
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
              "  --log FILE  a copy of what it says, on disk. Automatic when\n"
              "              run from a data folder - nobody watches a console\n"
              "              on a cabinet - and off otherwise.\n"
              "  --bga / --no-bga override the operator ini's UseBackground\n"
              "  --test        opens the operator test menu (or press TEST, F1)\n"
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
              "  --speed N     the dial: a percent (50..999) or a multiplier under 50\n"
              "  --p2-speed N / --p2-note-style N / --p2-order OPT / "
              "--p2-black\n"
              "                player two's OWN set, in a two-player "
              "credit. Anything\n"
              "                not named here follows 1P, so a credit "
              "that names none\n"
              "                of them plays exactly as it did before "
              "they existed.\n"
              "                The port draws ONE field today, so it "
              "says which of\n"
              "                these it cannot honour yet rather than "
              "ignoring them.\n"
              "  --speed-index 0..20 is CV2Mix's own index (0.25x..5.25x)\n"
              "  --order OPT sets the note order: RANDOM SRANDOM PS FR "
              "MRANDOM HRANDOM MIRROR MIRROR_A KEY SP\n"
              "  --order-seed N fixes the shuffle so a run repeats\n"
              "  the four below live in ~/.config/ez2port/settings.ini and "
              "on the TEST MENU's\n"
              "  PORT SETTINGS page; a flag here overrides the file for one "
              "run\n"
              "  --wide N      0 = 640x480, 1 = 854x480 16:9 anchored, "
              "2 = 4:3 in a 1440x1080 window\n"
              "  --fullscreen / --windowed\n"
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
    if (root)
        ezSetAssetRoot(root);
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
    if (plugin_cmd && plugin_cmd[0] && ezPluginStart(plugin_cmd)) {
        char line[512];

        char ver[64];
        snprintf(ver, sizeof ver, "ez2play build %d%s%s%s", EZ2PORT_BUILD,
                 EZ2PORT_GIT[0] ? " " : "", EZ2PORT_GIT, EZ2PORT_DIRTY);
        if (ez2_plugin_msg_hello(line, sizeof line, ver))
            ezPluginSend(line);
    }

    ezAudioBackend(g_cfg.audio, g_cfg.audio_device);
    ezAudioMasterVolume(g_cfg.volume);
    ezSetVsync(g_cfg.vsync);
    ezInputDebounce(g_cfg.debounce);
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
     * pulse is what makes START live - the cabinet's own rule. */
    ez2_credit_init(&g_credit,
                    ez2_operator_ini_int(root, exe, "CreditCoins", 0),
                    read_bookkeeping_coins(root));
    /* SEED THE FREE-PLAY LATCH. A cabinet's counter has been pulsed at
     * least once in its life and its bookkeeping file remembers it, so on
     * the cabinet START simply works at need == 0. A PC tree has no such
     * file, and the owner found START dead until SERVICE (F2) was pressed
     * once (2026-09-03). So with no bookkeeping and free play configured
     * the latch starts closed, as it is on any machine that has ever seen a
     * coin; a coin-mode operator keeps the real rule. */
    if (g_credit.need == 0 && g_credit.have == 0)
        g_credit.have = 1;
    {
        char vpath[2048];

        if (ez2_vfs_resolve(root, "system\\title\\common\\version.ini",
                            vpath, sizeof vpath))
            g_game_version = ez2_ini_int_at(vpath, exe, "GameVersion", 0);
        if (EZ2PORT_BUILD > 0)          /* the result's ver.str shows the build too */
            g_game_version = EZ2PORT_BUILD;
    }
    g_adv_sound = ez2_operator_ini_int(root, exe, "AdvSound", 1);

    /* EZ2_NAME_DEMO=<score> runs the name entry on its own for the --mode
     * given, with that session score - the screen is otherwise only
     * reachable through a played stage, which a headless check cannot type
     * through (this is how the ranking column behind the frame was
     * verified, 2026-09-03). */
    if (getenv("EZ2_NAME_DEMO") && root) {
        char nm[EZ2_RANK_NAME + 1] = "ROGA";

        run_name_entry(root, mode_arg ? mode_arg : "5KeyMix", nm, sizeof nm,
                       atol(getenv("EZ2_NAME_DEMO")), frame_limit, shot);
        ezPlatformShutdown();
        return 0;
    }
    if (test_menu) {
        ez2_credit_enter_test(&g_credit);
        run_test_menu(root, exe, 0, frame_limit, shot);
        ez2_credit_leave_test(&g_credit);
        credit_plate_free();
        timefont_free();
        ezPlatformShutdown();
        ezLogClose();
        return 0;
    }

    {
        PlayOpts o;
        PlayResult res;

        o.exe = exe; o.root = root; o.chart_path = chart_path;
        o.shot = shot; o.player = player; o.rank_key = 0; o.bga = want_bga;
        o.auto_play = auto_play; o.fast = fast; o.save = save;
        o.frame_limit = frame_limit;
        o.players = players;
        o.mode_name = mode_arg;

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
        o.opts[0].black          = black;
        o.opts[1] = p2opts;

        if (!select_mode) {
            reset_chart_state();
            rc = play_chart(&o, &res);
        } else {
          /* THE ARCADE LOOP. With --mode the old contract holds: one session
           * in that mode. Without it, the flow is the cabinet's own - title,
           * mode select, session, and back to the title - with the chosen
           * mode's tables loaded per round. */
          int warned = 0;

          for (;;) {
            const char *smode = mode_arg;
            char mode_buf[24];

            if (!mode_arg) {
                int titled;

                /* Once per process, before the first title: runGame's
                 * `if (m_f18 == 1)` round (ez2acapp.cpp:163). */
                if (!warned) {
                    warned = 1;
                    if (!run_warning(root, auto_play ? 60 : frame_limit, shot))
                        break;
                }
                g_p2_join = 0;   /* each credit starts one-player; the title seats a second */
                g_seat = 0;
                ezInputSeat(0);
                titled = run_title(root, exe, shot, auto_play, fast);
                ezInputSeat(g_seat);     /* the credit's side, for every screen after the title */

                if (g_title_probe) {
                    rc = 0;
                    break;
                }
                if (!titled)
                    break;
                if (titled == 2) {
                    /* runGame's `code == 2`: the test screen, then a new
                     * title round. */
                    ez2_credit_enter_test(&g_credit);
                    run_test_menu(root, exe, 0, auto_play ? 60 : frame_limit,
                                  shot);
                    ez2_credit_leave_test(&g_credit);
                    continue;
                }
                if (titled == 3) {
                    /* `code == 3`: WarningShort, then a new title round. */
                    if (!run_warning_short(root, auto_play ? 60 : frame_limit,
                                           shot))
                        break;
                    continue;
                }
                g_credit.total_play += 1;    /* g_totalPlay++ (runGame) */
                if (!run_mode_select(root, mode_buf, sizeof mode_buf, shot,
                                     auto_play))
                    break;
                smode = mode_buf;

                have_db = 0;
                have_courses = 0;
                course = 0;
                if (ez2_songdb_open_for_mode(root, smode, exe, &db) ==
                    EZ2_SONGDB_OK) {
                    order_by_allsong(root, smode, exe, &db);
                    have_db = 1;
                } else if (ez2_stageini_load(root, smode, exe, &courses) ==
                               EZ2_STAGEINI_OK && courses.count > 0) {
                    /* A radio mode: the CHANNEL SELECT picks the course -
                     * the game's own step between the mode wheel and the
                     * stages. Backing out returns to the title. */
                    have_courses = 1;
                    course = 0;
                    if (!run_channel_select(root, smode, &courses, &course,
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
            ez2_song_chart pick;

            /* The deferred channel pick from the --mode path - the renderer
             * exists now. */
            if (pick_channel && have_courses) {
                const ez2_course *chosen = 0;

                if (run_channel_select(root, smode, &courses, &chosen,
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
            st.order = order_opt;   /* --order seeds it; KEY7 cycles it */
            /* THE TWO SETS THE SCREEN FILLS IN. 1P's is the command line's;
             * 2P's is UNSET wherever --p2-* said nothing, which is what makes
             * a credit where nobody opens the 2P panel behave exactly as it
             * did before the panel existed. */
            st.opts[0] = o.opts[0];
            st.opts[1] = o.opts[1];
            st.bar_y = -1.0f;       /* the cursor bar snaps on first draw */
            st.sw_for = -1;         /* no disc latched yet */
            for (i = 0; i < SELECT_CACHE; i++)
                st.rowtex[i].idx = -1;
            if (have_db)
                /* EZ2_SELECT_CAT=<0-based bank> opens the wheel on that
             * category - a screenshot hook, like EZ2_PANEL_DEMO. */
            {
                const char *sc = getenv("EZ2_SELECT_CAT");
                /* A MODE WITH NO CATEGORY PAGER OPENS ON ALL. CV2's table
                 * has nothing in HOT or NEW and everything in ALL, and its
                 * select cannot leave the bank it opens on - so opening on
                 * HOT, as every other mode does, showed no songs once an
                 * empty bank stopped falling back to the whole table (the
                 * owner, 2026-09-05). */
                int open_cat = song_arg ? -1
                             : (ez2_mode_from_name(smode) == EZ2_MODE_CV2 ? EZ2_SONGDB_CAT_ALL : 0);

                if (sc && sc[0] && atoi(sc) >= 0 && atoi(sc) < EZ2_SONGDB_GROUPS) {
                    open_cat = atoi(sc);
                    st.cat = open_cat;
                    st.strip_scroll = (float)open_cat * 100.0f;
                }
                seed_page(&db, open_cat, &page);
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
            /* The PASSIVE screens (result, ranking, intro, outro, game
             * over) hold for a person and only briefly for --auto - an
             * unattended session should not sit through five timeouts a
             * stage. Their screenshots still fire, at the capped frame -
             * 150, past the result readouts' fade-in (result_1p.str's digit
             * cells are alpha 0 until frame 76..106 and the rank until 120),
             * so an --auto shot of the result shows the numbers. */
            int passive_limit = auto_play
                ? ((frame_limit >= 0 && frame_limit < 150) ? frame_limit : 150)
                : frame_limit;

            ez2_session_rules_default(&rules);
            {
                ez2_mode rm = ez2_mode_from_name(smode);

                rules.rank_at_end_only =
                    rm >= EZ2_MODE_5RADIO && rm <= EZ2_MODE_14RADIO;
                rules.cv2 = rm == EZ2_MODE_CV2;
                /* runRadioMix @0x416d60 has no round test at all: a code 3,
                 * or a code 2 with the fail flag up, is runGameOver at ANY
                 * stage (moderunner.cpp:1102-1109). */
                if (rules.rank_at_end_only)
                    rules.game_over_round = 0;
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
                g_p2_join = 0;   /* --mode: no title to seat a second side */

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
                    if (have_courses) {
                        /* A course fixes the running order at the channel
                         * select (a POOL course drew its four at session
                         * start, as pickDistinct @0x433cf0 does). From the
                         * second stage on the runner shows the channel's
                         * eyecatch with the stage plate instead of any
                         * select (moderunner.cpp:1093-1099). */
                        int r = ez2_session_stage(&sess) - 1;

                        if (course && r >= 1 && r < rules.rounds &&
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
                        pick.path[0] = 0;
                        for (k = 0; k < st.chart_count; k++)
                            if (st.charts[k].tier == st.tier) {
                                pick = st.charts[k];
                                break;
                            }
                        song_arg = 0;
                        if (!pick.path[0])
                            out.quit = 1;
                    } else if (!run_select(&page, &db, root, smode, &st, &pick,
                                           frame_limit, shot, auto_play,
                                           ez2_session_stage(&sess),
                                           ez2_session_rounds(&sess))) {
                        out.quit = 1;
                    }
                    break;

                case EZ2_STEP_MAIN_GAME:
                    printf("stage %d of %d: %s\n", ez2_session_stage(&sess),
                           ez2_session_rounds(&sess), pick.path);
                    o.chart_path = pick.path;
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
                    o.players    = (players >= 2 || g_p2_join) ? 2 : 1;
                    o.rank_key   = have_courses ? order[ez2_session_stage(&sess) - 1]
                                                : page.entries[st.cursor].key;
                    o.defer_rank = 1;
                    o.gauge_in   = carry_gauge;
                    reset_chart_state();
                    if (play_chart(&o, &res) != 0) {
                        /* An unreadable chart is not a played stage. Ask for
                         * the round again rather than burning one. */
                        out.game_code = EZ2_GAME_RETRY;
                    } else if (res.test) {
                        ez2_credit_enter_test(&g_credit);
                        run_test_menu(root, exe, 0, passive_limit, shot);
                        ez2_credit_leave_test(&g_credit);
                        out.game_code = 6;   /* falls to the round bump */
                    } else if (res.quit) {
                        out.quit = 1;        /* ESC or the window closed */
                    } else {
                        out.game_code = EZ2_GAME_STAGE_END;
                        out.failed = res.sc.failed;
                        last_failed = res.sc.failed;
                        last_auto = res.auto_assist;
                        session_score += res.sc.score;
                        if (stage_n < 4) {
                            StageRec *sr = &stage_rec[stage_n++];
                            double rt = ez2_score_rate(&res.sc, res.total_notes);

                            sr->score = res.sc.score;
                            sr->rate10 = (int)(rt * 10.0);
                            sr->max_combo = (int)res.sc.max_combo;
                            sr->failed = res.sc.failed;
                            sr->allcombo = res.sc.counts[EZ2_J_MISS] == 0 &&
                                           res.sc.counts[EZ2_J_FAIL] == 0 &&
                                           res.sc.notes > 0;
                            sr->grade = ez2_score_rank(rt);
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
                        if (save && res.place >= 0 && res.have_table &&
                            npending < (int)(sizeof pending / sizeof pending[0])) {
                            PendingName *p = &pending[npending++];

                            snprintf(p->mode, sizeof p->mode, "%s",
                                     ez2_mode_name(res.id.mode));
                            snprintf(p->key, sizeof p->key, "%s", res.rank_key);
                            p->tier = res.rank_tier;
                            p->place = res.place;
                            p->score = (int)res.sc.score;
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
                    /* A closed window is a QUIT, not the result screen asking
                     * for game over. The port has no result screen that can
                     * ask, so nothing sets result_game_over yet - and saying
                     * so is better than borrowing the wrong outcome. */
                    if (!run_result(&res, player, root, passive_limit, shot,
                                    ez2_session_stage(&sess),
                                    ez2_session_rounds(&sess)))
                        out.quit = 1;
                    /* The radio runners' second runResult after the fourth
                     * stage, one player only (`countListA() != 2 &&
                     * g_elemCount >= 3`): the TOTAL RESULT. */
                    {
                        ez2_mode tm = ez2_mode_from_name(smode);

                        if (!out.quit && tm >= EZ2_MODE_5RADIO &&
                            tm <= EZ2_MODE_14RADIO && !g_p2_join && course &&
                            ez2_session_stage(&sess) >= 4 &&
                            !run_total_result(root, smode, course->key,
                                              course->level, stage_rec,
                                              stage_n, session_score,
                                              passive_limit, shot))
                            out.quit = 1;
                    }
                    break;

                case EZ2_STEP_GAME_OVER:
                    puts("GAME OVER");
                    if (!run_game_over(root, smode, passive_limit, shot))
                        out.quit = 1;
                    break;

                case EZ2_STEP_RANKING: {
                    /* ONE CLASS, TWO FACES. RankingDirector switches on
                     * g_1b2f024: the twelve standard runners set it to 1
                     * around the call (moderunner.cpp:1511), and under it
                     * state 1 goes straight to 3 - NAME ENTRY, on the
                     * VRanking backdrops - so the 99-row scroll is never
                     * shown after a keys stage. The `g_1b2f024 == 0` face
                     * (the scroll with its ramp, then the entry in place) is
                     * the four radio runners' course-end call (:1124),
                     * which rank_at_end_only has already made the last
                     * stage. SCREEN-AUDIT.md 7.1. */
                    ez2_mode rm = ez2_mode_from_name(smode);
                    int radio = rm >= EZ2_MODE_5RADIO && rm <= EZ2_MODE_14RADIO;

                    if (radio &&
                        !run_ranking_screen(root, smode, session_score,
                                            passive_limit >= 0 &&
                                                    passive_limit < 240
                                                ? passive_limit : 240,
                                            shot))
                        out.quit = 1;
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
                    if (npending > 0 && !out.quit) {
                        char ename[EZ2_RANK_NAME + 1];
                        int k;

                        snprintf(ename, sizeof ename, "%s", player);
                        if (!run_name_entry(root, smode, ename, sizeof ename,
                                            session_score, passive_limit, shot))
                            out.quit = 1;
                        /* m456b20 @0x456b20, at the fade's end: the ONE
                         * write, under the entered name. */
                        for (k = 0; k < npending; k++) {
                            ez2_ranking t;

                            ez2_ranking_submit(root, pending[k].mode,
                                               pending[k].key, pending[k].tier,
                                               ename, pending[k].score, &t);
                        }
                        npending = 0;
                    }
                    /* States 5/6: the Mode_Intro plate for 420 ticks on
                     * every stage but the last, outside the radio family
                     * and CV2 (`g_elemCount < 2 && g_1b2eb6c == 0`). */
                    if (!out.quit && !radio && rm != EZ2_MODE_CV2 &&
                        ez2_session_stage(&sess) < rules.rounds &&
                        !run_mode_interlude(root, smode, passive_limit, shot))
                        out.quit = 1;
                    break;
                }
                    break;

                case EZ2_STEP_MODE_INTRO:
                    if (!run_mode_intro(root, smode, passive_limit, shot))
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
                if (rules.cv2 && last_failed)
                    run_game_over(root, smode, passive_limit, shot);
                else
                    run_ending(root, smode, passive_limit, shot);
            }
            select_free(&st);
            free(page.entries);
            }

            if (mode_arg)
                break;             /* the fixed-mode contract: one session */
            if (auto_play) {
                puts("arcade: one credit under --auto");
                break;
            }
            if (have_db) {
                ez2_songdb_free(&db);
                have_db = 0;
            }
            if (have_courses) {
                ez2_stageini_free(&courses);
                have_courses = 0;
                course = 0;
            }
          }
        }
    }

    reset_chart_state();
    ez2_lights_close();
    ezAudioShutdown();
    ezPluginStop();
    credit_plate_free();
    timefont_free();
    ezPlatformShutdown();
    ezLogClose();
    if (have_db)
        ez2_songdb_free(&db);
    if (have_courses)
        ez2_stageini_free(&courses);
    return rc;
}

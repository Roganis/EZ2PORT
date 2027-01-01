/* ez2play - the player, split into one file per screen (2026-09-06).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * This header is what the screens share: the includes, the constants,
 * the types, the globals and the helpers more than one file reaches for.
 * A symbol used by one file stays static in that file. main.c owns the
 * command line and the session loop; core.c owns the shared helpers. */
#ifndef EZ2PLAY_H
#define EZ2PLAY_H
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

#include "../../ez2/chart.h"
#include "../../ez2/crypt.h"
#include "../../ez2/ezi.h"
#include "../../ez2/usersongs.h"
#include "../../ez2/textspec.h"
#include "../../ez2/bmson.h"
#include "../../ez2/ttf.h"
#include "../../ez2/abm.h"
#ifdef EZ2_HAVE_VIDEO
#include "../../media/audio.h"
#include "../../media/image.h"
#endif
#include "../../ez2/cfgdir.h"
#include "../../ez2/vfs.h"
#include "../../ez2/pluginmsg.h"
#include "../../ez2/lanecover.h"
#include "../../ez2/playeropts.h"
#include "../../ez2/kezvoice.h"
#include "../../ez2/font.h"
#include "../../ez2/gds.h"
#include "../../ez2/bindspec.h"
#include "../../ez2/keyconf.h"
#include "../../ez2/credit.h"
#include "../../ez2/keytable.h"
#include "../../ez2/layout.h"
#include "../../ez2/portcfg.h"
#include "../../ez2/loudness.h"
#include "../../ez2/framestats.h"
#include "../../ez2/mixparam.h"
#include "../../ez2/mode.h"
#include "../../ez2/noteorder.h"
#include "../../ez2/optword.h"
#include "../../ez2/opini.h"
#include "../../ez2/ranking.h"
#include "../../ez2/score.h"
#include "ez2_version.h"           /* generated: EZ2PORT_BUILD, the commit count */
#include "../../ez2/scroll.h"
#include "../../ez2/selectwheel.h"
#include "../../ez2/selectopts.h"
#include "../../ez2/selectcode.h"
#include "../../ez2/selecttabs.h"
#include "../../ez2/songdb.h"
#include "../../ez2/songini.h"
#include "../../ez2/testmenu.h"
#include "../../ez2/speed.h"
#include "../../ez2/file.h"
#include "../../ez2/session.h"
#include "../../ez2/stageini.h"
#include "../../ez2/rng.h"
#include "../../scene/bga.h"
#include "../../scene/skin.h"
#include "../../ez2/theme.h"
#include "../../ez2/scenetrace.h"
#include "../../scene/lights.h"
#include "../../scene/scenehost.h"
#include "../../platform/platform.h"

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

/* ---- shared types and constants (moved here from the screen that owns them) ---- */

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
#define OPT_TAG_X           480.0f      /* the line saying whose layer it is */
#define OPT_TAG_Y           79.0f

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
    int         bga_off;     /* the option row's OFF, one stage's: BG\BlackBG in
                              * the song's place, and nothing in EZ2Catch
                              * (g_1b2ef40, m420a60 @0x420a60) */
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
    /* 2P's own difficulty, another chart of the same song; NULL (or one that
     * does not go with 1P's, ez2/chartpair.h) is 1P's. `p2_name` is the name
     * a score of theirs is written under without a session, NULL for 1P's. */
    const char *p2_chart_path, *p2_name;
    /* --mode on a BARE CHART PATH. Normally the mode comes out of the
     * filename, but two conventions in the library do not carry it that way
     * (see the lane-set error in play_chart), so the flag has to be able to
     * say. NULL means "infer from the filename", which is every other run. */
    const char *mode_name;
    /* The session's 0-based round (`g_elemCount`): the first stage of a
     * credit plays on through an empty gauge, later ones leave (play.c,
     * the gauge-over ramp). A chart played on its own is round 0. */
    int      round;
    /* The song TABLE's level for the chart, which is what the game prints
     * (main.c, the result's LV plate: 11stargazer 5KeyMix reads 2 where
     * its .ini says 1). 0 = no table: the .ini's. Words for a scene only;
     * the stage itself never reads a level. */
    int      table_level;
    /* EZ2CATCH's song-select choices (SelectState's opt_catch*). The field
     * is STYLE_ez2catch<skin + 1>_<catcher>.pvi; -1 in either is "no
     * select said", which keeps the --style / seat pick. `catch_turn`
     * reverses the paddle (g_1b2e894). */
    int      catch_skin, catch_player, catch_turn;
    int         bass, treble;   /* the boosts, on from the start: a card's */
    int         demo;           /* demo.c: so many seconds of it, for nobody; 0 = a game */
} PlayOpts;

/* What the result's ADVANCED page is drawn from (advanced.c): the gauge over the song,
 * and how far from its note each press was. */
#define TRACE_GAUGE 240                 /* steps of the song */
#define TRACE_MS    2                   /* of a bin */
#define TRACE_SIDE  100                 /* bins early, and as many late, about the one on time */
typedef struct {
    unsigned char  gauge[EZ2_PLAYERS][TRACE_GAUGE];     /* in halves of a percent */
    int            gauge_n;             /* the steps there are: a song that was cut short has fewer */
    unsigned short hit[EZ2_PLAYERS][2 * TRACE_SIDE + 1][5];     /* ...of each judgement */
    long           early[EZ2_PLAYERS], late[EZ2_PLAYERS];
    double         sum[EZ2_PLAYERS];    /* ms; late is above nought */
} PlayTrace;

typedef struct {
    ez2_score    sc;
    ez2_chart_id id;
    long         total_notes;
    int          quit;          /* the window closed or ESC was pressed */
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
    int          level2;        /* their chart's, the same as 1P's or their own */
    ez2_tier     tier2;
    int          place2, rank_tier2;    /* as `place`: 2P's score on that chart's five */
    ez2_ranking  table2;
    char         channel[EZ2_STAGE_NAME];   /* the course it was a stage of, "" for none */
    /* 1P's dial as the stage left it, for their card: the percent, and
     * CV2Mix's rung with the one it began on */
    int          speed_pct, rung, rung_first;
    int          speed_pct2, rung2;         /* and 2P's */
    int          note_speed, note_speed2;   /* their green numbers, for the card (ez2/playeropts.h) */
    int          bass, treble;              /* the boosts as it ended, for the card too */
    int          demo_out;                  /* a demo: DEMO_*, what ended it */
    PlayTrace    trace;
} PlayResult;
/* The window cache. Sized for the NAME RAIL, which is the widest reader:
 * m438d30 admits fifteen slots, and on a list under 30 songs those slots
 * repeat the same rows, so fifteen distinct entries is the ceiling. A few
 * spare slots mean a one-step scroll evicts one row instead of all of them.
 * It is ASSOCIATIVE - a slot is found by the entry it holds, not by
 * `idx % SELECT_CACHE`: the rail's window wraps the ring, so its indices
 * are two runs (`count-6..count-1` and `0..8`) and a modulo key collides
 * between them for most list sizes, silently losing a plate. */
#define SELECT_CACHE  48    /* rows kept: a category's worth either side, so a switch back is free */

/* ---- THE EFFECTOR PANEL - Effector6thStyle, the keys-mix path ------------
 *
 * The ctor @0x41dcc0 picks the panel .str by mode index, update @0x41d920
 * stamps bass/treble/speed cells into it, updateSpeedDigits @0x41d1d0 stamps
 * the three number readouts into the point chart, and update2 @0x41e620 is
 * the input: effector keys 6/7 toggle the boosts, START held + the turntable
 * steps the speed, and every action resets the charts so the panel replays
 * its pop-up; while START is held the charts park at frame 60.
 *
 * THE CV2 PATH IS THE SAME CLASS DOWN A DIFFERENT BRANCH. Everything above
 * sits behind `g_1b2eb6c == 0`; with the CV2 flag up the ctor takes its art
 * from System\CV2Mix\InGameEffector - `icon.str` on chart1 rather than one
 * of the three keys charts - loads bass/treble plates and twenty-one
 * `Effector_Speed_%02d` dials of its own, and has NO number readout at all
 * (no point chart, no speedfont). Its origin comes from the panel style
 * rather than the mode: (-235,0) for style 3, (0,0) for the rest. `mi` is
 * useless for telling this apart, because a CV2 stage runs under its SUB
 * mode's descriptor - "5keymix" and the rest - which is exactly how the port
 * came to draw the keys panel over a CV2 field. */
typedef struct {
    ez2_bga_clip *main;      /* chart0 / chart2 / chart3 by mode, chart1 on CV2 */
    ez2_bga_clip *point;     /* chart4 - the number readouts (never on CV2) */
    int mi;                  /* game_mode_index */
    int cv2;                 /* g_1b2eb6c - the CV2 branch of the ctor */
    int speed_index;         /* m_speedIndex = g_1b2e914, CV2's 0..20 dial */
    int frame;               /* the shared chart frame (f8) */
    float x, y;              /* the ctor's f214/f218 for the MAIN chart */
    /* AND THE READOUT'S OWN, which is not always the main chart's. The ctor
     * @0x41dcc0 gives RubyMix's pair BOTH charts (0,55) but hands modes 4 and
     * 8 their -239 on chart0 ALONE (../../src/panels.cpp:898-910); the port
     * moved both and put ClubMix's speed digits 239 pixels off the field. */
    float px, py;
    int bass_on, treble_on;  /* the two boosts - stamped, and heard (fx_tone) */
    /* THE DIGIT CACHE - the ctor's own m_speed[] / speedfont arrays
     * (panels.pp:966): every tile the stamp can put in a cell, loaded once
     * at fx_load and lent to the cells (ez2_bga_clip_set_texture_ref), so a
     * dial step is a handful of pointer stores. Rows: 0 Speedfont (16x32),
     * 1 speedfontm, 2 speedfontw, 3 speedfontG; the two ON/OFF plates. */
    EzTexture *dig[4][10];
    EzTexture *on_plate, *off_plate;
} FxPanel;

/* One wheel row's assets. `idx` is the db entry the slot currently holds
 * (-1 empty); a NULL texture with idx set means the load failed once and is
 * not retried every frame. */
typedef struct {
    int        idx;
    EzTexture *title;
    EzTexture *disc;
} SelectRowTex;

/* A line of the scores a card's player sees. */
#define SCORE_ROWS 6            /* five, and one more with two players on two charts */
typedef struct {
    int  kind;                  /* 0 the machine's best, 1 a player's own, 2 a rival's */
    int  side;                  /* whose: 0 or 1; -1 = one player is in, and it need not be said */
    char name[EZ2_RANK_NAME + 1];
    int  tier;                  /* of which chart, where there are two; -1 = of the one */
    int  score, grade;          /* 0 = none; not known */
    int  ahead;                 /* a rival's: this much more than the player, or less; 0 where there are not two scores */
} ScoreRow;

/* The chart a player has chosen: its file, the machine's table, sorted, and its letters. */
typedef struct {
    const char *path;
    int         tier;
    ez2_ranking t;
    int         grade[EZ2_RANK_SLOTS];
} ScoreChart;

typedef struct {
    int             cursor;                  /* index into db->entries */
    int             tier;                    /* the tier the cursor sits on */
    int             tier_chart;              /* f_20c6d4 - the one it loads */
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
    /* 47 banks from the table, plus the port's own after them when user songs
     * are on - the ones `<songs>/categories.ini` defines (ez2/usercats.h):
     * each a label rendered in the strip's style, since the game ships no
     * Sortimage past 47. `ncat` is the ring's size. */
    EzTexture      *catart[EZ2_TAB_CATS];
    int             catart_mid[EZ2_TAB_CATS];   /* where its word's middle is */
    ez2_tabs        tabs;                   /* which there are (ez2/selecttabs.h); `cat` is one's group */
    int             tabs_short;             /* for the whole credit */
    int             tabs_own;               /* this mode has a strip, and players can have a tab in it */
    unsigned        tabs_turn;              /* cards_found_turn, when a player's page was made */
    unsigned        tabs_who;               /* the players theirs were made for (cards_who) */
    int             cat_tried;
    /* Whether each user bank has any songs in THIS mode - filled from the
     * full db before the select loop. A bank marked `Show = always` gets a
     * tab regardless (CUSTOM is, since a bmson folder has to have somewhere
     * to land); the rest appear only once they hold something, so a
     * bmson-only library never grows an idle DJM tab. */
    int             has_user[EZ2_USERCAT_MAX];
    int             has_cat[EZ2_SONGDB_CATEGORIES];     /* and the game's own, for the short strip */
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
    int             rows_for;           /* the trace's: the bank last filled, + 1 */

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
    /* AND THE REST OF ITS SCREEN. m4391b0's tail draws a list bar and its
     * thumb; m439dc0 @0x439dc0 ticks three charts of its own - the disc
     * (CV2Mix\Disc\tglevelicon.str, whose cell 4 carries the cursor
     * song's cv2disc plate) and the four-dial effector readout
     * (CV2Mix\modeselect\effector\effector.str) are two of them - and
     * then paints a 64x64 countdown out of CV2Mix\ModeSelect\Time
     * instead of the keys screen's 32x32 one. */
    ez2_bga_clip   *cv2_disc;
    ez2_bga_clip   *cv2_fx;
    EzTexture      *cv2_bar, *cv2_cursor;
    EzTexture      *cv2_time[10], *cv2_time_m[10];
    int             cv2_disc_for;            /* the cursor its cell shows */
    int             cv2_disc_frame;          /* reset by a cursor step */
    /* THE FOUR DIALS THE EFFECTOR ROW STEPS - inputCV2Mix @0x441fa0's tail.
     * CV2's select has no option layer and no genre pager: the four buttons
     * ARE the options, each stepping one counter that the readout's cells
     * 5..8 show. `cv2_speed` is seeded to 1 because the ctor @0x435390 forces
     * the low byte of g_37dcef8 to 1 (songselectctor.cpp:214), which is the
     * efSpeed_02 the original shows on entry. */
    int             cv2_r;                   /* g_37dcecc - reverse, 0..1 */
    int cv2_speed_first;    /* a card's dial + 1; 0 = the ctor's 1 */
    int             cv2_speed;               /* g_37dcef8 - the 0..20 dial */
    int             cv2_note;                /* g_37dcea4 - note skin, 0..1 */
    int             cv2_bp;                  /* g_1b2eb7c - the BP readout */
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
    int             songrank_tier2;          /* and 2P's */
    int             songrank_grade[EZ2_RANK_SLOTS];  /* the letters, 0 = not known */
    unsigned        songrank_turn;           /* cards_scores_turn() then */
    ScoreRow        score[SCORE_ROWS];       /* what a card's player sees instead (scorebar.c) */
    int             scores;                  /* 0 = nobody is signed in */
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
    int             opt_switch; /* g_1b2e7d0, 0..1  - ScratchMix, page one */
    int             opt_dim;   /* g_1b2ea18, 0..1   - ScratchMix, page two */
    /* EZ2CATCH's own four (inputEZ2Catch @0x43a150). The catcher and its
       note skin pick the field - STYLE_ez2catch<skin + 1>_<catcher>.pvi,
       update2 @0x446540 (0x447053) - and turn is g_1b2e894, which reverses
       the paddle (m46d360). Its PEDAL steps opt_bga, not the style. */
    int             opt_catcher;   /* g_37dceb0, 0..6 - page one, row 5 */
    int             opt_catchskin; /* g_37dceac, 0..9 - page one, row 6 */
    int             opt_turn;      /* g_37dceb4, 0..1 - page two, row 5 */
    int             opt_c4d;       /* g_1b2ef60, 0..1 - page two, row 6 */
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
    int             p1_own;         /* the layer up is 1P's own, not the shared one */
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
    int             p2_bga;         /* -1 = follows 1P's, as opts[1]'s fields do */
    ez2_bga_clip   *stylepanel2;    /* their panel-skin preview */
    int             stylepanel2_at, stylepanel2_style;
    EzTexture      *opt_plate;      /* 1P's layer has two plates: the one it does not show */
    int             opt_plate_own;  /* it shows the one with 1P's keys */
    EzTexture      *hint[4];        /* the two lines that take turns, each with its mask */
    EzTexture      *hint_none;      /* what the layout has in their place */
    float           hint_w[2];      /* where each one's ink ends in its tile */
    int             hint_off;       /* this layout's own is out */
    int             hint_tried;     /* -1: there is none, the layout's own stays */
    /* 2P'S OWN DIFFICULTY, the port's: the original has one column for the
     * cabinet. It follows 1P's (-1) until 2P steps it with their own black
     * keys, and is then theirs for the credit. */
    int             tier2;
    int             fits_for;       /* the cursor whose charts `fits` is about, -1 none */
    int             fits_known;     /* 0 asked for, 1 there */
    int             fits_rest;      /* frames the cursor has stood still */
    unsigned char   fits[EZ2_SONGDB_STEPS][EZ2_SONGDB_STEPS];
    float           lv_col2;        /* their marker, in columns; eased as 1P's */
    EzTexture      *seat_tag[2];    /* "1P", "2P" */
    int             seat_tag_tried;
    EzTexture      *opt_tag[3];     /* whose layer it is: 1P's, 2P's, both's */
    int             opt_tag_tried;

    int             rank_on;      /* g_1b2eb74 */
    float           rank_slide;   /* f_20c69c, 0 .. 213 */
    float           rank_ramp;    /* f_20c6a0, 0 .. 300 - shapes the slide */
    int             rank_bright;  /* f_20c698, 0 .. 255 */
    float           opt_slide;               /* f_20c6c0 */
    ez2_bga_clip   *disccur;                 /* system\SongSelect\TT_DiscCur.str */
    unsigned        disccur_frame;
    int             disccur_tried, verbadge_tried;   /* asked once, found or not */
} SelectState;
#define FADE_OUT_FRAMES 10
#define FADE_IN_FRAMES  12

/* The screens' limits and thresholds, from the ctors and handlers named
 * above. TT_NONE is a screen the original never reads the total on. */
#define TT_NONE          0, 0
#define TT_MODE_SELECT   0x14, 0x14
#define TT_NAME_ENTRY    5, 5

/* One screen's fade state: entering for the first FADE_IN_FRAMES, leaving
 * for FADE_OUT_FRAMES once something called fade_leave. */
typedef struct {
    int leave_at;                  /* frame the screen decided to end, or -1 */
    int in_frames, out_frames;     /* 0 = the defaults above, < 0 = no fade-in; a ScrFader's own
                                      step is 256/step frames (@0x450420) */
} Fade;


/* One per-song placement waiting for its name. */
typedef struct {
    char mode[24];
    char key[EZ2_STAGE_NAME];
    int  tier;
    int  place;
    int  score;
    int  side;              /* whose: 0 1P, 1 2P */
    int  grade;             /* its letter, 1 = F .. 11 = S4 */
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



/* THE MACHINE'S PLAYBACK DEVICES, enumerated once when the settings page is
 * built. Global because the menu widget holds POINTERS to its choice strings
 * and does not copy them, so they have to outlive the page. */
#define EZ2_MAX_AUDIODEV 16
/* THE LANGUAGE ROW: "ORIGINAL" then one per text/strings.<lang>.ini beside
 * the executable (ez2/textspec.h). The codes are the files'; the labels
 * are the bitmap font's ASCII. */
#define EZ2_MAX_LANGS 12

/* The LIGHTING TEST page's rows - TestLightingSink::onMenu @0x475e60's three,
 * with a caption between the values and the door. */
#define LIGHT_ROW_NEON   0
#define LIGHT_ROW_LAMP   1
#define LIGHT_ROW_BACK   3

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
 *   stage scores in 0x15, 0x1c, 0x23 and 0x3f, the course rate x10 in 0x2a and the
 *   total in 0x2e (big font), the last stage's max combo clamped 9999 in
 *   0x47, the rank art in 0x38 and the per-stage art in 0x35..0x37, 0x46;
 *   TotalR_SongName_R.str with the four trimmed song names in cells 1..4
 *   and their discs in 5..8; TotalR_Allcombo_R.str looping from 0x5a with
 *   AllCombo_not(_m) in cells 3i+1..3i+3 for every stage that was not a
 *   full combo. The four R clips sit at (-18, 0). The course rate is the
 *   four rates x 0.025, graded on the stages' own ladder (50..100);
 *   TotalResult_bgm loops from the ctor; the screen fades in ten a tick,
 *   holds for 0x438 = 1080 ticks or any play/START key (m4191c0), then
 *   decide.wav and a fade out ten a tick to a floor of one. The art tables
 *   name the total's letter rank_<grade> (0x4ae2ec), a cleared stage's
 *   SmallRank_<grade> (0x4ae318) and a failed one's srank_f_<grade>
 *   (0x4ae344) - and `a` is drawn A+, `b` A, `c` B, and so on down. */
typedef struct {
    long  score;
    int   rate10;                   /* g_1b2ebf8: rate x 10 */
    int   max_combo;
    int   failed;                   /* g_1b2efc0 */
    int   allcombo;                 /* g_1b2f070 */
    int   grade;                    /* the stage's rank index */
    char  stem[EZ2_STAGE_NAME];
} StageRec;

/* ---- shared globals (defined in the file that owns them) ---- */
extern ez2_layout g_layout;
extern int g_field_anchor;
extern int g_ui_anchor;
extern int g_bg_anchor;
extern ez2_portcfg g_cfg;
extern ez2_portcfg g_cfg_saved;
extern char g_cfg_path[1024];
/* THE LOUDNESS LEVELLING's gain for a chart (`preview` 0, `key` its
 * ez2_loud_chart_key) or a preview (1, the song key), in dB: settings.ini's
 * Loudness policy over `<songs root>/loudness.ini`, re-read when it changes.
 * 0 when there is nothing to do. ezSoundTrim takes it (ez2/loudness.h). */
double ezp_loud_trim(int preview, const char *key);
/* Where loudness.ini is: the user-songs root's, or - with no songs folder
 * yet - the settings folder's `songs/`, so the game's own songs can still be
 * levelled (Loudness = all). 0, and "", when there is neither. */
int ezp_loud_ini(char *out, size_t n);
/* MEASURE LOUDNESS (measure.c): the sweep that writes it, from the SOUND
 * page; TEST stops it or leaves. EZ2_TEST_PAGE=loudness opens it alone. */
int run_loudness_measure(int frame_limit, const char *shot);
/* MASTER SOUND (mastertest.c), from the same page: the master chain heard on
 * passages of the game, seen at work, and set. EZ2_TEST_PAGE=master alone. */
int run_master_page(int frame_limit, const char *shot);
/* The chain as g_cfg has it (`on`), or none of it. */
void master_apply(int on);
/* THE MASTER VOLUME IN FORCE: Volume, scaled by AttractVolume while the
 * cabinet is attracting. ezp_attract(1) from boot and on every title,
 * ezp_attract(0) the moment a START is taken (and in the test menu, whose
 * sound test must be heard at the real level); ezp_volume_apply after
 * either setting changes. */
void ezp_attract(int on);
void ezp_volume_apply(void);
extern ez2_font g_font;
extern int g_font_ok;
extern int g_shot_taken;
extern int g_shot_exit;      /* --shot-exit: quit once the shot is written */
extern const char *g_shot_draws;  /* --shot-draws: the draw list beside the shot */
extern int g_shot_skip;
extern int g_title_probe;
extern int g_mix_style;
extern int g_mix_style2;      /* 2P's own panel skin; -1 = 1P's */
int mix_style(int side);
/* g_catchOverlay: EZ2CATCH's BLACK option, raised when the select's catch
 * pedal steps the BGA counter to 1 and cleared ONLY by the title - so it
 * stays for the rest of the credit whatever the counter does next
 * (0x446f32 / 0x446fd3, 0x44ebe4). */
extern int g_catch_overlay;
/* JUDGEMENT CHANGE, the select's hidden code (ez2/selectcode.h): for the credit,
 * and its plate's brightness. Both selects run them (select.c). */
extern int g_judge_change;
typedef struct JudgeCode {
    ez2_select_code code;
    int             bright;             /* f_c0488 */
    EzTexture      *plate, *mask;
    EzSound        *snd;
    int             tried;
} JudgeCode;
void judge_code_open(JudgeCode *j);
void judge_code_tick(JudgeCode *j, const char *root, const EzInputEvent *ev, int nev);
void judge_code_draw(JudgeCode *j, float x);
void judge_code_free(JudgeCode *j);
extern int g_p2_join;
extern int g_seat;
/* A mode one player plays across both panels - ClubMix, SpaceMix, 10RadioMix,
 * 14RadioMix - whose menus answer to both as well. */
int menu_wide(const char *mode_name);
/* The 1P channel a 2P one stands for when `both` panels are in use: two
 * seated, or menu_wide - see core.c. Else returns `ch` unchanged. */
int menu_channel(int ch, int both);
extern ez2_credit g_credit;
extern int g_game_version;
extern int g_adv_sound;
/* Whether the title has its song: ATTRACT SOUND, or a coin in - and free play
 * counts as one (ez2_credit_seed_free_play), so there it always has. */
int title_sings(void);
extern const char *g_screen_want;
extern const char *g_screen;
extern const char *g_import_root;
extern char g_exe_dir[1024];
extern const char *g_game_exe;   /* core.c: the unpacked game exe, or null */
extern int g_window_up;
extern int g_pace_fast;
/* --bga-out OUT --ffmpeg PATH [--bga-fps N]: the stage's background as a
 * video file (play.c's bga_out_frame), for EZ2SKIN's preview */
extern const char *g_bga_out, *g_bga_ffmpeg, *g_bga_encode;
extern int g_bga_out_fps, g_bga_full;
extern ez2_keyconf *g_keyconf;
extern char g_keys_path[1024];
extern EzAudioDevice g_audiodev[EZ2_MAX_AUDIODEV];
extern int g_audiodev_count;
extern char g_text_dir[1024];
int user_title_art(const char *key, char *out, size_t n);   /* select.c */
int text_manifest_load(const char *lang);   /* the manifest + the themes' text/manifest.ini */
/* The theme list built again from the --theme folders, settings.ini's
 * `Themes` (g_cfg.themes) and the HD pack - start-up's own list (main.c). */
void themes_register(void);
extern char g_lang_code[EZ2_MAX_LANGS][16];
extern int g_lang_count;

/* ---- shared functions ---- */
void layout_apply(void);
void fill_screen(unsigned int argb);
int load_keys(const char *exe);
const char *find_game_exe(const char *root);
void optpanel_draw(ez2_bga_clip *panel, int *keycache, ez2_mode mode, int page, const int vals[EZ2_OPTROW_COUNT], float dx, int frames);
int font_decode(void *ctx, const char **s, EzTextGlyph *g);
int game_mode_index(const char *name);
void fx_stamp(FxPanel *fx, int song_bpm, int pct, int scroll_bpm);
void fx_load(FxPanel *fx, const char *root, const char *mode_name, int cv2);
void fx_free(FxPanel *fx);
void lights_frame(int shape, const char *mode_name);
/* The title's seats (its findListA), for its START lamps - see core.c. */
void lights_title_seats(int p1, int p2);
void lights_off(void);
void import_progress(const char *folder, int index, int total, void *user);
int import_bmson(const char *folder, const char *out_root, char *key, size_t n);
void trace_screen(void);
/* warm.c: the next screen's art and files read ahead, by the screen before. */
void warm_on(int on);
void warm_stop(void);
void warm_mode_select(const char *root);
void warm_song_select(const char *root, const char *mode_name);
void warm_stage(const char *root, const char *mode_name);
void warm_result(const char *root, const char *mode_name, const char *song, int level);
void warm_song(const char *chart_path);
int  warm_is_on(void);

/* samples.c - a song's samples, read by threads while the stage is up. Named
 * with samples_add, started with the folder they are named from; samples_take
 * gives the next in the list's order: its note and its sound (0 for a file
 * that is not there), -2 when it is not read yet, -1 when there are no more. */
void samples_add(int note, const char *name);
void samples_start(const char *dir);
int  samples_take(EzSound **snd);
int  samples_left(void);
void samples_stop(void);
int  chart_sounds(const char *path, const char *exe, ez2_chart *chart, ez2_ezi *index);    /* play.c */
/* ahead.c: the select's songs read while the list moves. */
void ahead_on(int on);
void ahead_stop(void);
int  ahead_preview(const char *root, const char *path);
void ahead_preview_drop(void);
int  ahead_preview_take(EzSound **out);
void ahead_charts(const char *root, const char *mode_name, const ez2_song_entry *const *e, int n);
void ahead_pairs(const char tier[EZ2_SONGDB_STEPS][1024], ez2_mode layout);
struct ez2_bpmline;
void ahead_tempo(const char *path, ez2_mode mode);
int  ahead_tempo_take(struct ez2_bpmline *out);
int  ahead_pairs_take(unsigned char fits[EZ2_SONGDB_STEPS][EZ2_SONGDB_STEPS], int wait);
int  ez2_faithful(void);      /* core.c: the deliberate departures switched off */
void take_shot(const char *shot);
void strip_variant(char *sw);
void cv2_fx_tick(SelectState *st, const ez2_songdb *db);
/* What the option layer sets, carried from the channel select into the
 * credit's own SelectState (and from the command line into both). */
typedef struct SelectOpts {
    int order, note_style, auto_assist, fader, panel, bga;
    ez2_player_opts p2;     /* 2P's own; what is unset follows the above */
    int p2_bga;
} SelectOpts;

void select_opts_get(SelectOpts *o, const SelectState *st);
void select_opts_set(SelectState *st, const SelectOpts *o);
int *select_opt_counter(SelectState *st, ez2_optrow row);
int select_opt_press(SelectState *st, ez2_mode mode, int fx);
void seat_name_draw(int seat);          /* PLAYER 1 / PLAYER 2 on the name entry */
int select_two_tiers(const char *mode_name);    /* 2P has a difficulty of their own here */
int select_tier2(SelectState *st);              /* which: what they chose, or the nearest there is */
int select_tier2_move(SelectState *st, int dir);
void select_pairs_tick(SelectState *st, const char *mode_name, int wait);
/* EACH PLAYER'S OWN. The effector row and what it opens are the cabinet's, and set
 * both sides; with two seated, START + KEY3 opens a player's own layer on their own
 * keys, and that sets theirs alone. What came of the tick, for its sounds: */
enum { SELECT_OWN_TAB = 1, SELECT_OWN_STEP = 2, SELECT_OWN_SKIN = 4 };
int  select_own_keys(SelectState *st, const char *mode_name, EzInputEvent *ev, int nev,
                     int held[EZ2_PLAYERS], int may_open, int frames);
void select_opts_fx1(SelectState *st, int last);    /* the shared layer's page on */
void select_opts_free2(SelectState *st);
void select_opts_part(SelectOpts *o);       /* 2P stops following, where they did */
void select_opts_layers_draw(SelectState *st, const char *mode_name, int frames);
/* The help line of the song select or the course select, which with two players
 * also says how each opens their own layer. After the layout, every frame. */
void select_opts_hint_draw(SelectState *st, ez2_bga_clip *layout, const char *mode_name,
                           int course, int frames);
/* cards.c - a player's card (ez2/cardprofile.h): nothing without one. */
void cards_open(const char *root, int fake, int readers);
void cards_close(void);
void cards_tick(void);                  /* once a frame of a menu */
void cards_credit(int on);
void cards_setup_page(int frame_limit, const char *shot);   /* the test menu's: whose reader is which */
void cards_apply_opts(const char *mode_name, SelectOpts *o);
void cards_apply(const char *mode_name, SelectState *st);
/* `song`: its key in the song table, 0 for a course's. */
void cards_stage(const char *mode_name, SelectState *st, const PlayResult *r, const char *song);
/* THE RANK (ez2/skill.h), for the readers: on the way into each select, and a song
 * played, of which `path2` is 2P's own chart or "". `db`: the mode's whole table; 0
 * before it is freed. */
void cards_rank(const char *mode_name, const char *exe, const ez2_songdb *db);
void cards_rank_play(const char *mode_name, const char *exe, const ez2_songdb *db, const char *song,
                     const char *path, const char *path2, const PlayResult *r);
/* The last song and player `p`'s rank, in tenths of a point (any may be null): what
 * the play is worth by itself, and the rank before and after it. 0 = it is in none. */
int  cards_rank_brought(int p, int *song, int *was, int *now, int *max);
struct ez2_skill_row;
/* The card's rank with that song in it, and the play; 0 when it is in none. */
/* The files' name of the player whose card has this credit's options, 0 for none. */
int cards_plays(int p, char *id, size_t n);
const struct ez2_skill_rank *cards_rank_of(int p, struct ez2_skill_row *play);
/* The scores on a song that who is signed in looks at, each on the chart they have chosen;
 * 0 = nobody is. `of`: 1P's and 2P's. */
int  cards_scores(ez2_mode m, const char *song, const ScoreChart of[EZ2_PLAYERS], ScoreRow *out);
/* What player `p` has done on every chart of a list, EZ2_SONGDB_STEPS a song, or 0 without
 * a card: a lamp, and the best letter from bit 2 on. */
enum { LAMP_NONE, LAMP_FAILED, LAMP_CLEAR, LAMP_ALL };
const unsigned char *cards_marks(int p, ez2_mode m, const ez2_songdb *db);
unsigned cards_scores_turn(void);       /* another number when those may be others */
/* The letter of a score that went into the machine's table (ez2/rankgrade.h), and the five of a table. */
void rank_grade_put(const char *mode, const char *key, int tier, int score, int grade, const ez2_ranking *t);
void rank_grades(const char *mode, const char *key, int tier, const ez2_ranking *t, int out[EZ2_RANK_SLOTS]);
/* Player 1's last song in this mode, or 0, and the category it was picked in,
 * EZ2_TAB_PLAYER for their own tab. */
const char *cards_last_song(const char *mode_name, int *cat);
/* What the boosts start a song at: off without a card. */
void cards_boosts(int *bass, int *treble);
int  cards_seat_draw(int player, int cv2);  /* the name for PLAYER 1 or 2; 0 = no card */
/* In a song, every pass: the speed keys of the readers. `step` gets each player's
 * percents to add, `pct` is what their dials say now and `green` their green
 * numbers, for the readers. 1 when there is one. */
int  cards_play_tick(const char *song, const int pct[EZ2_PLAYERS], const int green[EZ2_PLAYERS],
                     int duo, int rungs, int step[EZ2_PLAYERS]);
int  cards_in(void);                     /* a card is signed in */
int  cards_asked(void);                  /* a phone waits for START, to be */
int  cards_starts(EzInputEvent *ev, int n);      /* a menu's events: a START that is for that is taken out */
int  cards_reader(void);                 /* a card reader is connected */
unsigned cards_who(void);                /* another number when other people play, or a card comes or goes */
/* Player `p`'s tab: its name into `name`, and the songs they played in this mode as
 * indices into `db`'s entries, the last one first; how many, 0 without a card. */
void cards_tab_name(int p, char *name, size_t n);
/* THE SEARCH (ez2/songsearch.h), from the reader's page. Its songs are a player's tab
 * once SHOW is pressed. cards_show says whose tab to go to, once, else -1: `found` 1 =
 * for new songs, 0 = the page was only opened. */
int  cards_show(int *found);
int  cards_searching(void);              /* somebody's are shown, or they were at the page */
unsigned cards_found_turn(void);         /* another number when what is shown may be more songs */
unsigned cards_found_tiers(int p, const ez2_song_entry *e);     /* the charts it was found by, a bit a tier; 0 = any */
int  cards_played(int p, const char *mode_name, const ez2_songdb *db, int *view, int max);
const ez2_covers *cards_cover(int player);  /* the lane cover and the lift, as its reader has them now;
                                             * `at` 0: there is no reader */
void cards_play_end(void);
void cards_name(int side, char *name, size_t n);
void cards_named(int side, const char *name);
void cards_file(int side, char *id, size_t n);          /* what names the player's files; "" = no card */

/* The phones in the room (phones.c). */
typedef struct PhoneSide {
    const ez2_score *sc;
    long  notes;
    int   tier, level;
    int   failed, grade, all;           /* once the song is over */
} PhoneSide;
void phones_open(const char *root, const char *exe);
void phones_screen(const char *screen);
void phones_play(const char *mode, const char *song, double pos, const PhoneSide s[EZ2_PLAYERS], int duo);
void phones_result(const PlayResult *r);
int  phones_sets(int from, const char *line);
int  phones_on(void);                    /* the program that answers them runs */
void phones_seat(const char *id, int side, const char *is);
void phones_door(const char *id, int side, const char *name);
void phones_kept(const char *id, int n);
/* playlog.c - a result in its player's file, for the phone app */
void playlog_result(const PlayResult *r, const char *song);
void select_fx_lamps(ez2_mode mode, SelectState *st);
void select_opts_load(SelectState *st, const char *root, const char *mode_name);
void select_opts_slide(SelectState *st);
void select_opts_panel_draw(SelectState *st, const char *mode_name, float dx, int frames);
void select_opts_style_draw(SelectState *st, const char *mode_name, float dx, int frames);
void select_free(SelectState *st);
void select_prefetch(const SelectState *st, const ez2_songdb *page, const ez2_songdb *full, const char *root, const char *mode_name);
void select_prefetch_stop(void);
void select_refresh(SelectState *st, const ez2_songdb *db, const char *root, const char *mode_name, const ez2_select_wheel *wheel);
void select_tier_tick(SelectState *st);
int  select_tier_move(SelectState *st, int dir);
int menu_events(EzInputEvent *ev, int cap, int limit, int thresh);
void frame_pace(void);
void credit_plate_free(void);
int  visit_test_menu(const char *root, const char *exe, int frame_limit,
                     const char *shot);
void credit_plate_draw(const char *root);
void credit_plate_set_y(float y);     /* 0 = the usual 440; catch: 669 */
void credit_pump(const EzInputEvent *ev, int nev);
int read_bookkeeping_coins(const char *root);
void draw_fade(int level);
/* transition.c - THE WAY BETWEEN SCREENS: a theme's [scene.transition]
 * draws the game's fades (MODDING.md 2.10). _screen at every screen's
 * start (trace_screen) finds the theme's scene; _fade is draw_fade's
 * first step, 1 when the scene drew the fade. */
void transition_screen(void);
int  transition_fade(int level);
/* THE THEME'S PACE for the screen running: _frames is a fade's length
 * (leaving = going out), the theme's or `game_frames` (0 stays 0: a screen
 * with no such fade); _hold_frames the gap's hold after a screen went
 * out; _step a level step per tick for a fade counted in steps; _gone
 * says a step fade going out is over - its level down, the hold kept
 * (`*held` counts it, start it at 0). The game's own with no scene. */
int  transition_frames(int leaving, int game_frames);
int  transition_hold_frames(void);
/* A theme's way between screens draws this screen's fades: the theme sets
 * the pace, and a screen's own wait between its fade and the next screen
 * (the mode select's mode intro) is not kept (the owner, 2026-10-02). */
int  transition_paced(void);
int  transition_step(int leaving, int game_step);
int  transition_gone(int level, int *held);
void fade_reset(Fade *f);
/* THE MODE'S PLATE AS ONE MOVEMENT (title.c). The original holds the finished
 * Mode_Intro.str for 421 frames, six seconds of a still picture, and then
 * loads. Here (the owner, 2026-12-29) the mode select hands the clip on: the
 * select loads in the black before it, draws itself unseen under it, and its
 * last frame is Mode_Outro.str's first. mode_lead_allow: a select follows, so
 * the next mode select may; never in faithful mode, CV2Mix or a theme's skin.
 * BETWEEN STAGES TOO (the owner, the same day): the original waits in the
 * black for the result's NextStage voice, three seconds, and holds the plate
 * for 420 frames. An allowed result hands its voice on (mode_lead_carry: 1 when
 * taken) and leaves with its fade; mode_lead_stage then hands the plate on to
 * the next select, 0 when it cannot and the held plate is to run. */
void mode_lead_allow(int on);
int  mode_lead_carry(EzSound *snd);
int  mode_lead_stage(const char *root, const char *mode_name);
int  mode_lead_on(void);
/* Over the frame, above its fade: 1 while the clip has the screen, whose own
 * clock then stands. 0 after it, and it lets the voice go out. */
int  mode_lead_draw(void);
void fade_leave(Fade *f, int frame);
int fade_gone(const Fade *f, int frame);
int fade_level(const Fade *f, int frame);
/* How long the screen's fade-in lasts, and its whole way out (the fade and
 * the gap's hold) - the theme's when it sets them (transition.c). */
int fade_in_frames(const Fade *f);
int fade_out_frames(const Fade *f);
void draw_texture_hgrad(EzTexture *t, float x, float y, float w, float h,
                        unsigned int left, unsigned int right);
void draw_texture(EzTexture *t, float x, float y, float w, float h, unsigned int color);
/* and carried on to a wide canvas's edges where it reaches 640's (select.c);
 * at_left: drawn under the LEFT anchor. */
void draw_texture_wide(EzTexture *t, float x, float y, float w, float h,
                       unsigned int argb, int at_left);
void draw_clip_wide(ez2_bga_clip *c, int frame);
void draw_clip_page(ez2_bga_clip *c, int frame, float gap);
void draw_texture_rot(EzTexture *t, float x, float y, float w, float h, float angle, unsigned int color);
void order_by_allsong(const char *root, const char *mode_name, const char *exe, ez2_songdb *db);
void cv2_fx_stamp(SelectState *st);
void cv2_fx_press(SelectState *st, int which, int kind, const char *name);
void seed_page(const ez2_songdb *full, const char *mode_name, int cat, ez2_songdb *page);
/* The strip's tabs, on the way into a mode's first select; whether `cat` has one. */
void select_tabs_open(SelectState *st, const ez2_songdb *full, const char *mode_name);
int  select_tab_there(const SelectState *st, int cat);
void timefont_draw(int value);
void cv2_timefont_draw(SelectState *st, int value);
void timecount_play(const char *root);
void timefont_free(void);
extern double g_select_asked;
int run_select(ez2_songdb *db, const ez2_songdb *full, const char *root, const char *mode_name, SelectState *st, ez2_song_chart *out, int frame_limit, const char *shot, int auto_pick, int stage, int rounds);
/* screens.c: a manifest screen (ez2/screenspec.h) - screens/<file> beside the
 * executable, a theme's copy overlaying its art. Returns -1 when there is no
 * such manifest, so the caller runs its C; else 0 only when the window
 * closed, like every screen. */
int run_screen_spec(const char *root, const char *mode_name, const char *file,
                    int frame_limit, const char *shot);
/* THE ROLES A C SCREEN ASKS FOR (ez2/screenspec.h). screen_spec_for loads
 * screens/<file> with a theme's overlay (0 when there is none - every helper
 * then answers the fallback). The _ref helpers hand back the manifest's path
 * template for a role, or the code's own; _xy the position the manifest set,
 * or the code's default. screen_clip_open resolves, opens and fills the
 * role's cells (`arg` fills a %s in the path). */
struct ez2_screen_spec;
int          screen_spec_for(const char *file, struct ez2_screen_spec *spec);
const char  *screen_clip_ref(const struct ez2_screen_spec *s, const char *mode_name, const char *role, const char *fallback);
const char  *screen_sound_ref(const struct ez2_screen_spec *s, const char *mode_name, const char *role, const char *fallback);
const char  *screen_texture_ref(const struct ez2_screen_spec *s, const char *mode_name, const char *role, const char *fallback);
const char  *screen_movie_ref(const struct ez2_screen_spec *s, const char *mode_name, const char *role, const char *fallback);
void         screen_clip_xy(const struct ez2_screen_spec *s, const char *role, float *x, float *y);
void         screen_texture_xy(const struct ez2_screen_spec *s, const char *role, float dx, float dy, float *x, float *y);
ez2_bga_clip *screen_clip_open(const struct ez2_screen_spec *s, const char *root, const char *mode_name, const char *role, const char *fallback, const char *arg);
/* The four C screens: a heap spec reloaded per visit, and the path for a
 * literal the code was written with (the manifest's, or the literal). */
struct ez2_screen_spec *screen_spec_reload(struct ez2_screen_spec *old, const char *file);
const char  *screen_role_ref(const struct ez2_screen_spec *s, const char *literal);
EzTexture   *screen_texture_load(const struct ez2_screen_spec *s, const char *path);
/* The rank on the result screen (rankbar.c). */
void rankbar_open(const struct ez2_screen_spec *spec, int duo);
void rankbar_draw(int frames, int duo);
#define RANKUP_TURN  50                 /* the word takes the new colour */
#define RANKUP_PRESS 90                 /* from here a key goes on */
#define RANKUP_TICKS 260
int  rankbar_up(void);                  /* a new colour: its banner is due */
void rankbar_draw_up(int n, int duo, int on);
void rankbar_close(void);

/* The result's ADVANCED page (advanced.c). `r` is its until the close. */
#define ADVANCED_HOLD (60 * 60)         /* the screen waits for its reader so long, at most */
void advanced_open(const struct ez2_screen_spec *spec, const PlayResult *r);
void advanced_turn(int on);
int  advanced_on(void);
void advanced_draw(int since);          /* `since`: frames a black key has been listened to */
void advanced_close(void);
EzTexture *rankbar_lettering(const unsigned char *rgb, int w, int h, int *right);
void advanced_window(EzTexture *mask, EzTexture *art, const float at[4], float open);
/* "+432.1" in the game's digits, with `align` halves of its width left of `x`; additive. */
void       rankbar_number(EzTexture *const digit[10], const char *s, int align, float x, float y, unsigned rgb);
unsigned   rankbar_colour(int tier, int frames);        /* the card rank's */
unsigned   rankbar_lit(unsigned rgb, float a);
/* A chart's tempo in the song select (bpmbar.c): every frame, `path` "" for none;
 * `show` 1 is all of it, 0 or less none. */
void bpmbar_draw(const struct ez2_screen_spec *spec, const char *path, ez2_mode mode, float x, float y, float show);
int  bpmbar_range(const char *path, float *lo, float *hi);
void bpmbar_close(void);
/* scorebar.c: the window for them, `in` 0..1 of its way; and a letter, `size` high. */
void scorebar_draw(const struct ez2_screen_spec *spec, const ScoreRow *row, int n, float in, float light);
void scorebar_letter(const struct ez2_screen_spec *spec, int grade, float x, float y, float size, float light);
void scorebar_close(void);
EzTexture   *screen_texture_open(const struct ez2_screen_spec *s, const char *mode_name, const char *role, const char *fallback, const char *arg);
/* The manifest hot reload (screens.c): the active spec, and the tick the
 * frame pacer gives it. */
void         screen_spec_activate(struct ez2_screen_spec *spec, const char *file);
void         screen_spec_set_root(const char *root);
void         screen_spec_tick(void);
ez2_bga_clip *screen_clip_load(const struct ez2_screen_spec *s, const char *path);
/* An overlay on the play screen (screens.c): a custom manifest's first phase
 * drawn each frame until its press or ticks. */
int  screen_overlay_begin(const char *root, const char *mode_name, const char *file);
void screen_overlay_frame(const EzInputEvent *ev, int nev);
int  screen_overlay_live(void);
void screen_overlay_end(void);
/* THE FLOW FILE (flow.c, ez2/flowspec.h): custom screens inserted at the
 * session's points, and overlays on the play. flow_run returns 0 only when
 * the window closed. */
int  flow_run(const char *root, const char *mode_name, int stage, int after,
              const char *point, int frame_limit, const char *shot);
int  flow_overlay_begin(const char *root, const char *mode_name, int stage, const char *point);
void flow_new_credit(void);
/* A theme's skip of a game screen, or 0 (MODDING.md 5.2 R1): the caller
 * then does not run that screen and takes what it would have decided from
 * the skip (`mode`, `name_rule`). Never in faithful mode. */
struct ez2_flow_insert;
const struct ez2_flow_insert *flow_skip(const char *mode_name, int stage, const char *point);
/* A step's variant - "select.difficulty" -> "none" - or 0 for the original
 * (MODDING.md 5.2 R2); flow_variant_is compares, ignoring case. */
const char *flow_variant(const char *key);
int flow_variant_is(const char *key, const char *value);
/* Forget the loaded flow (screens/flow.ini and the themes' copies), so the
 * next credit reads it again - after the theme list changed. */
void flow_reload(void);
EzSound     *screen_sound_open(const struct ez2_screen_spec *s, const char *root, const char *mode_name, const char *role, const char *fallback);
/* A scene behind a menu screen (screens.c, SCENE-RENDERER.md step 4): the
 * spec's [scene.<role>] opened when settings allow it (0 otherwise, or on
 * failure - every call takes 0). _draw returns 1 when the scene drew, and
 * the screen then skips its own background. _menu sends the state each
 * frame, _event a moment (EZS_HIT_MENU_*). */
typedef struct menu_scene menu_scene;
menu_scene *menu_scene_open(const struct ez2_screen_spec *spec, const char *role);
int         menu_scene_draw(menu_scene *m);
void        menu_scene_menu(menu_scene *m, int item, int count, float scroll);
void        menu_scene_event(menu_scene *m, unsigned hit);
void        menu_scene_close(menu_scene *m);
/* Any value or word for the screen's scene (EZS_SIG_* / EZS_TEXT_*), and
 * the scene itself for the helpers below. */
void        menu_scene_signal(menu_scene *m, unsigned id, float value);
void        menu_scene_text(menu_scene *m, unsigned id, const char *utf8);
ez2_scene  *menu_scene_raw(menu_scene *m);
/* Every scene the theme's screens name, opened, drawn once off screen and
 * closed, at boot (screens.c): their first frames' work done before the
 * game runs. The mode select's words for mode m, for its warm-up
 * (title.c): every name at m = 0, the shown mode's always. */
void        scene_warm_theme(void);
int         screen_has_skin(const char *file);
int         screen_paced_out(const char *file);
void        mode_scene_warm_words(ez2_scene *sc, int m);
void        scene_mode_words(ez2_scene *sc, int m);
/* A SKIN (SKIN-EDITOR-ROADMAP.md A1): _skin_open opens the spec's
 * [scene.skin] when there is one (and settings allow scenes), else its
 * [scene.background] as menu_scene_open does. menu_skin_draw draws a skin
 * over the whole canvas and returns 1 - the screen then draws NOTHING of
 * its own this frame but its fade; 0 for a background scene, no scene, or a
 * skin that failed (the classic screen from then on). menu_scene_draw is
 * the background's draw and does nothing for a skin. */
/* The credits and coins as every skinned screen tells them (P3: data like
 * the rest) - a coin's hit when `*coins_seen` (-1 at first) grew. */
struct ez2_scene;
void        scene_credit_feed(struct ez2_scene *s, int *coins_seen);
/* The classic screen as the pieces of an EZ2SKIN skin (skinexport.c). */
int         skin_export(const char *root, const char *mode_name, const char *screen,
                        const char *outdir);
menu_scene *menu_skin_open(const struct ez2_screen_spec *spec);
menu_scene *menu_skin_open_role(const struct ez2_screen_spec *spec, const char *role);
menu_scene *menu_skin_open_file(const char *file, const char *role);
menu_scene *channel_skin_open(const char *mode_name);
int         menu_skin_draw(menu_scene *m);
int         menu_scene_is_skin(const menu_scene *m);
/* A skin's picture slot fed from a movie role (`movie.bg`): its frame at
 * `seconds`, when the skin shows that slot (SKIN-EDITOR-ROADMAP.md A3). */
void        menu_scene_movie(menu_scene *m, const char *slot, ez2_bga_video *v, double seconds);
/* A named word for the scene's text (`{text.hint}` for a plate's words). */
void        menu_scene_word(menu_scene *m, const char *name, const char *utf8);

/* THE CONTROL DECK (deck.c, MODDING.md 2.11): what each of the cabinet's
 * controls does on a screen NOW, as EZS_ACT_* - a side's keys 1..7, its
 * turntable, pedal and START (DECK_*), and the shared effector row. A
 * screen fills one where it reads its input and hands it over each frame
 * (menu_scene_deck); the scene also hears every control held. */
enum {
    DECK_KEY1 = 0, DECK_KEY7 = 6, DECK_TT = 7, DECK_PEDAL = 8, DECK_START = 9,
    DECK_SIDE = 10
};
typedef struct DeckHints {
    unsigned char side[2][DECK_SIDE];   /* player one's, player two's */
    unsigned char fx[4];                /* EFFECT1..4 */
} DeckHints;
void        deck_hints_clear(DeckHints *h);
/* keys first..last (DECK_KEY1 + n) of `side` do `act` */
void        deck_hints_keys(DeckHints *h, int side, int first, int last, int act);
/* the control on both sides does `act` */
void        deck_hints_both(DeckHints *h, int control, int act);
const char *deck_action_word(int act);
/* Held states, the actions and their words to `s` (0 hints: nothing does
 * anything); _forget when `s` closes. */
void        scene_deck_feed(struct ez2_scene *s, const DeckHints *h);
void        deck_forget(const struct ez2_scene *s);
/* The screen's deck for this frame (sent with the frame's other state). */
void        menu_scene_deck(menu_scene *m, const DeckHints *h);
/* A song's words for a scene: its title (the title plate's words, else
 * the key), level, mode and tier. The original game has no artist. */
void        scene_song_words(ez2_scene *s, const char *key, int level,
                             const char *mode_name, const char *tier);
int run_result(const PlayResult *r, const char *player, const char *root_for_result, int frame_limit, const char *shot, int stage, int rounds);
int run_clip_screen(ez2_bga_clip *clip, const char *sound_path, int hold, int skippable, int frame_limit, const char *shot, const char *credit_root);
int run_mode_intro(const char *root, const char *mode_name, int frame_limit, const char *shot);
int run_mode_interlude(const char *root, const char *mode_name, int frame_limit, const char *shot);
void rank_art_load(RankArt *a);
void rank_art_free(RankArt *a);
void rank_row(const RankArt *a, const ez2_mode_ranking *mr, float x, float y, int c, int white, int alpha);
/* The song select's drawRankTable for another screen (the course wheel). */
void select_rank_table_draw(const char *root, const char *mode_name,
                            const char *key, float x, float y, float dx,
                            int bright);
const char *radio_family(ez2_mode m);
void select_opts_feed(menu_scene *m, SelectState *st, const char *mode_name);
int run_channel_select(const char *root, const char *mode_name, const ez2_stageini *courses, const ez2_course **out, SelectOpts *opts, int frame_limit, const char *shot, int auto_go);
int run_eyecatch(const char *root, const char *mode_name, const char *channel, int stage_no, int frame_limit, const char *shot);
#define NAME_KNOWN (-2)     /* `seat`: the name is a card's, and not asked for */
int run_name_entry(const char *root, const char *mode_name, const char *channel, int seat, char *name_io, size_t name_n, long session_score, int frame_limit, const char *shot);
void testmenu_draw(const ez2_menu *m, const char *hint, const char *hint2);
void testmenu_input_page(const ez2_keyconf *kc);
int keys_default_path(char *out, size_t n);
void run_keymap_page(int frame_limit, const char *shot);
/* THE PORT SETTINGS PAGES (portmenu.c): a hub and its four pages, opened
 * from the test menu's ninth row. portmenu_open builds the hub from what is
 * in force; portmenu_step steps the current row's value (applied, saved);
 * portmenu_enter opens a door - the next page, or NULL off the hub's BACK;
 * portmenu_page opens one by name ("" the hub, "display", "sound",
 * "themes", "input") for EZ2_TEST_PAGE; portmenu_footer draws where the
 * settings are saved. */
/* THE BENCHMARK & TROUBLESHOOT TOOLS (bench.c, BENCHMARK-ROADMAP.md): each
 * runs full screen until TEST; bench_run returns when it is left, its
 * findings in the report. bench_save_report writes the report into the
 * config folder (1 on success, the path into `path`). */
enum { BENCH_INFO, BENCH_PACING, BENCH_MOTION, BENCH_TOOLS };
int         bench_tool_by_name(const char *name);
int         bench_run(int tool, int frame_limit, const char *shot);
int         bench_save_report(char *path, size_t n);
const char *bench_last_saved(void);

/* THE UPDATER'S SCREENS (update.c, platform/common/ezupdate.h). */
void update_title_note(void);
void update_note(char *out, size_t n);
int  update_command(const char *what);
int  run_update(int go_back, int frame_limit, const char *shot);

ez2_menu *portmenu_open(void);
ez2_menu *portmenu_page(const char *name);
int       portmenu_owns(const ez2_menu *m);
void      portmenu_step(ez2_menu *m, int dir);
ez2_menu *portmenu_enter(ez2_menu *m);
void      portmenu_footer(const ez2_menu *m);
void run_video_page(void);
int run_test_menu(const char *root, const char *exe, const ez2_keyconf *kc, int frame_limit, const char *shot);
int run_title(const char *root, const char *exe, const char *shot, int auto_go, int fast);
/* A SONG BETWEEN TITLES (demo.c): one of the game's easy ones plays itself.
 * run_demo's answer is what ended it; demo_wait_frames is how long the title
 * waits for somebody first, 0 = for ever. A START that ended one is left in
 * g_title_start (1, 2), and the title takes it. */
enum { DEMO_OVER, DEMO_P1_START, DEMO_P2_START, DEMO_TEST, DEMO_LEFT };
extern int g_title_start;
int  demo_wait_frames(void);
int  run_demo(const char *root, const char *exe, int bga, const char *shot);
void demo_draw(int tick);               /* PRESS START over it */
int run_mode_select(const char *root, char *mode_out, size_t mode_n, const char *shot, int auto_go);
/* A mode two seated players may play (the mode select's two-player graph). */
int mode_seats_two(int m);
int any_play_key(const EzInputEvent *ev);
int run_total_result(const char *root, const char *mode_name, const char *channel, int channel_level, const StageRec *st, int n, long total, int frame_limit, const char *shot);
int run_game_over(const char *root, const char *mode_name, int frame_limit, const char *shot);
int run_ending(const char *root, const char *mode_name, int frame_limit, const char *shot);
int run_warning_short(const char *root, int frame_limit, const char *shot);
int run_warning(const char *root, int frame_limit, const char *shot);
void reset_chart_state(void);
int play_chart(const PlayOpts *o, PlayResult *res);
void ranking_print(const ez2_ranking *t, int place, const char *key);
/* The whole program: the command line, the session, the exit code. main()
 * is this (exe.c); the editor calls it on a fiber with the platform
 * embedded (platform.h ezPlatformEmbed, EZ2EDIT-ROADMAP.md 7b). */
int ez2play_main(int argc, char **argv);
/* screens.c: re-lays from a changed manifest so far (the editor watches it) */
extern int g_screen_relays;

#endif /* EZ2PLAY_H */

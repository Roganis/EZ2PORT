/* ez2play/play.c - the play screen - the chart in memory, the playfield, and play_chart.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 */
#include "ez2play.h"
#include "../../ez2/screenspec.h"
#include "../../ez2/util.h"
#include "../../ez2/tone.h"
#include "../../ez2/chartpair.h"


typedef struct {
    double   time_ms;
    int      lane;               /* index into the mode's lane list */
    int      track;
    unsigned key_index;
    unsigned char velocity, pan;
    unsigned tick;               /* the note's own time, in chart ticks */
    unsigned hold_ticks;
    /* A catch fruit the paddle missed: judged, but still falling - the
     * original draws it to the field's bottom (measured: fruit to y 478
     * on playcatch_hits, none below the paddle on the port). */
    unsigned char fell;
    double   hold_ms;
    unsigned char kind;          /* the record's kind byte - picks the hold's
                                    instalment step, see ez2/score.h */
    /* Milliseconds per JUDGE tick (1/192 beat) at this note's position. The
     * windows are beat-relative, so every note carries its own conversion -
     * see ez2_tick_ms() and ../../docs/judge-timing.md. */
    double   tick_ms_size;
    int      judged;
    /* The head's grade once pressed (f7 >= 2), EZ2_J_NONE until then or when
     * it expired unhit; and the hold's TAIL - `start + width - 1` in game
     * ticks, width the raw length - with whether it is closed (f8 != 0). A
     * release before the tail is graded against it (0x4268c0). */
    unsigned char head_grade;
    unsigned char tail_done;
    double   tail_ms;
    /* SlotState.rate: 1.0 from the stage setup, 1.00..1.99 under 5D
     * (randomizeHits @0x422a60). It scales this note's distance. */
    float    rate;
    int      moment;             /* g_moments: a BMS song's notes that are one
                                  * sound on two keys, -1 for the rest */
} PlayNote;

typedef struct {
    double   time_ms;
    unsigned key_index;
    unsigned char velocity, pan;
    unsigned char kind;          /* byte 9 - 0x14 cuts on a sample change */
    int      track;
    int      fired;
} AutoNote;

/* A chart VOLUME record (disk type 2, runtime kind 4): the track's +0x18. */
typedef struct {
    double   time_ms;
    int      track;
    int      side;       /* whose lanes hear it, -1 both: with an order of
                          * their own, 2P's lanes carry other records */
    unsigned char value;
} VolEvent;

static PlayNote  g_notes[MAX_NOTES];
static int       g_note_count;
static AutoNote  g_auto[MAX_NOTES];
static int       g_auto_count;
static EzSound  *g_samples[EZ2_EZI_SLOTS];
static VolEvent  g_vols[MAX_NOTES];
static int       g_vol_count;
/* THE ENGINE'S VOICES (ez2/kezvoice.h): a voice belongs to a SAMPLE - two
 * buffers each, handed out round robin - and a track ENTRY points at the one
 * it last bound. Lane entries are 0..EZ2_MAX_LANES-1 (a lane is its track's
 * entry; two fields' copies of one track are two entries), backing tracks
 * sit after them. The platform channels behind the voice ids are made the
 * first time a voice sounds, each bound to its sample for good, so the
 * channel's own stop-on-rebind never fires: whether a sample change cuts is
 * ez2_kez_trigger's call. Two lanes carrying one sample at opposite pans -
 * 11stargazer's paired long notes - get the pair's two buffers. */
static ez2_kez   g_kez;
static EzSound  *g_voice[2 * EZ2_EZI_SLOTS];
/* The stage's loudness trim (ezp_loud_trim), on every voice it opens. */
static double    g_voice_trim_db;
#define KEZ_TRACK_ENTRY(t) (EZ2_MAX_LANES + (t))

/* ---- loading ------------------------------------------------------------ */


/* Load the key tables ONCE, up front, and fail loudly there.
 *
 * Doing it per file made every failure look like a bad file: a mistyped or
 * relative --exe reported "cannot read CHART.ez as a chart", which points at
 * the one thing that was fine. Diagnostics should name the thing that broke. */
/* The tables themselves are ez2_file_read_decrypted's business - it caches one
 * per kind. This only proves, once and early, that they CAN be had. */
int load_keys(const char *exe)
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
const char *find_game_exe(const char *root)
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
/* WHERE THE MEASURE LINES ARE, in chart ticks (ez2_chart_bar_lines): the
 * chart's own beats per measure, not `m * g_tpm` - a 3/4 song drew a line
 * every four beats, and a converted beatmania III chart's bars drifted off
 * its music. */
static unsigned *g_bars;
static int       g_bar_n;
/* Where the chart's stops hold the field still (ez2/scroll.h); none in any chart
 * of the game's own. */
static ez2_stops g_stops;

/* Where `tick` is on the field: what every drawn distance is measured with. */
static double field_tick(double tick)
{
    return g_stops.count ? ez2_stops_view(&g_stops, tick) : tick;
}

/* The chart's measure lines. A stop is no part of a bar, so with any the bars are
 * counted on the field, then put back where they pass. */
static int chart_bars(const ez2_chart *c, unsigned until, unsigned **out)
{
    ez2_chart field;
    int n, t, i;

    if (!g_stops.count || ez2_chart_copy(c, &field) != 0)
        return ez2_chart_bar_lines(c, until, out);
    for (t = 0; t < field.track_count; t++)
        for (i = 0; i < field.tracks[t].note_count; i++) {
            ez2_note *e = &field.tracks[t].notes[i];

            e->tick = (unsigned)field_tick((double)e->tick);
        }
    n = ez2_chart_bar_lines(&field, (unsigned)field_tick((double)until), out);
    for (i = 0; i < n; i++)
        (*out)[i] = (unsigned)ez2_stops_tick(&g_stops, (double)(*out)[i]);
    ez2_chart_free(&field);
    return n;
}

/* The first measure line at or before `tick` (0 when there is none). */
static int bar_from(double tick)
{
    int lo = 0, hi = g_bar_n - 1;

    while (lo < hi) {
        int mid = (lo + hi + 1) / 2;

        if ((double)g_bars[mid] <= tick)
            lo = mid;
        else
            hi = mid - 1;
    }
    return lo;
}

/* THE SCROLL IS PIXELS PER CHART TICK, SO IT HAS TO KNOW HOW LONG A TICK IS.
 * ez2_scroll_offset scales by `48 / beat` for exactly this reason, and every
 * call site used to hand it the constant 48 - right for the twelve thousand
 * shipped charts, which are all 192 to the measure, and wrong the moment a
 * converted chart needs a finer grid. bmson2ez raises the grid on a soflan
 * chart (see its choose_grid), and with the constant in place such a chart
 * scrolled at eighty times the speed. The beat is the chart's own. */
static int chart_beat(void)
{
    return g_tpm >= 4 ? (int)(g_tpm / 4) : EZ2_SCROLL_BEAT;
}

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
    /* THE EFFECTOR ROW IS THE CABINET'S KEYS 6..9: the descriptors give
     * 7StreetMix's sixth and seventh lanes Key=6 and 7 (EF1, EF2) and
     * SpaceMix's four extra lanes 6..9, and those are the buttons the
     * cabinet has there - the KEY6/KEY7 channels above are a keyboard's
     * way of reaching the same lanes. Measured 2026-09-08 (tools/oracle):
     * the original clears 7K and 14K on presses of these buttons; the
     * port dropped them. */
    case EZ_IN_EFFECT1: return 6;
    case EZ_IN_EFFECT2: return 7;
    case EZ_IN_EFFECT3: return 8;
    case EZ_IN_EFFECT4: return 9;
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

/* EZ2_TRACE_VOICES, read once: a getenv per keysound takes the C library's
 * environment lock on Windows (PERF-REVIEW.md S5). */
static int trace_voices(void)
{
    static int on = -1;

    if (on < 0)
        on = getenv("EZ2_TRACE_VOICES") != 0;
    return on;
}

/* The platform channel behind a voice id, made at the stage's load (or on
 * first use, for one that was not) and bound to its sample for good. */
static EzSound *kez_voice(int v)
{
    int id = EZ2_KEZ_VOICE_ID(v);

    if (v < 0 || id >= EZ2_EZI_SLOTS || !g_samples[id])
        return 0;
    if (!g_voice[v]) {
        g_voice[v] = ezSoundChannel();
        if (g_voice[v] && !ezSoundChannelBind(g_voice[v], g_samples[id])) {
            ezSoundFree(g_voice[v]);
            g_voice[v] = 0;
        }
        if (g_voice[v] && g_voice_trim_db != 0.0)
            ezSoundTrim(g_voice[v], g_voice_trim_db);
    }
    return g_voice[v];
}

/* One note sounds on `entry`: m40fbf0, setVolume, setPan, m40f520 - the
 * sequence applyEvent's kind 1 and reseedLane both run. */
static void kez_sound(int entry, int pan_pos, unsigned id, int vol, int pan,
                      int flag)
{
    ez2_kez_play pl;
    EzSound *v;
    int loaded = id < EZ2_EZI_SLOTS && g_samples[id] != 0;

    ez2_kez_set_pan_pos(&g_kez, entry, pan_pos);
    pl = ez2_kez_trigger(&g_kez, entry, (int)id, loaded, vol, pan, flag);
    if (pl.stop != EZ2_KEZ_NONE && g_voice[pl.stop])
        ezSoundStop(g_voice[pl.stop]);
    v = kez_voice(pl.voice);
    if (trace_voices())
        printf("voice: entry %d id %u -> buffer %d level %d pan %d%s%s\n",
               entry, id, pl.voice, pl.level, pl.pan,
               pl.stop != EZ2_KEZ_NONE ? " (cut the old one)" : "",
               v ? "" : " (nothing to play)");
    if (!v)
        return;
    ezSoundTrigger(v, pl.level, pl.pan, 0);
}

static int lane_pan_pos(int lane);

/* A PLAYED NOTE SOUNDS, at `now_ms`: on its lane's own entry - unless it is
 * one of a BMS song's twins and the other key has just spoken for both. */
static ez2_kez_moment g_moments[MAX_NOTES / 2];
static int            g_moment_count;

static void note_sound(const PlayNote *p, double now_ms)
{
    if (p->moment >= 0 &&
        !ez2_kez_moment_sounds(&g_moments[p->moment], p->lane, now_ms))
        return;
    kez_sound(p->lane, lane_pan_pos(p->lane), p->key_index, p->velocity,
              p->pan, p->kind);
}

static int cmp_vol(const void *a, const void *b)
{
    double x = ((const VolEvent *)a)->time_ms, y = ((const VolEvent *)b)->time_ms;
    return x < y ? -1 : (x > y ? 1 : 0);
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
ez2_font g_font;
int      g_font_ok;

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

/* Find the twins: one player's notes with one sample on one tick, in a song
 * that came from BMS (ez2/kezvoice.h says why only those). `g_notes` is
 * sorted by time, so a tick's notes are neighbours. */
static void moments_find(const char *chart_path)
{
    char key[EZ2_LOUD_KEY], song[EZ2_LOUD_KEY];
    int i, j;

    g_moment_count = 0;
    if (!ez2_loud_chart_key(chart_path, key, sizeof key, song, sizeof song) ||
        !ez2_usersongs_is_bms(song))
        return;
    for (i = 0; i < g_note_count; i++) {
        PlayNote *p = &g_notes[i];

        if (p->lane < 0 || p->lane >= EZ2_MAX_LANES)
            continue;
        for (j = i + 1; p->moment < 0 && j < g_note_count &&
                        g_notes[j].time_ms <= p->time_ms; j++) {
            PlayNote *q = &g_notes[j];
            int k;

            if (q->tick != p->tick || q->key_index != p->key_index ||
                q->lane == p->lane || q->lane < 0 || q->lane >= EZ2_MAX_LANES ||
                g_lane_player[q->lane] != g_lane_player[p->lane])
                continue;
            ez2_kez_moment_reset(&g_moments[g_moment_count]);
            p->moment = g_moment_count++;
            for (k = j; k < g_note_count && g_notes[k].time_ms <= p->time_ms; k++)
                if (g_notes[k].tick == p->tick &&
                    g_notes[k].key_index == p->key_index &&
                    g_notes[k].lane >= 0 && g_notes[k].lane < EZ2_MAX_LANES &&
                    g_lane_player[g_notes[k].lane] == g_lane_player[p->lane])
                    g_notes[k].moment = p->moment;
        }
    }
    if (g_moment_count)
        printf("  one sound on two keys: %d times, heard once\n", g_moment_count);
}
static int           g_scroll_split;

/* ---- TWO FIELDS -----------------------------------------------------------
 *
 * Two players is two FIELDS, and the original draws them from two different
 * panel files: `STYLE_<mode>N_0.pvi` on the left and `_1` on the right, each
 * with its own tracks, gauge, score, combo and target bar, with the battle
 * meter between them. Recorded on the original for the first time
 * (scripts/two5k.osc): 1P's panel art is `1p_*` at x 18..190, 2P's is `2p_*`
 * at 428..500, and `battle_obj` / `battle_counter` sit at 260..290.
 *
 * `lanes[]` is one flat list - slot 0's lanes then slot 1's - because the
 * judge, the note store and the scroll are all keyed by that index already.
 * What the SKIN needs is different: each player's lanes are tracks 0..n-1 of
 * THEIR OWN panel, so a flat lane 7 is that player's track 0. These two maps
 * are what every per-lane skin call goes through. */
static ez2_skin     *g_skin_p[EZ2_PLAYERS];
static unsigned char g_lane_track[EZ2_MAX_LANES];
/* FOR A SKIN (SKIN-EDITOR-ROADMAP.md B): what each lane is (EZS_LANE_*, by
 * the chart track it plays), sent once a stage; and the last judged
 * press's timing per player, 1 early / 2 late, for the FAST / SLOW hits. */
static unsigned char g_lane_role[EZ2_MAX_LANES];
static int           g_scene_roles_sent;
static int           g_scene_timing[EZ2_PLAYERS];
static int           g_two_players;   /* the stage has two seats - see lane_pan_pos */
/* THE READY COUNT IS RUNNING. Its own frames draw the field, but not the
 * measure GRID: the original draws no measure line at all through the count,
 * where the port drew one for every one of its 379 frames - the boundary at
 * tick 0, sitting on the judgement line because the chart clock has not
 * started. Measured in every keys mode (2026-09-10: 379 draws against zero
 * on 5K, Ruby, 7K, the 5K course and RadioMix alike; EZ2Catch, which draws
 * no grid, is the one that does not show it). */
static int           g_ready_counting;
/* The CV2 entry's sub-kind - the original's g_mixStyle @0x1b2ebc8 - or -1
 * outside CV2. NOT g_mix_style, which is the panel-style cycler: 7 here is
 * StreetMix1st, which has no READY count, its own GaugeOver clip, a credit
 * plate at 740 and its own hold instalment count. */
static int           g_cv2_kind = -1;
static int           g_field_anchor_p[EZ2_PLAYERS];

/* A BEATMANIA III BACKGROUND CHANGES PICTURE AS YOU PLAY, and for the generic
 * scenes - which is what most of that set draws - it IS the whole animation:
 * the setup thread runs once and every later picture is a reaction to a note
 * (../BM3-BGA.md). Fed nothing they are correct and completely still, so
 * every judgement is forwarded. Harmless on every other background kind. */
/* ACCUMULATED OVER THE FRAME, NOT FIRED PER NOTE. The original collects the
 * judged lanes into two masks and calls once a frame (FUN_8003caf4 fills them,
 * FUN_8007a638 acts on them); a hit steps the cut list ON BY ONE, so firing
 * per note runs a chord straight through several cuts and a dense chart
 * through the whole list every second - each picture replaced before it can
 * be seen. */
static unsigned int g_bga_hits;
static int g_bga_missed;

static void bga_judge(ez2_bga *b, int lane, int judgement)
{
    if (b == 0)
        return;
    /* A MISS IS A NOTE THAT WENT UNHIT, AND NOTHING ELSE. `EZ2_J_FAIL` is a
     * key pressed where no note was, and an instalment of a hold let go - both
     * EZ2 ideas that beatmania III's background has no notion of: what reaches
     * it is a mask of notes the player did not take (FUN_8007a638's third
     * argument). Counting a wrong key as a miss restarts the reaction
     * animation far more often than the arcade would, and the reaction is a
     * full-screen one, so it flashes instead of playing. */
    if (judgement == EZ2_J_MISS || judgement == EZ2_JUDGE_UNHIT)
        g_bga_missed = 1;
    else if (judgement != EZ2_J_FAIL)
        g_bga_hits |= 1u << (lane & 7);
}

/* THE GAME, TOLD TO THE SCENE (SCENE-RENDERER.md step 2), once a frame
 * after the frame's judgements. The score is compared with last frame's
 * rather than hooked at each judgement site, so none of them changes: a
 * count that went up is a hit of that kind, the combo falling is a break, a
 * lane going down is a key press. Presentation only - it reads and sends. */
typedef struct {
    long counts[6];
    long combo;
    int  down[EZ2_MAX_LANES];
    int  failed, ended;
    char grade[16], rate[24];       /* the words last sent (G7) */
} scene_feed_state;

static void scene_feed(ez2_scene *s, scene_feed_state *st, const ez2_score *sc,
                       long notes, const int *down, int lanes, int player,
                       double song_ms, double song_len_ms, int failed)
{
    /* ez2_judgement -> EZS_HIT_* (0 = EZ2_J_NONE, a stray: no hit) */
    static const int kind[6] = { -1, EZS_HIT_KOOL, EZS_HIT_COOL, EZS_HIT_GOOD,
                                 EZS_HIT_FAIL, EZS_HIT_MISS };
    /* PLAYER TWO'S CHANNELS are player one's ids plus a fixed offset; the
     * song's progress and the stage's clear or failure are the whole
     * stage's, sent once, with player one. */
    const unsigned vo = player ? EZS_SIG_P2 : 0u, ho = player ? EZS_HIT_P2 : 0u;
    int j, L, k = 0, held = 0, mine = 0, judged = 0;

    for (j = EZ2_J_KOOL; j <= EZ2_J_MISS; j++)
        if (sc->counts[j] > st->counts[j]) {
            ez2_scene_hit(s, ho + (unsigned)kind[j], -1, song_ms);
            judged = 1;
        }
    if (judged)
        ez2_scene_hit(s, ho + EZS_HIT_JUDGEMENT, -1, song_ms);
    memcpy(st->counts, sc->counts, sizeof st->counts);
    if (g_scene_timing[player]) {
        /* the value stands until the next judged press: a COOL's clip
         * picks its FAST or SLOW plate by it (G4) */
        ez2_scene_signal(s, vo + EZS_SIG_TIMING, g_scene_timing[player] == 1 ? 1.0f : 0.0f);
        ez2_scene_hit(s, ho + (g_scene_timing[player] == 1 ? EZS_HIT_FAST : EZS_HIT_SLOW),
                      -1, song_ms);
        g_scene_timing[player] = 0;
    }
    ez2_scene_signal(s, vo + EZS_SIG_TARGET_SWAY,
                     ez2_skin_target_sway(g_skin_p[player] ? g_skin_p[player] : g_skin_p[0]));

    if (sc->combo < st->combo && st->combo > 0)
        ez2_scene_hit(s, ho + EZS_HIT_COMBO_BREAK, -1, song_ms);
    if (sc->combo / 100 > st->combo / 100)
        ez2_scene_hit(s, ho + EZS_HIT_COMBO_100, -1, song_ms);
    st->combo = sc->combo;

    /* This player's lanes, numbered from 0 within its own side. */
    if (lanes > EZ2_MAX_LANES)
        lanes = EZ2_MAX_LANES;
    for (L = 0; L < lanes; L++) {
        if ((int)g_lane_player[L] != player)
            continue;
        if (down[L] && !st->down[L])
            ez2_scene_hit(s, ho + EZS_HIT_KEY_PRESS, L, song_ms);
        st->down[L] = down[L];
        held += down[L] != 0;
        mine++;
        if (k < EZS_SIG_LANES)
            ez2_scene_signal(s, vo + EZS_SIG_LANE_1 + (unsigned)k, down[L] ? 1.0f : 0.0f);
        k++;
    }

    if (player == 0) {
        if (failed && !st->failed)
            ez2_scene_hit(s, EZS_HIT_STAGE_FAIL, -1, song_ms);
        st->failed = failed;
        if (!failed && !st->ended && song_len_ms > 0 && song_ms >= song_len_ms) {
            ez2_scene_hit(s, EZS_HIT_STAGE_CLEAR, -1, song_ms);
            st->ended = 1;
        }
        ez2_scene_signal(s, EZS_SIG_PROGRESS,
                         song_len_ms > 0 ? (float)(song_ms < 0 ? 0.0
                                                   : song_ms > song_len_ms ? 1.0
                                                   : song_ms / song_len_ms)
                                         : 0.0f);
    }

    ez2_scene_signal(s, vo + EZS_SIG_COMBO, notes > 0 ? (float)sc->combo / (float)notes : 0.0f);
    ez2_scene_signal(s, vo + EZS_SIG_COMBO_COUNT, (float)sc->combo);
    ez2_scene_signal(s, vo + EZS_SIG_GAUGE, sc->gauge_max > 0 ? sc->gauge / sc->gauge_max : 0.0f);
    ez2_scene_signal(s, vo + EZS_SIG_RATE, (float)(ez2_score_rate(sc, notes) / 100.0));
    /* THE PORT'S OWN READOUT as words (G7): `{grade}` and `{rate}` ("S
     * 98.52%") for a theme that wants them - the port no longer draws the
     * line itself (draw_playfield) - sent when they change */
    {
        double rt = ez2_score_rate(sc, notes);
        const char *g = ez2_score_grade_name(sc, ez2_score_grade(sc, notes));
        char r[24];

        snprintf(r, sizeof r, "%d.%02d%%", (int)rt, (int)(rt * 100) % 100);
        if (g && strcmp(g, st->grade) != 0) {
            ez2_scene_text(s, player ? EZS_TEXT_P2_GRADE : EZS_TEXT_GRADE, g);
            snprintf(st->grade, sizeof st->grade, "%s", g);
        }
        if (strcmp(r, st->rate) != 0) {
            ez2_scene_word(s, player ? "p2 rate" : "rate", r);
            snprintf(st->rate, sizeof st->rate, "%s", r);
        }
    }
    ez2_scene_signal(s, vo + EZS_SIG_KEYS_HELD, mine > 0 ? (float)held / (float)mine : 0.0f);
    ez2_scene_signal(s, vo + EZS_SIG_GRADE, (float)ez2_score_grade(sc, notes));
    ez2_scene_signal(s, vo + EZS_SIG_SCORE, (float)sc->score);
    ez2_scene_signal(s, vo + EZS_SIG_MAX_COMBO, (float)sc->max_combo);
    ez2_scene_signal(s, vo + EZS_SIG_CLEARED,
                     (player == 0 ? st->ended : 0) && !failed ? 1.0f : 0.0f);
}

/* EVERY NOTE JUDGED THIS FRAME, WITH ITS LANE, for the scene's bursts: a
 * note whose `judged` went up since last frame, graded by its head -
 * EZ2_J_NONE there is a note that expired unhit, a MISS. Like scene_feed
 * it compares, so no judgement site changes; a stray press (FAIL with no
 * note) has no lane and no burst. */
static unsigned char g_scene_judged[MAX_NOTES];

static void scene_judged_send(ez2_scene *s)
{
    static const unsigned kind[6] = { EZS_HIT_MISS, EZS_HIT_KOOL, EZS_HIT_COOL,
                                      EZS_HIT_GOOD, EZS_HIT_FAIL, EZS_HIT_MISS };
    int i;

    for (i = 0; i < g_note_count; i++) {
        const PlayNote *n = &g_notes[i];
        int now = n->judged != 0;

        if (now && !g_scene_judged[i])
            ez2_scene_note_judged(s, n->lane,
                                  kind[n->head_grade < 6 ? n->head_grade : 0]);
        g_scene_judged[i] = (unsigned char)now;
    }
}

/* THE EZ2DJ 1st BACKGROUND'S JUDGEMENT SWAP hears every judgement the keys
 * commit is handed - EZ2DJSink2::v0 @0x4202f0 calls m45cb20 beside
 * m42fd90, for heads pressed or expired and for releases, and for the kind
 * 7..12 notes the commit then ignores - and acts on COOL-or-better and on
 * MISS only, so a FAIL does not use up its ten-frame debounce. The first
 * of those in a frame is the one that counts. */
static int g_bga_notice;

/* The chart clock for an EZ2DJ 1st background (ez2_bga_retime): a chart
 * tick to milliseconds from the song's start, on this chart's tempo map. */
static double bga_chart_ms(void *ctx, unsigned int tick)
{
    return ez2_tempo_ms(&g_tempo, tick, *(const unsigned int *)ctx);
}

static void bga_notice(ez2_judgement j)
{
    int g;

    if (j < EZ2_J_KOOL || j > EZ2_J_MISS || g_bga_notice)
        return;
    g = EZ2_GAME_GRADE(j);
    if (g >= 4 || g == 1)
        g_bga_notice = g;
}

/* THE BACKGROUND ACROSS THE CANVAS, by the layout's taste (the comment at
 * the play loop's draw): COVER, NATIVE, or BACKDROP. Drawn the same way for
 * the screen and for a skin's `bga` picture (SKIN-EDITOR-NEXT.md G5), so a
 * skin showing that picture over the whole canvas shows what the classic
 * screen would. */
static void bga_draw_layout(ez2_bga *bga, double at)
{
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

static int track_for_lane(int lane);

/* THE PRESS BEAMS' LEVELS for a skin: each lane's beam 0..1 as the classic
 * skin grows and shrinks it from the .pvi's own speeds, lanes across the
 * field from the left (EZS_SIG_BEAM_1). A skinned stage draws no classic
 * field, so nothing else ticks the classic skins: `tick` does it here. */
static void scene_beams(ez2_scene *s, int lane_count, double now_ms, const int *lane_down,
                        int players, int tick)
{
    int pl;

    for (pl = 0; pl < players && pl < EZ2_PLAYERS; pl++) {
        ez2_skin *sk = g_skin_p[pl];
        int down_pl[EZ2_MAX_LANES], L, k, n, lanes = lane_count;
        const int *down = lane_down;
        float lv[EZS_SIG_LANES];

        if (!sk)
            continue;
        if (players > 1) {
            /* the field's own lanes, by its tracks (draw_playfield's rule) */
            memset(down_pl, 0, sizeof down_pl);
            lanes = 0;
            for (L = 0; L < lane_count && L < EZ2_MAX_LANES; L++) {
                if ((int)g_lane_player[L] != pl)
                    continue;
                down_pl[track_for_lane(L)] = lane_down ? lane_down[L] : 0;
                lanes++;
            }
            down = down_pl;
        }
        if (tick)
            ez2_skin_tick(sk, now_ms, down, lanes);
        n = ez2_skin_beam_levels(sk, lv, EZS_SIG_LANES);
        for (k = 0; k < n; k++)
            ez2_scene_signal(s, (pl ? EZS_SIG_P2 : 0u) + EZS_SIG_BEAM_1 + (unsigned)k, lv[k]);
    }
}

/* THE STAGE'S BACKGROUND AS A VIDEO FILE (--bga-out OUT --ffmpeg PATH
 * [--bga-fps N]): EZ2SKIN asks for it to show a recorded play's own BGA
 * behind a skin in its preview. What the classic screen lays out across
 * the canvas (bga_draw_layout), at half size, one frame every 1/fps of
 * song time (repeated when the loop falls behind, so the file keeps the
 * song's clock), piped into ffmpeg - the port itself encodes nothing. */
#ifdef _WIN32
#define bga_popen(c) _popen(c, "wb")
#define bga_pclose _pclose
#else
#define bga_popen(c) popen(c, "w")
#define bga_pclose pclose
#endif
static FILE           *g_bga_pipe;
static int             g_bga_failed, g_bga_w, g_bga_h;
static double          g_bga_next;
static EzCanvasTarget *g_bga_ct;

static void bga_out_close(void)
{
    if (g_bga_pipe) {
        bga_pclose(g_bga_pipe);
        g_bga_pipe = 0;
        printf("bga-out: %s written\n", g_bga_out);
    }
}

static void bga_out_frame(ez2_bga *bga, double at)
{
    unsigned char *px, *frame;
    int cw = SCREEN_W, ch = SCREEN_H, w = 0, h = 0, x, y, fps;

    if (!g_bga_out || !bga || g_bga_failed || at < 0.0)
        return;
    fps = g_bga_out_fps > 0 ? g_bga_out_fps : 15;
    if (!g_bga_pipe) {
        char cmd[4096];

        ezGetCanvas(&cw, &ch);
        g_bga_w = (g_bga_full ? cw : cw / 2) & ~1;
        g_bga_h = (g_bga_full ? ch : ch / 2) & ~1;
        /* --bga-encode replaces the preview's encoder with the caller's own
         * arguments (a whole-song render for publishing wants it lossless),
         * placed after the frames' input so it may add
         * inputs of its own. */
        snprintf(cmd, sizeof cmd,
                 "\"%s\" -loglevel error -y -f rawvideo -pix_fmt rgb24 -s %dx%d -r %d -i - "
                 "%s \"%s\"",
                 g_bga_ffmpeg ? g_bga_ffmpeg : "ffmpeg", g_bga_w, g_bga_h, fps,
                 g_bga_encode ? g_bga_encode
                              : "-c:v libx264 -preset veryfast -crf 26 -pix_fmt yuv420p",
                 g_bga_out);
        g_bga_ct = ezCanvasTargetNew();
        g_bga_pipe = g_bga_ct ? bga_popen(cmd) : 0;
        if (!g_bga_pipe) {
            printf("bga-out: cannot start %s\n", g_bga_ffmpeg ? g_bga_ffmpeg : "ffmpeg");
            g_bga_failed = 1;
            return;
        }
        atexit(bga_out_close);
        g_bga_next = 0.0;
    }
    if (at < g_bga_next)
        return;
    ezGetCanvas(&cw, &ch);
    if (!ezCanvasTargetBegin(g_bga_ct, cw, ch))
        return;
    ezFillRect(0, 0, 0, 0, 0xff000000u);
    bga_draw_layout(bga, at);
    px = ezScreenPixels(&w, &h);
    ezCanvasTargetEnd();
    frame = px ? (unsigned char *)malloc((size_t)g_bga_w * g_bga_h * 3) : 0;
    if (!frame) {
        free(px);
        return;
    }
    if (g_bga_full)                     /* the canvas as it is, RGB */
        for (y = 0; y < g_bga_h; y++)
            for (x = 0; x < g_bga_w; x++) {
                const unsigned char *p = px + ((size_t)(y < h ? y : h - 1) * w +
                                               (x < w ? x : w - 1)) * 4;
                unsigned char *q = frame + ((size_t)y * g_bga_w + x) * 3;
                q[0] = p[0]; q[1] = p[1]; q[2] = p[2];
            }
    /* a 2x2 box down to half size, RGB */
    else for (y = 0; y < g_bga_h; y++)
        for (x = 0; x < g_bga_w; x++) {
            int c, sx = x * 2 < w - 1 ? x * 2 : w - 2, sy = y * 2 < h - 1 ? y * 2 : h - 2;
            for (c = 0; c < 3; c++) {
                const unsigned char *p = px + ((size_t)sy * w + sx) * 4 + c;
                frame[((size_t)y * g_bga_w + x) * 3 + c] =
                    (unsigned char)((p[0] + p[4] + p[(size_t)w * 4] + p[(size_t)w * 4 + 4] + 2) / 4);
            }
        }
    while (at >= g_bga_next) {
        if (fwrite(frame, 1, (size_t)g_bga_w * g_bga_h * 3, g_bga_pipe) == 0) {
            g_bga_failed = 1;
            break;
        }
        g_bga_next += 1.0 / fps;
    }
    free(frame);
    free(px);
}

static void bga_flush(ez2_bga *b, double seconds)
{
    if (b) {
        if (g_bga_hits)
            ez2_bga_hit(b, g_bga_hits);
        if (g_bga_missed)
            ez2_bga_miss(b);
        if (g_bga_notice)
            ez2_bga_judge(b, g_bga_notice, seconds);
    }
    g_bga_hits = 0;
    g_bga_missed = 0;
    g_bga_notice = 0;
}

static ez2_skin *skin_for_lane(int lane)
{
    if (lane < 0 || lane >= EZ2_MAX_LANES)
        return g_skin_p[0];
    return g_skin_p[g_lane_player[lane]] ? g_skin_p[g_lane_player[lane]]
                                         : g_skin_p[0];
}

/* THE DEMO'S HANDS: how long the button of the note `j` stays down. A long note
 * to its end, another for a tap one can see, and always up before the lane's
 * next note, or two quick ones would be one light. */
static double demo_release(int j)
{
    const PlayNote *p = &g_notes[j];
    double off = p->hold_ticks ? p->tail_ms : p->time_ms + 120.0;
    int k;

    for (k = j + 1; k < g_note_count && g_notes[k].time_ms < off + 50.0; k++)
        if (g_notes[k].lane == p->lane && g_notes[k].time_ms > p->time_ms) {
            double gap = g_notes[k].time_ms - p->time_ms;

            return p->time_ms + (gap > 100.0 ? gap - 50.0 : gap / 2.0);
        }
    return off;
}

static int track_for_lane(int lane)
{
    if (lane < 0 || lane >= EZ2_MAX_LANES)
        return 0;
    return (int)g_lane_track[lane];
}

/* TWO PLAYERS SPLIT THE KEYSOUNDS BETWEEN THE SPEAKERS, and the rule is in
 * the stage setup rather than anywhere near the mixer. PlayerSlot::beginStage
 * @0x4305a0 (../../src/stagesetup.cpp), and its catch and GF twins, open with
 *
 *     (a quoted block of the reconstruction is left out of this copy)
 *
 * - only when two players are seated, and per slot. The clock's slot 17 is
 * KEZPlayer::setEntryPan @0x40fb70, which does NOT set the pan: it sets the
 * entry's pan POSITION at +0x20, the bias `setPan` @0x40f550 then folds into
 * every later pan the notes carry (ez2/mixparam.c is that function). A bias
 * of 0 collapses any note's pan to hard left and one of 0x7f to hard right,
 * so player one's whole lane set comes out of the left speaker and player
 * two's out of the right, whatever the chart wrote per note. With ONE player
 * the loop never runs and the notes keep their own pan - which is why this is
 * a two-player-only rule and not a mixer default.
 *
 * The backing track is not in either player's TrackList and is not panned.
 *
 * WHAT IS DELIBERATELY NOT COPIED: the engine's sound entries are indexed by
 * the chart TRACK and both players' lanes carry the same tracks, so on the
 * cabinet the two share one voice per track and each hit cuts the other's.
 * The owner listened to it (2026-09-09) and called it what it is - "not
 * pleasant and pretty much a bug" - so the port keeps a voice per LANE and
 * both sides sound independently. The pan below is the same code's intent,
 * which is worth having; the cutting is not. ../../NEEDS-OWNER.md item L. */
static int lane_pan_pos(int lane)
{
    if (!g_two_players || lane < 0 || lane >= EZ2_MAX_LANES)
        return EZ2_PAN_CENTRE;
    return g_lane_player[lane] ? 0x7f : 0;
}

/* The wrong-key walk's view of the notes (ez2_judge_stray): a note's start
 * and its widest window, `miss_ticks` judge ticks at its own tempo. Each side
 * has its own copy of the chart (on the cabinet, its own bank of tracks), so
 * the other side's notes are on no track of this one's. */
typedef struct StrayView { const ez2_song_ini *ini; int player; } StrayView;

static int stray_note(const void *ctx, int i, int *track, double *start_ms,
                      double *win_ms)
{
    const StrayView *v = (const StrayView *)ctx;
    int lane;

    if (i < 0 || i >= g_note_count)
        return 0;
    lane = g_notes[i].lane;
    *track    = lane >= 0 && lane < EZ2_MAX_LANES &&
                (int)g_lane_player[lane] == v->player ? g_notes[i].track : -1;
    *start_ms = g_notes[i].time_ms;
    *win_ms   = (double)v->ini->miss_ticks * g_notes[i].tick_ms_size;
    return 1;
}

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
void optpanel_draw(ez2_bga_clip *panel, int *keycache, ez2_mode mode,
                   int page, const int vals[EZ2_OPTROW_COUNT], float dx,
                   int frames)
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
    /* ScratchMix's two: f_bff18 and f_bff20 (songselectctor.cpp:1357-1400) */
    static const char *const kSwitchIcon[] = { "SWITCH_OFF", "SWITCH" };
    static const char *const kDimIcon[] = { "4D_OFF", "4D_on", "5D_on" };
    /* g_37dcee8, two sets (songselectctor.cpp:1405-1426): f_bff34 in the two
     * modes with a turntable for each hand, f_bff64 everywhere else. */
    static const char *const kAutoLR[] = {
        "AUTOS_off", "AUTOS_L", "AUTOS_R", "AUTOS_on"
    };
    static const char *const kAutoSP[] = {
        "AUTO_SPEDAL_OFF", "AUTO_SCRATCH_ON", "AUTO_PEDAL_ON", "AUTO_SPEDAL_ON"
    };
    char ip[256];
    int cell, idx[3], key;
    ez2_optrow rows[3];

    if (!panel)
        return;
    if (page < 1)
        page = 1;       /* shut, and sliding away: g_37dced4 is back at 0 */

    /* WHICH COUNTER EACH CELL SHOWS is the mode's handler's (its setCell
     * block - ez2/selectopts.h): 5KeyMix's page one is arrangement, skin
     * and the fixed AUTO_DISABLE, ScratchMix's fader, arrangement, switch. */
    for (cell = 0; cell < 3; cell++) {
        int v;

        rows[cell] = ez2_select_cell_row(mode, page, cell + 4);
        v = rows[cell] != EZ2_OPTROW_NONE ? vals[rows[cell]] : 0;
        switch (rows[cell]) {
        case EZ2_OPTROW_ORDER:  v = (v >= 0 && v < 11) ? v : 0; break;
        case EZ2_OPTROW_SKIN:   v = v % 12;                      break;
        case EZ2_OPTROW_FADER:  v = v & 3;                       break;
        case EZ2_OPTROW_PANEL:  v = v & 3;                       break;
        case EZ2_OPTROW_AUTO:   v = v & 3;                       break;
        case EZ2_OPTROW_BGA:    v = v % 3;                       break;
        case EZ2_OPTROW_SWITCH: v = v & 1;                       break;
        case EZ2_OPTROW_DIM:    v = v % 3;                       break;
        case EZ2_OPTROW_CATCHER:   v = v % 7;                    break;
        case EZ2_OPTROW_CATCHSKIN: v = v % 10;                   break;
        case EZ2_OPTROW_TURN:      v = v & 1;                    break;
        case EZ2_OPTROW_CATCH4D:   v = v & 1;                    break;
        default:                v = 0;                           break;
        }
        idx[cell] = v;
    }
    /* One key over the page and all three indices - a cell is only re-set
     * when something it shows MOVED, because set_texture reloads the image
     * from disk. The mode is fixed for the screen's life. */
    key = (page << 24) | (idx[0] << 16) | (idx[1] << 8) | idx[2];
    if (*keycache != key) {
        if (mode == EZ2_MODE_RUBY)          /* its one page: f_bfe58 */
            snprintf(ip, sizeof ip, "system\\SongSelect\\Effector\\"
                     "EFFECTOR_CATE_x.bmp");
        else
            snprintf(ip, sizeof ip,
                     "system\\SongSelect\\Effector\\EFFECTOR_CATE_%d.bmp", page);
        ez2_bga_clip_set_texture(panel, 3, 0, ip);

        for (cell = 0; cell < 3; cell++) {
            int v = idx[cell];

            switch (rows[cell]) {
            case EZ2_OPTROW_ORDER:
                snprintf(ip, sizeof ip, "system\\SongSelect\\Effector\\"
                         "EFFECTOR_%s.bmp", kOptIcon[v]);
                break;
            case EZ2_OPTROW_SKIN:
                snprintf(ip, sizeof ip, "system\\SongSelect\\Effector\\"
                         "EFFECTOR_NOTE_%02d.bmp", v + 1);  /* the ctor loads i+1 */
                break;
            case EZ2_OPTROW_FADER:
                snprintf(ip, sizeof ip, "system\\SongSelect\\Effector\\"
                         "EFFECTOR_%s.bmp", kFadeIcon[v]);
                break;
            case EZ2_OPTROW_PANEL:
                snprintf(ip, sizeof ip, "system\\SongSelect\\Effector\\"
                         "Effector_%s.bmp", kRevIcon[v]);
                break;
            case EZ2_OPTROW_BGA:
                snprintf(ip, sizeof ip, "system\\SongSelect\\Effector\\"
                         "EFFECTOR_%s.bmp", kBgIcon[v]);
                break;
            case EZ2_OPTROW_AUTO:
                snprintf(ip, sizeof ip, "system\\SongSelect\\Effector\\"
                         "EFFECTOR_%s.bmp",
                         mode == EZ2_MODE_SPACE || mode == EZ2_MODE_14RADIO
                             ? kAutoLR[v] : kAutoSP[v]);
                break;
            case EZ2_OPTROW_SWITCH:
                snprintf(ip, sizeof ip, "system\\SongSelect\\Effector\\"
                         "EFFECTOR_%s.bmp", kSwitchIcon[v]);
                break;
            case EZ2_OPTROW_DIM:
                snprintf(ip, sizeof ip, "system\\SongSelect\\Effector\\"
                         "EFFECTOR_%s.bmp", kDimIcon[v]);
                break;
            /* EZ2CATCH's, loaded only when f78 == 10 (songselectctor.cpp
             * :1233): skin and catcher at i + 1, turn off/on, and 4D
             * off/on at f_bfe3c[0..1]. */
            case EZ2_OPTROW_CATCHER:
                snprintf(ip, sizeof ip, "system\\SongSelect\\Effector\\"
                         "Effector_catch_player%d.bmp", v + 1);
                break;
            case EZ2_OPTROW_CATCHSKIN:
                snprintf(ip, sizeof ip, "system\\SongSelect\\Effector\\"
                         "Effector_catch_skin%d.bmp", v + 1);
                break;
            case EZ2_OPTROW_TURN:
                snprintf(ip, sizeof ip, "system\\SongSelect\\Effector\\"
                         "Effector_catch_turn_%s.bmp", v ? "on" : "off");
                break;
            case EZ2_OPTROW_CATCH4D:
                snprintf(ip, sizeof ip, "system\\SongSelect\\Effector\\"
                         "EFFECTOR_4D_%s.bmp", v ? "on" : "off");
                break;
            default:                                 /* f_bff54 */
                snprintf(ip, sizeof ip, "system\\SongSelect\\Effector\\"
                         "EFFECTOR_AUTO_DISABLE.bmp");
                break;
            }
            ez2_bga_clip_set_texture(panel, cell + 4, 0, ip);
        }
        *keycache = key;
    }
    if (ez2_bga_clip_frames(panel) > 0)
        ez2_bga_clip_draw_at(panel, frames % ez2_bga_clip_period(panel),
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

/* THE OPTION TABLE, one per player, published at the stage's start
 * (ez2/optword.h). What the draw reads from it: the fader colours, the hold
 * debit, and - through the note rates and g_lane_rate - 4D and 5D. */
static ez2_optwords g_ow[EZ2_PLAYERS];
/* Panel::resetLanes' per-lane factor, 0.5..2.5 under 4D, 1.0 otherwise. */
static float        g_lane_rate[EZ2_MAX_LANES];
/* CV2Mix scrolls off the player's RUNG, not the percent (Panel::update2
 * @0x429dd0's `g_1b2eb6c` arm), and the rung is per player. */
static int          g_cv2_scroll;
static int          g_rung[EZ2_PLAYERS];
/* REVERSE: the director's ctor sets g_d36cb0 and every quad on the play
 * screen mirrors vertically - except the background, whose draws save and
 * zero it (src/bgupdate.cpp). The original has one flag; here each player's
 * own field turns by their own row, and what the two share - the count, the
 * battle meter, the credit plate - only when both chose it. A 2P who chose
 * nothing follows 1P, so 1P's REVERSE still turns the whole screen. */
static int          g_reverse[EZ2_PLAYERS];
/* The variant-trimmed song name (g_songInfoName), for 11ambit's floor. */
static char         g_song_stem[160];

static const ez2_optwords *ow_for_lane(int lane)
{
    if (lane < 0 || lane >= EZ2_MAX_LANES)
        return &g_ow[0];
    return &g_ow[g_lane_player[lane] ? 1 : 0];
}

/* The percent the rung scrolls at - every rung is a multiple of 0.25, so
 * this is exact - which is how the percent-based scroll below is told it. */
static int rung_pct(int side)
{
    return (int)(ez2_speed_rate(g_rung[side]) * 100.0f + 0.5f);
}

/* THE TWO BOOSTS, HEARD. The director's sink (EZ2DJ and Catch alike,
 * commands 0x1b/0x1c) writes the BASS or TREBLE level into the sound card's
 * mixer - 0x85d4 / 0xc293 on, 0x5938 / 0xaaaa off - and the card's tone
 * controls do the rest. The port's mixer carries the shelves itself
 * (ez2/tone.h), at the strength ToneGain sets. */
static void fx_tone(const FxPanel *fx)
{
    double bass, treble;

    ez2_tone_boosts(fx->bass_on, fx->treble_on, g_cfg.tone_gain / 100.0,
                    &bass, &treble);
    ezAudioTone(bass, treble);
}

#define BOTH 2                  /* players, where a side is asked for */

/* ONE PRESS OF SPEED KEY 9 (dir +1) OR 10 (dir -1) IN CV2MIX, both halves
 * of what the sink does with it. EZ2DJMainGameDirector::m422f20 @0x422f20
 * steps the EFFECTOR's index - up to 20, or 3 on StreetMix1st; down to 0,
 * or 2 on 11ambit - which is only what the readout shows. EZ2DJSink3::v0
 * @0x4236f0 then hands the key to every player, and PlayerSlot::m42ee40
 * @0x42ee40 steps that player's RUNG, 0..20 with neither special case -
 * which is what the notes move by. The two can therefore part company
 * (StreetMix1st's index stops at 3; its rung does not). */
static void cv2_speed_key(FxPanel *fx, int who, int dir, int *pct, int *pct2)
{
    int ix = fx->speed_index;
    int p;

    if (who == 1)
        ;                       /* the readout is not 2P's */
    else if (dir > 0) {
        ix++;
        if (g_cv2_kind != 7) {
            if (ix >= 0x15)
                ix = 0x14;
        } else if (ix >= 4) {
            ix = 3;
        }
    } else {
        ix--;
        if (ez2_speed_min_index(g_song_stem) == 2) {
            if (ix < 2)
                ix = 2;
        } else if (ix < 0) {
            ix = 0;
        }
    }
    fx->speed_index = ix;
    for (p = 0; p < EZ2_PLAYERS; p++)
        if (who == BOTH || who == p)
            g_rung[p] = ez2_rung_step(g_rung[p], dir, 1);
    *pct  = rung_pct(0);
    *pct2 = rung_pct(1);
}

/* WHOSE DIAL. The effector row is the cabinet's and turns both, each from where
 * it is; a player's own START, or their card reader, turns theirs alone. The
 * field is one scroll until the two part, and 2P's then goes on from the shared
 * one: its own has not been followed. With one player there is one dial. */
static void dial_turn(FxPanel *fx, int who, int by, int duo, int *pct, int *pct2)
{
    if (!duo || (who == 0 && ez2_faithful()))
        who = BOTH;
    if (g_cv2_scroll) {
        cv2_speed_key(fx, who, by > 0 ? 1 : -1, pct, pct2);
    } else {
        if (who != 1)
            *pct = ez2_speed_step_by(*pct, by);
        if (!duo)
            *pct2 = *pct;
        else if (who != 0)
            *pct2 = ez2_speed_step_by(*pct2, by);
    }
    if (duo && *pct != *pct2 && !g_scroll_split) {
        g_scroll[1] = g_scroll[0];
        g_scroll_split = 1;
    }
}

/* THE LANE COVERS (ez2/lanecover.h), one a side, as the card readers have them:
 * over the notes and what the skin draws on the lanes, under the judgement, the
 * combo and the rest. The plate slides, so its lower edge is what is seen of it
 * at any height. The LIFT is the same from below: the field goes up with its
 * line, as one (ez2_skin_set_lift), and the plate fills what it leaves. Never in faithful mode, which has no readers. */
static ez2_covers g_cover_said[EZ2_PLAYERS];    /* as the panel last had them */
static struct Cover {
    EzTexture     *tex;
    int            design, w, h;        /* what `tex` is of */
    unsigned char *px;                  /* the next one, being painted */
    int            next, nw, nh, row;
    float          unit;
} g_cover[EZ2_PLAYERS][2];                     /* the cover, the lift */

static int green_number(int number, int p)
{
    return ez2_cover_number(cards_cover(p), number);
}

static void cover_free(void)
{
    struct Cover *v = &g_cover[0][0];
    int k;

    for (k = 0; k < 2 * EZ2_PLAYERS; k++, v++) {
        if (v->tex)
            ezTextureFree(v->tex);
        free(v->px);
    }
    memset(g_cover, 0, sizeof g_cover);
    memset(g_cover_said, 0, sizeof g_cover_said);
}

/* The plate in the design and size asked for, a few rows a frame while another
 * is up or none is wanted yet, so that showing it in a song is ready; at once
 * for a song that begins with it. */
static void cover_make(struct Cover *v, int on, int up, int design, float field_w, float field_h)
{
    float unit = (float)ezOutputHeight() / 480.0f;
    int w, h, to;

    if (unit < 1.0f) unit = 1.0f;
    if (unit > 4.0f) unit = 4.0f;
    w = (int)(field_w * unit + 0.5f);
    h = (int)(field_h * unit + 0.5f);
    if (w < 1 || h < 1 || (v->tex && v->design == design && v->w == w && v->h == h)) {
        free(v->px);
        v->px = 0;
        return;
    }
    if (!v->px || v->next != design || v->nw != w || v->nh != h) {
        free(v->px);
        v->px = malloc((size_t)w * (size_t)h * 4);
        if (!v->px)
            return;
        v->next = design;
        v->nw = w;
        v->nh = h;
        v->unit = unit;
        v->row = 0;
    }
    to = v->tex || !on ? v->row + 1 + 16000 / w : h;       /* 16000 points: about a millisecond and a half */
    if (to > h)
        to = h;
    ez2_cover_paint(design, up, w, h, v->unit, v->row, to, v->px);
    v->row = to;
    if (to < h)
        return;
    if (v->tex)
        ezTextureFree(v->tex);
    v->tex = ezTextureFromPixels(v->px, w, h);
    v->design = design;
    v->w = w;
    v->h = h;
    free(v->px);
    v->px = 0;
}

/* The span a player's plates work in: the field's top to its line, as authored. */
static int cover_span(ez2_skin *sk, float *top, float *jy)
{
    *top = ez2_skin_field_top(sk);
    if (*top < 0.0f)
        *top = 0.0f;
    *jy = ez2_skin_judge_y(sk);
    return *jy - *top >= 32.0f;
}

/* `at` percent of it, on a row of the screen: sharp. */
static float cover_rows(float span, int at)
{
    float unit = (float)ezOutputHeight() / 480.0f;

    if (unit <= 0.0f)
        unit = 1.0f;
    return floorf(span * (float)at / 100.0f * unit + 0.5f) / unit;
}

/* How far this player's line is up, in the game's pixels. */
static float lift_of(int pl, ez2_skin *sk)
{
    const ez2_cover *c = &cards_cover(pl)->lift;
    float top, jy;

    return c->on && cover_span(sk, &top, &jy) ? cover_rows(jy - top, c->at) : 0.0f;
}

/* The cover, or with `up` the lift's plate. A field's lanes, side by side, are
 * covered together, SpaceMix's three banks too (their bars are drawn over it); a
 * mode with a bank at each edge has a plate on each. EZ2CATCH's thirteenth lane
 * is under its frame, and its field goes on below the line. */
static void cover_draw(int pl, ez2_skin *sk, int lane_count, int catch_field, int up)
{
    struct Cover *v = &g_cover[pl][up];
    const ez2_cover *c = up ? &cards_cover(pl)->lift : &cards_cover(pl)->cover;
    float x0[EZ2_MAX_LANES], x1[EZ2_MAX_LANES], top, jy, y0, y1, v0, h;
    int i, k, n = 0, src, dst;

    if (!c->at || !cover_span(sk, &top, &jy))
        return;
    for (i = 0; i < lane_count && i < EZ2_MAX_LANES; i++) {
        float a, b;

        if ((int)g_lane_player[i] != pl || !ez2_skin_lane_enabled(sk, track_for_lane(i)))
            continue;
        a = ez2_skin_lane_x(sk, track_for_lane(i));
        b = a + ez2_skin_lane_w(sk, track_for_lane(i));
        for (k = 0; k < n; k++)             /* joins what it touches */
            if (a <= x1[k] + 14.0f && b >= x0[k] - 14.0f) {
                a = a < x0[k] ? a : x0[k];
                b = b > x1[k] ? b : x1[k];
                n--;
                x0[k] = x0[n];
                x1[k] = x1[n];
                k = -1;
            }
        x0[n] = a;
        x1[n++] = b;
    }
    if (!n)
        return;
    if (catch_field && x1[0] - x0[0] > 440.0f)
        x1[0] = x0[0] + 432.0f;
    y0 = top;
    y1 = top + cover_rows(jy - top, c->at);
    h = jy - top;
    if (up) {
        y1 = catch_field ? ez2_skin_lane_bottom(sk, track_for_lane(0)) : ez2_skin_line_bottom(sk);
        y0 = (catch_field ? jy : y1) - lift_of(pl, sk);
        h = y1 - top;
    }
    cover_make(v, c->on, up, c->design, x1[0] - x0[0], h);
    if (!v->tex || !c->on || y1 <= y0)
        return;
    v0 = up ? 0.0f : 1.0f - (y1 - y0) / h;
    ezGetBlend(&src, &dst);
    ezSetBlend(2, 1);                       /* it hides what is under it */
    ezBindTexture(0, v->tex);
    for (k = 0; k < n; k++) {
        const float xy[8] = { x0[k], y0, x1[k], y0, x1[k], y1, x0[k], y1 };
        const float uv[4] = { 0.0f, v0, 1.0f, (y1 - y0) / h };

        ezDrawQuad(xy, uv, 0xffffffffu);
    }
    ezBindTexture(0, 0);
    ezSetBlend(src, dst);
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

/* WHERE A NOTE IS ON ITS FIELD: the head's y, the drawn tail's y and the
 * tail in chart ticks, for the field's judge row `jy`. One function for
 * the 2D field below and the scene's snapshot (scene_field_send), so the
 * two can never place a note differently. */
static void note_field_y(const PlayNote *n, double now_tick, float jy,
                         float *y, float *hold_top, double *hold_tail)
{
    const ez2_scroll *sc = scroll_for_lane(n->lane);
    float lr = g_lane_rate[n->lane];

    now_tick = field_tick(now_tick);
    *y = ez2_scroll_y(sc, jy, field_tick((double)n->tick), now_tick, n->rate, lr);
    /* THE BAR STOPS SHORT OF ITS TAIL: m42a630 debits the width
     * by 12 game ticks, 24 with SRANDOM's word up, before it
     * places anything - a quarter of that in chart ticks. */
    *hold_tail = n->hold_ticks
               ? (double)(n->tick + n->hold_ticks) -
                 /* the catch drawer m46fbb0 has no debit (0x46fbb0..ca3) */
                 (g_catch_paddle ? 0.0
                                 : ez2_optwords_hold_debit(ow_for_lane(n->lane)) / 4.0)
               : (double)n->tick;
    if (*hold_tail < (double)n->tick)
        *hold_tail = (double)n->tick;
    *hold_top = n->hold_ticks
              ? ez2_scroll_y(sc, jy, field_tick(*hold_tail), now_tick, n->rate, lr)
              : *y;
}

/* THE SCENE DRAWS THE FIELD this frame (EZ2_SCENE_FIELD and the scene drew):
 * the bed, the measure grid, the notes and the press beams are its; the
 * key panel, judgements, combo, score and gauge stay the port's, on top.
 * Set per frame, so a scene that fails hands the field straight back. */
static int g_scene_field;

/* THE FIELD, TOLD TO THE SCENE (step 3): every note the 2D field would
 * show, by the same position and the same skips, as fractions of its
 * field - 0 at the judge row, 1 at the field's top - and every lane's
 * centre and width across its player's field. Returns 0 when the library
 * cannot take a field. */
static int scene_field_send(ez2_scene *scene, double now_tick, int lane_count,
                            const int *lane_down)
{
    static EzsNote notes[1024];
    static EzsNoteBeam beams[1024];
    EzsLane lanes[EZ2_MAX_LANES];
    float fx0[EZ2_PLAYERS], fx1[EZ2_PLAYERS];
    int i, L, n = 0, nl = 0, pl;

    if (lane_count > EZ2_MAX_LANES)
        lane_count = EZ2_MAX_LANES;
    for (pl = 0; pl < EZ2_PLAYERS; pl++) {
        fx0[pl] = 1e9f;
        fx1[pl] = -1e9f;
    }
    for (L = 0; L < lane_count; L++) {
        ez2_skin *sk = skin_for_lane(L);
        float lx, lw;

        pl = (int)g_lane_player[L];
        if (!sk || pl < 0 || pl >= EZ2_PLAYERS ||
            !ez2_skin_lane_enabled(sk, track_for_lane(L)))
            continue;
        lx = ez2_skin_lane_x(sk, track_for_lane(L));
        lw = ez2_skin_lane_w(sk, track_for_lane(L));
        if (lx < fx0[pl]) fx0[pl] = lx;
        if (lx + lw > fx1[pl]) fx1[pl] = lx + lw;
    }
    for (L = 0; L < lane_count; L++) {
        ez2_skin *sk = skin_for_lane(L);
        float lx, lw, span;

        pl = (int)g_lane_player[L];
        if (!sk || pl < 0 || pl >= EZ2_PLAYERS || fx1[pl] <= fx0[pl] ||
            !ez2_skin_lane_enabled(sk, track_for_lane(L)))
            continue;
        span = fx1[pl] - fx0[pl];
        lx = ez2_skin_lane_x(sk, track_for_lane(L));
        lw = ez2_skin_lane_w(sk, track_for_lane(L));
        lanes[nl].x = (lx + lw * 0.5f - fx0[pl]) / span;
        lanes[nl].w = lw / span;
        lanes[nl].lane = (int16_t)L;
        lanes[nl].player = (uint8_t)pl;
        lanes[nl].held = (uint8_t)(lane_down && lane_down[L] ? 1 : 0);
        nl++;
    }
    for (i = 0; i < g_note_count && n < (int)(sizeof notes / sizeof notes[0]); i++) {
        const PlayNote *nt = &g_notes[i];
        ez2_skin *sk = skin_for_lane(nt->lane);
        float jy, top, y, hold_top, span;
        double hold_tail;
        int k;

        if (nt->judged && nt->hold_ticks == 0 && !nt->fell)
            continue;
        if (!sk || !ez2_skin_lane_enabled(sk, track_for_lane(nt->lane)))
            continue;
        for (k = 0; k < nl && lanes[k].lane != nt->lane; k++)
            ;
        if (k == nl)
            continue;
        jy = ez2_skin_judge_y(sk);
        top = ez2_skin_field_top(sk);
        span = jy - top;
        if (span <= 0.0f)
            continue;
        note_field_y(nt, now_tick, jy, &y, &hold_top, &hold_tail);
        if (y > jy && !g_catch_paddle)
            y = jy;                   /* the head stops on the line, as drawn */
        notes[n].head = (jy - y) / span;
        notes[n].tail = (jy - hold_top) / span;
        /* The field's own window, a little wider: gone below the line or
         * not yet above the top. */
        if (notes[n].tail < -0.1f || notes[n].head > 1.1f)
            continue;
        notes[n].x = lanes[k].x;
        notes[n].w = lanes[k].w;
        notes[n].lane = (int16_t)nt->lane;
        notes[n].player = lanes[k].player;
        notes[n].flags = (uint8_t)((nt->hold_ticks ? EZS_NOTE_HOLD : 0) |
                                   ((nt->kind & 15) << EZS_NOTE_KIND_SHIFT));
        /* its beam, as ez2_skin_draw_note draws it at this rate: each
         * screen span (top, length) as a lower edge and a length in the
         * field's heights */
        {
            const ez2_scroll *bs = scroll_for_lane(nt->lane);
            float px[6];

            memset(&beams[n], 0, sizeof beams[n]);
            if (ez2_skin_note_beams(sk, track_for_lane(nt->lane), y, hold_top,
                                    bs ? bs->base * bs->rate * g_lane_rate[nt->lane] : 0.0f,
                                    px)) {
                beams[n].up_base = (jy - (px[0] + px[1])) / span;
                beams[n].up_len = px[1] / span;
                beams[n].down_base = (jy - (px[2] + px[3])) / span;
                beams[n].down_len = px[3] / span;
                beams[n].body_base = (jy - (px[4] + px[5])) / span;
                beams[n].body_len = px[5] / span;
            }
        }
        n++;
    }
    if (!g_scene_roles_sent) {
        ez2_scene_lane_roles(scene, g_lane_role, lane_count);
        g_scene_roles_sent = 1;
    }
    /* THE MEASURE LINES, as the 2D field's grid places them (draw_playfield):
     * every boundary on each player's field, by that player's scroll once
     * the speeds split; none through the ready count. */
    {
        EzsMeasure lines[64];
        int nm = 0;

        for (pl = 0; pl < EZ2_PLAYERS && g_bar_n > 0 && !g_ready_counting; pl++) {
            ez2_skin *sk = g_skin_p[pl];
            const ez2_scroll *sc = &g_scroll[g_scroll_split ? pl : 0];
            float jy, top, span;
            int m = bar_from(now_tick) - 1;

            if (!sk || fx1[pl] <= fx0[pl])
                continue;
            jy = ez2_skin_judge_y(sk);
            top = ez2_skin_field_top(sk);
            span = jy - top;
            if (span <= 0.0f)
                continue;
            for (; nm < (int)(sizeof lines / sizeof lines[0]) && m < g_bar_n; m++) {
                float y;

                if (m < 0)
                    continue;
                y = ez2_scroll_y(sc, jy, field_tick((double)g_bars[m]),
                                 field_tick(now_tick), 1.0f, 1.0f);
                if (y < top - 200.0f)
                    break;
                if (y >= top && y <= jy) {
                    lines[nm].at = (jy - y) / span;
                    lines[nm].player = (uint8_t)pl;
                    memset(lines[nm].pad, 0, sizeof lines[nm].pad);
                    nm++;
                }
            }
        }
        ez2_scene_measures(scene, lines, nm);
    }
    {
        int took = ez2_scene_field(scene, notes, n, lanes, nl);

        ez2_scene_note_beams(scene, beams, n);
        return took;
    }
}

/* One chart record as a note to play on `lane`. */
static void play_note_make(PlayNote *p, const ez2_note *e, int lane, int track,
                           unsigned tpm)
{
    double when = ez2_tempo_ms(&g_tempo, e->tick, tpm) + LEAD_IN_MS;

    p->time_ms   = when;
    p->rate      = 1.0f;
    p->moment    = -1;
    p->lane      = lane;
    p->track     = track;
    p->key_index = e->key_index;
    p->velocity  = e->velocity;
    p->pan       = e->pan;
    p->tick      = e->tick;
    p->hold_ticks = ez2_note_hold_ticks(e);
    p->hold_ms   = p->hold_ticks
                 ? ez2_tempo_ms(&g_tempo, e->tick + p->hold_ticks,
                                tpm)
                   + LEAD_IN_MS - when
                 : 0.0;
    p->kind      = e->unknown;
    p->tick_ms_size = ez2_tick_ms(ez2_tempo_bpm_at(&g_tempo, e->tick));
    p->judged    = 0;
    p->head_grade = EZ2_J_NONE;
    p->tail_done = 0;
    /* `start + width - 1` in game ticks: the raw length (the
     * hold plus its bias of 6) at four game ticks a chart tick,
     * less one. */
    p->tail_ms   = p->hold_ticks
                 ? ez2_tempo_ms(&g_tempo, e->tick + p->hold_ticks + 6,
                                tpm)
                   + LEAD_IN_MS - p->tick_ms_size
                 : 0.0;
}

/* One player's order onto their chart. `who` is "" or "2P ". */
static void order_chart(ez2_chart *c, const ez2_lane_map *lm, int order,
                        ez2_mode mode, ez2_rng *rng, const char *who, int gds_ok)
{
    ez2_order_option opt = (ez2_order_option)order;
    int swaps;

    if (opt == EZ2_OPT_NONE) {
        if (who[0])
            printf("order: %sOFF\n", who);
        return;
    }
    if (!ez2_order_option_available(mode, opt))
        printf("order: note - %s's own menu does not offer %s "
               "(its cycler skips that value); applying it anyway\n",
               ez2_mode_name(mode), ez2_order_option_name(opt));
    swaps = ez2_note_order_apply_option(c, lm, opt, mode, rng);
    printf("order: %s%s -> %d swap%s%s\n", who, ez2_order_option_name(opt),
           swaps < 0 ? 0 : swaps, swaps == 1 ? "" : "s",
           gds_ok ? "" : "  (no .gds: control ids unknown, "
                         "the mirrors by id are no-ops)");
}

static void draw_playfield(int lane_count, double now_ms, double now_tick,
                           const int *lane_down, const ez2_score *sc,
                           const ez2_song_ini *ini, long total_notes,
                           const char *last_judge, double last_judge_at,
                           const ez2_score *sc_p2)
{
    float field_w = 44.0f * lane_count;
    float x0 = (SCREEN_W - field_w) * 0.5f;
    char line[96];
    int i, lh;
    int pl, players = (sc_p2 && g_skin_p[1]) ? 2 : 1;

    /* ONE FIELD PER PLAYER, IN TURN, which is the order the original draws
     * them: its whole left field - bed, grid, notes, panel, score, gauge -
     * then its whole right one (measured, two5k). Each is a skin of its own
     * with its own anchor, so the loop is around the field and not inside
     * it. `players` is 1 unless a second skin actually loaded, which keeps
     * every one-player path exactly as it was. */
    for (pl = 0; pl < players; pl++) {
    ez2_skin *g_skin = g_skin_p[pl];
    const ez2_score *scp = pl ? sc_p2 : sc;
    /* THE KEYS THIS FIELD ANSWERS TO. `lane_down` is indexed by the flat
     * lane list - both players' lanes end to end - and a skin's press beam
     * and pressed-panel art are indexed by ITS OWN lane number. Handing the
     * flat array to the second field lit player one's hands on player two's
     * panel and left player two's own keys dark. */
    int down_pl[EZ2_MAX_LANES];
    const int *down = lane_down;
    int lanes_pl = lane_count;

    if (players > 1) {
        int L;

        memset(down_pl, 0, sizeof down_pl);
        lanes_pl = 0;
        for (L = 0; L < lane_count && L < EZ2_MAX_LANES; L++) {
            if ((int)g_lane_player[L] != pl)
                continue;
            down_pl[track_for_lane(L)] = lane_down ? lane_down[L] : 0;
            lanes_pl++;
        }
        down = down_pl;
    }

    if (g_skin) {
        ezSetFlipY(g_reverse[pl]);
        /* THE GAME'S OWN FIELD: geometry, art and effects all come from the
         * skin; this function only places the notes on it. */
        float jy = ez2_skin_judge_y(g_skin);
        float top = ez2_skin_field_top(g_skin);

        /* THE FIELD IS ONE RIGID GROUP and it moves as one - lanes, notes,
         * key panel, gauge, score, combo, bombs. Every coordinate below stays
         * in design space; the anchor puts the group against the canvas edge
         * the .pvi says it belongs to. */
        ezPushAnchor(g_field_anchor_p[pl]);

        ez2_skin_set_lift(g_skin, g_scene_field ? 0.0f : lift_of(pl, g_skin));
        ez2_skin_set_text_fade(g_skin, cards_cover(pl)->combo, cards_cover(pl)->judge);
        ez2_skin_tick(g_skin, now_ms, down, lanes_pl);
        /* The groove light pulses on the beat - one period per quarter at
         * the tempo under the needle. */
        {
            unsigned tk = ez2_tempo_tick_at_ms(&g_tempo, now_ms - LEAD_IN_MS,
                                               g_tpm);
            float bpm = ez2_tempo_bpm_at(&g_tempo, tk);

            if (bpm > 1.0f)
                ez2_skin_set_beat(g_skin, 60000.0 / (double)bpm);
        }
        if (!g_scene_field)
            ez2_skin_draw_bed(g_skin);
        ez2_skin_lift_push(g_skin);         /* the notes go up with their line */
        /* EVERYTHING BELOW IS PLACED IN TICKS, not milliseconds - the game's
         * own metric (ez2/scroll.h). A note's distance from the line is
         * `(note.tick - now_tick) * 1.6 * speed`, and the tempo never enters
         * it: that is what keeps a beat the same height in a fast section and
         * a slow one. The cull is by SCREEN POSITION for the same reason -
         * a time window would cull a different set at every tempo. */
        /* The measure grid, under the notes (the panel draw @0x42dab0's
         * order): every boundary whose scrolled y is on the field. */
        if (g_bar_n > 0 && !g_ready_counting && !g_scene_field) {
            /* THE GRID IS PER PLAYER ONCE THE SPEEDS DIFFER: a boundary is
             * at a different height for each side. Each field is a skin of
             * its own and draws its own lines, on its own side - and only
             * those: it used to draw the other side's as well. */
            const ez2_scroll *sc = &g_scroll[g_scroll_split ? pl : 0];
            int m = bar_from(now_tick) - 1;

            for (; m < g_bar_n; m++) {
                float y;

                if (m < 0)
                    continue;
                y = ez2_scroll_y(sc, jy, field_tick((double)g_bars[m]),
                                 field_tick(now_tick), 1.0f, 1.0f);
                if (y < top - 200.0f)
                    break;                       /* past the top, and rising */
                if (y >= top && y <= jy)
                    ez2_skin_draw_measure(g_skin, y);
            }
        }
        for (i = 0; !g_scene_field && i < g_note_count; i++) {
            PlayNote *n = &g_notes[i];
            float y, hold_top;
            double hold_tail;

            if (n->judged && n->hold_ticks == 0 && !n->fell)
                continue;
            /* A CAUGHT LONG FRUIT IS EATEN: m46fbb0 returns 0 once both
             * ends are graded (`f7 >= 5 && f8 >= 5`, 0x46fc5a). */
            if (g_catch_paddle && n->hold_ticks && n->judged && !n->fell &&
                n->tail_done)
                continue;
            if ((int)g_lane_player[n->lane] != pl)
                continue;             /* this pass is one player's field */
            if (!ez2_skin_lane_enabled(skin_for_lane(n->lane), track_for_lane(n->lane)))
                continue;
            note_field_y(n, now_tick, jy, &y, &hold_top, &hold_tail);
            /* CULL BY THE TAIL, not by the head. m42a630 @0x42a630 tests the
             * TOP of the bar against the field's bottom (`if (yTop >= bottom)
             * return 0;`) and its own top against the window above - so a
             * long note stays on screen for as long as any part of it is,
             * which is what a hold IS. The port tested the head's y, so a
             * hold vanished the moment its head passed the line however much
             * of its body was still coming: "they disappear sooner than
             * their actual range". */
            /* THE WINDOW ABOVE IS THE SPRITE'S OWN HEIGHT, not forty: the
             * drawers return 2 when `e->f08 - vh > y` - the note's top edge
             * a whole texture height above the field's top - so a 6-pixel
             * bar enters at -6 and the catch's 128-pixel fruit at -128
             * (measured: catch notes born at y -127.5 on the original,
             * -69.5 on the port). `y` here is the head's centre. */
            {
                float nh = ez2_skin_note_h(skin_for_lane(n->lane), track_for_lane(n->lane));

                if (nh <= 0.0f)
                    nh = 80.0f;
                /* The catch drawer's y is the fruit's BOTTOM (its quad is
                 * drawn from y - vh), so the same `f08 - vh > y` test lets
                 * a fruit in with its top two heights above the field
                 * (measured: 64-pixel fruit born at -128). */
                /* And below: the tap drawer returns 0 once the note's top
                 * edge passes the track's bottom (`yv >= f10 + f08`), 375
                 * on 5K and 480 on the catch field - the port cut at the
                 * judge row + 40, which dropped the falling fruit at the
                 * paddle (measured: 19,600 note-frames against 12,300). */
                /* (on the catch field y is the fruit's BOTTOM - see
                 * ez2_skin_judge_y - so its top is y - nh) */
                if (g_catch_paddle
                        ? (hold_top - nh >= ez2_skin_lane_bottom(skin_for_lane(n->lane), track_for_lane(n->lane)) ||
                           y < top - nh)
                        : (hold_top - nh * 0.5f >= ez2_skin_lane_bottom(skin_for_lane(n->lane), track_for_lane(n->lane)) ||
                           y < top - nh * 0.5f))
                    continue;
            }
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
            if (y > jy && !g_catch_paddle) y = jy;   /* the head stops on the line - a fruit does not */
            /* ...unless it is a long fruit being caught: m473c60 stores
             * `offset = now - start` at the catch and m46fbb0 advances the
             * bar's start by it (0x46fbd0), so its bottom stays on the
             * catcher and the body shortens into it until the tail. */
            if (g_catch_paddle && n->hold_ticks && n->judged && !n->fell &&
                y > jy)
                y = jy;
            {
                const ez2_scroll *bs = scroll_for_lane(n->lane);
                /* The fader words (m4270a0 @0x4270a0) in GAME ticks - the
                 * chart's x4, the beat's too - at the head and the drawn
                 * tail: the tap drawer's colour and the hold's cStart /
                 * cEnd. */
                unsigned gnow = (unsigned)(field_tick(now_tick) * 4.0);
                unsigned gper = (unsigned)chart_beat() * 4u;
                const ez2_optwords *ow = ow_for_lane(n->lane);
                unsigned ch = ez2_optwords_note_color(ow, gnow,
                                                      (unsigned)(field_tick((double)n->tick) * 4.0),
                                                      gper);
                unsigned ct = n->hold_ticks
                            ? ez2_optwords_note_color(ow, gnow,
                                  (unsigned)(field_tick(hold_tail) * 4.0), gper)
                            : ch;

                ez2_skin_draw_note(skin_for_lane(n->lane), track_for_lane(n->lane), y, hold_top, n->judged,
                                   bs ? bs->base * bs->rate * g_lane_rate[n->lane] : 0.0f,
                                   ch, ct);
            }
        }
        if (!g_scene_field)
            ez2_skin_draw_auto(g_skin);
        ez2_skin_lift_pop(g_skin);
        if (!g_scene_field)
            cover_draw(pl, g_skin, lane_count, g_catch_paddle, 1);
        if (!g_scene_field)
            ez2_skin_draw_panel(g_skin);      /* catch only: over the fruit */
        if (g_catch_paddle)
            ez2_skin_draw_paddle(g_skin, g_paddle_x, g_paddle_half,
                                 lane_count, g_paddle_open);
        else if (!g_scene_field)
            ez2_skin_draw_press(g_skin, down);
        cover_draw(pl, g_skin, lane_count, g_catch_paddle, 0);
        ez2_skin_draw_front(g_skin, scp->score, scp->max_combo, scp->combo,
                            (float)(scp->gauge / scp->gauge_max));

        ezPopAnchor();
    }
    }   /* one field per player */
    ezSetFlipY(g_reverse[0] && g_reverse[1]);

    if (g_skin_p[0]) {
        /* THE GAME'S FIELD DRAWS NOTHING OF THE PORT'S OWN. A grade and rate
         * line ("S 98.52%") sat at the bottom-right corner here, which the
         * original has no counterpart for ("there is still a percentage of
         * clear showing on the bottom right during gameplay that shouldn't
         * exist", the owner, cabinet 2026-10-02). A theme that wants it has
         * the {grade} / {rate} words (scene_feed). The bare field below is
         * the debug view and keeps its HUD. */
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
                          field_tick((double)n->tick),
                          field_tick(now_tick), n->rate, g_lane_rate[n->lane]);
        lx = x0 + 44.0f * n->lane;
        if (y < -40.0f || y > SCREEN_H + 40.0f)
            continue;

        if (n->hold_ticks) {
            hold_top = ez2_scroll_y(scroll_for_lane(n->lane),
                                    (float)JUDGE_LINE,
                                    field_tick((double)(n->tick + n->hold_ticks)),
                                    field_tick(now_tick), n->rate, g_lane_rate[n->lane]);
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

int font_decode(void *ctx, const char **s, EzTextGlyph *g)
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

/* The samples that are read, given their voices: for `ms` at most, or with a
 * negative one all of them, however long they take. */
static void samples_in(double ms, int *count)
{
    const double t0 = ezTimeMsF();
    EzSound *snd = 0;
    int note;

    while ((note = samples_take(&snd)) != -1) {
        if (note < 0) {
            if (ms >= 0.0)
                return;
            ezSleepMs(1);
            continue;
        }
        g_samples[note] = snd;
        if (snd) {
            kez_voice(EZ2_KEZ_VOICE(note, 0));
            kez_voice(EZ2_KEZ_VOICE(note, 1));
            (*count)++;
        }
        if (ms >= 0.0 && ezTimeMsF() - t0 >= ms)
            return;
    }
}

/* ---- one chart, start to finish ----------------------------------------- */

/* What the PREVIOUS chart left behind. The note arrays are a fixed-size arena
 * rather than an allocation, so a second chart needs only its counts reset -
 * but the sounds are real handles, and not freeing them is how a session loop
 * ends up playing the last song's keysounds over the next one. */
void reset_chart_state(void)
{
    int i;

    samples_stop();
    /* THE CHANNELS GO FIRST. They borrow a loaded sound's PCM, so a voice
     * still bound to one must be torn down before the sound it points at. */
    for (i = 0; i < 2 * EZ2_EZI_SLOTS; i++)
        if (g_voice[i]) {
            ezSoundFree(g_voice[i]);
            g_voice[i] = 0;
        }
    ez2_kez_reset(&g_kez);
    g_vol_count = 0;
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
    g_two_players    = 0;
    g_ready_counting = 0;
    g_cv2_kind = -1;
    /* AND THE LANE->PANEL MAP BACK TO THE IDENTITY. `g_lane_track` says where
     * a flat lane sits in ITS OWN player's panel, and only the two-player
     * setup fills it; left at zero, every note in a one-player stage drew
     * with lane 0's art - the turntable's - and in a mode whose lane 0 is
     * disabled (5KeyMix) the enable test then culled every note on the
     * field. One player is the identity: lane i is panel row i. */
    {
        int li;

        for (li = 0; li < EZ2_MAX_LANES; li++)
            g_lane_track[li] = (unsigned char)li;
    }
    g_chart_mult     = 1.0f;
    /* AND THE OPTION TABLE'S EFFECTS: no fader, every lane at 1, the
     * screen the right way up. Published again by the next stage. */
    memset(g_ow, 0, sizeof g_ow);
    for (i = 0; i < EZ2_MAX_LANES; i++)
        g_lane_rate[i] = 1.0f;
    g_cv2_scroll = 0;
    g_rung[0] = g_rung[1] = 0;
    g_reverse[0] = g_reverse[1] = 0;
    ezSetFlipY(0);
    ez2_tempo_free(&g_tempo);
    ez2_stops_free(&g_stops);
}

/* 0 played it, 1 something was wrong, 77 ctest's skip. The platform and the
 * audio device belong to the CALLER - they outlive any one chart. */
/* The frame's drained events, kept for the flow file's overlay (screens.c),
 * which is drawn after the field and dismissed by a press the game also
 * sees. */
static EzInputEvent g_overlay_ev[32];
static int          g_overlay_events;

/* The two CV2 catch songs CatchPlayer::m472e60 @0x472e60 and LoadPVI name by
 * hand (playersink.cpp:97-98) - the RaceMode pair, on style 3 / Catcher3. */
static int ez2_catch_race_song(const char *song)
{
    return song && (ez2_ci_equal(song, "8ashtray-ca1") ||
                    ez2_ci_equal(song, "therhythm-ca1"));
}

/* EZ2CATCH: close the caught long fruit waiting on `lane`, if any - the
 * release arm's single grade 5 (`(f7 + 5 + 1) / 2` with both ends 5), its
 * flash and its burst. Also called when a new head lands on a lane whose
 * last tail is still open, which no shipped chart does but which must not
 * lose a note. */
static void catch_tail_close(int *pend, int lane, ez2_score *sc,
                             const ez2_song_ini *ini, ez2_bga *bga)
{
    int q = pend[lane];

    if (q < 0)
        return;
    pend[lane] = -1;
    ez2_skin_set_long_held(skin_for_lane(lane), track_for_lane(lane), 0);
    g_notes[q].tail_done = 1;
    ez2_score_apply(sc, EZ2_J_KOOL, ini);
    bga_judge(bga, lane, EZ2_J_KOOL);
    ez2_skin_on_judge(skin_for_lane(lane), EZ2_J_KOOL, track_for_lane(lane), -1);
}

/* For the result's ADVANCED page: a press, `ms` after its note (before it: below nought). */
static void trace_hit(PlayTrace *t, int p, double ms, ez2_judgement v)
{
    const int at = (int)floor(ms / TRACE_MS + 0.5) + TRACE_SIDE;
    const int bin = at < 0 ? 0 : at > 2 * TRACE_SIDE ? 2 * TRACE_SIDE : at;

    if (v < EZ2_J_KOOL || v > EZ2_J_MISS)
        return;
    t->hit[p][bin][v - EZ2_J_KOOL]++;
    t->early[p] += ms < 0.0;
    t->late[p] += ms > 0.0;
    t->sum[p] += ms;
}

/* ...and the gauge, `at` (0..1) into the song. */
static void trace_gauge(PlayTrace *t, double at, const ez2_score *a, const ez2_score *b)
{
    const int to = at >= 1.0 ? TRACE_GAUGE : at < 0.0 ? 0 : (int)(at * TRACE_GAUGE) + 1;
    int p;

    if (to <= t->gauge_n)               /* the step it is in, until it is over */
        t->gauge_n = to > 0 ? to - 1 : 0;
    for (; t->gauge_n < to; t->gauge_n++)
        for (p = 0; p < EZ2_PLAYERS; p++) {
            const ez2_score *s = p ? b : a;
            const float v = s && s->gauge_max > 0.0f ? s->gauge / s->gauge_max : 0.0f;

            t->gauge[p][t->gauge_n] = (unsigned char)((v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v) * 200.0f + 0.5f);
        }
}

/* A chart's board as it is on disk now, the score just saved marked. */
void ranking_print(const ez2_ranking *t, int place, const char *key)
{
    int k;

    printf("ranking: saved, %d of 5 on %s\n", place + 1, key);
    for (k = 0; k < EZ2_RANK_SLOTS; k++)
        printf("   %d %-8s %8d%s\n", k + 1, t->slots[k].name,
               t->slots[k].score, k == place ? "  <-" : "");
}

/* The rules a lane's notes are judged by: its player's chart's. `ini`, `ini2`,
 * `duo` and `lane_player` are play_chart's. */
#define LANE_INI(l) (duo && lane_player[l] ? &ini2 : &ini)

/* A chart's keysound table, or both it and the chart. 0 when either is not
 * there to read. */
static int chart_index(const char *path, const char *exe, ez2_ezi *out)
{
    char sibling[2048];
    unsigned char *text;
    size_t n = 0;
    int ok;

    if (!ez2_vfs_sibling(path, "ezi", sibling, sizeof sibling))
        return 0;
    text = ez2_file_read_decrypted(sibling, exe, EZ2_KEY_EZI, &n);
    ok = text && ez2_ezi_parse((const char *)text, n, out) == EZ2_EZI_OK;
    free(text);
    return ok;
}

int chart_sounds(const char *path, const char *exe, ez2_chart *chart, ez2_ezi *index)
{
    size_t n = 0;
    unsigned char *bytes = ez2_file_read_decrypted(path, exe, EZ2_KEY_EZ, &n);
    int ok = bytes && ez2_chart_parse(bytes, n, chart) == EZ2_CHART_OK;

    free(bytes);
    if (!ok)
        return 0;
    if (chart_index(path, exe, index))
        return 1;
    ez2_chart_free(chart);
    return 0;
}

/* A chart's own rules: the windows as this mode judges them, the gauge rates,
 * the level - and into `stops`, unless it is 0, where its field stands still. */
static void chart_rules(const char *chart_path, const char *exe, ez2_mode mode,
                        int catch_mode, ez2_song_ini *ini, ez2_stops *stops)
{
    char sibling[2048];
    unsigned char *ini_text;
    size_t n = 0;

    /* "....ez" -> "....ini": the extension GROWS by one, so this cannot be a
     * two-character overwrite. Getting that wrong silently opened "....in".
     * AND THE STEM'S CASE IS NOT THE CHART'S. `catch1p-10Blitz.ez` sits
     * beside `catch1p-10blitz.ini` - the game's filesystem never cared -
     * and a plain fopen on a case-sensitive disk missed 817 of them (48 in
     * EZ2Catch alone), which then played on the code defaults' windows,
     * gauge and level. ez2judge already looked it up this way. */
    if (!ez2_vfs_sibling(chart_path, "ini", sibling, sizeof sibling)) {
        snprintf(sibling, sizeof sibling, "%s", chart_path);
        { size_t l = strlen(sibling);
          if (l > 3 && l + 2 < sizeof sibling) strcpy(sibling + l - 2, "ini"); }
    }
    ini_text = ez2_file_read_decrypted(sibling, exe, EZ2_KEY_INI, &n);
    if (ini_text) ez2_song_ini_parse((const char *)ini_text, n, ini);
    else          ez2_song_ini_defaults(ini);
    if (stops) {
        ez2_stops_free(stops);
        if (ini_text && ez2_stops_parse((const char *)ini_text, n, stops) > 0)
            printf("stops: the field stands still %d time(s)\n", stops->count);
    }
    /* The game judges with the file's windows PLUS 3 ticks (@0x430793), never
     * with the raw ones - or plus ONE under CV2Mix: the test at 0x43078d is
     * g_1b2eb6c, the flag runCv2Mix @0x417a30 raises, against a zeroed edi. */
    /* NOT IN EZ2CATCH: CatchPlayer::beginStage @0x473fd0 hands setWindows
     * the file's four values as they are (0x474161..0x474189). */
    if (!catch_mode)
        ez2_song_ini_apply_judge_widening(ini, mode == EZ2_MODE_CV2);
    /* And the gauge rates get the director's per-mode adjustments before
     * anything reads them: 14-key bonus, catch's GOOD zero (@0x4206e0 /
     * @0x46c2b0 - PORT-DELTAS finding 15). The mode is the SELECTED one, so a
     * CV2 chart (mode 12) gets no bonus even when its sub-mode would. */
    ez2_song_ini_apply_mode_bonus(ini, mode);
    /* AND THE MEASURE SCALE, which nothing called until the playfield needed
     * it: m420640 @0x420640 FORCES the .gds/.ini value to 1.6 outside modes
     * 6/7/8/9/12, so a chart that says 1.0 - or says nothing - still scrolls
     * at 1.6. It is the lane's base scroll rate (resetLanes @0x427680). */
    ez2_song_ini_apply_measure_scale(ini, mode);
    free(ini_text);
}

/* 2P'S OWN DIFFICULTY (ez2/chartpair.h): their chart, `chart`'s backing
 * without the sounds they press, and one table of both's samples. 0, with
 * nothing changed, when the two cannot be played together - both then play
 * 1P's. */
static int second_chart(const char *path, const char *first, const char *exe,
                        ez2_chart *chart, const int *lanes, int lane_count,
                        ez2_chart *chart2, ez2_ezi *index)
{
    ez2_chart_pair pair;
    ez2_ezi e2;

    if (!chart_sounds(path, exe, chart2, &e2)) {
        printf("2P's own chart: cannot read %s - both play 1P's\n", path);
        return 0;
    }
    if (!chart_index(first, exe, index)) {
        ez2_ezi_free(&e2);
        ez2_chart_free(chart2);
        return 0;
    }
    ez2_chart_pair_match(chart, index, chart2, &e2, lanes, lane_count, 1, &pair);
    if (!pair.fits || ez2_chart_pair_merge(index, chart2, &e2) != 0) {
        printf("2P's own chart: %s does not go with 1P's (%d of %d sounds, "
               "%.1f ms apart) - both play 1P's\n", path, pair.shared,
               pair.sounds, pair.drift_ms);
        ez2_ezi_free(&e2);
        ez2_ezi_free(index);
        ez2_chart_free(chart2);
        return 0;
    }
    printf("2P's own chart: %s - %d of %d sounds in both, %d of the backing "
           "are 2P's keys\n", path, pair.shared, pair.sounds, pair.taken);
    ez2_ezi_free(&e2);
    return 1;
}

/* A stage's score on its chart's five: where it places, and the table as it is.
 * It is written here only for a chart played on its own with --save; in a
 * session the write waits for the name (main.c). `above` is the other
 * player's score that goes on this table first, -1 for none. */
static int rank_place(const PlayOpts *o, ez2_mode mode, ez2_tier tier, const char *key,
                      const ez2_score *sc, long notes, const char *name, int above, ez2_ranking *table)
{
    const char *m = ez2_mode_name(mode);
    int place;

    if (o->save && !o->defer_rank && !sc->failed) {   /* a dead gauge writes nothing (main.c) */
        place = ez2_ranking_submit(o->root, m, key, (int)tier, name, (int)sc->score, table);
        if (place >= 0)
            rank_grade_put(m, key, (int)tier, (int)sc->score, ez2_score_grade(sc, notes) + 1, table);
    } else {
        /* The table is read, sorted (@0x450690 normalises every table
         * it opens) and the score PLACED against it without writing:
         * m456870 @0x456870's go/no-go for the name entry, and the
         * PLACE plate the result shows. The write waits for the name. */
        ez2_ranking_load(o->root, m, key, (int)tier, table);
        ez2_ranking_sort(table);
        if (above >= 0) {
            int at = ez2_ranking_place(table, above);

            if (at >= 0) {
                memmove(&table->slots[at + 1], &table->slots[at],
                        (size_t)(EZ2_RANK_SLOTS - 1 - at) * sizeof table->slots[0]);
                table->slots[at].score = above;
            }
        }
        /* The PLACE is always decided - the original's result shows
         * the plate and runs the name entry whether or not anything
         * is later written; only the WRITE is the port's --save
         * business (main.c). Measured 2026-09-08: a cleared 5K stage
         * showed 1ST PLACE and ran the ranking on the original and
         * neither on the port. */
        place = ez2_ranking_place(table, (int)sc->score);
    }
    if (o->save) {
        printf("  ---\n");
        if (place == EZ2_RANKING_NOT_SAVED)
            fprintf(stderr, "ranking: the score on %s could not be saved\n", key);
        else if (sc->failed)
            printf("  the gauge ran out: %ld is not saved\n", sc->score);
        else if (place < 0)
            printf("  %ld does not make this chart's top five\n", sc->score);
        else if (o->defer_rank)      /* main.c prints the board then */
            printf("  %ld places %d of 5: it is saved with the name\n",
                   sc->score, place + 1);
        else
            ranking_print(table, place, key);
    }
    return place;
}

/* The log's line for a song's loading: what came before its samples, and they. */
static void load_say(const char *chart, double stage_at, double samples_at, int samples)
{
    const char *base = strrchr(chart, '/');

    if (samples_at <= 0.0)
        return;
    base = base ? base + 1 : chart;
    ezLogf("load: %.*s - chart and pictures %.0f ms, %d sounds in %.0f ms\n",
           (int)strcspn(base, "."), base, samples_at - stage_at, samples, ezTimeMsF() - samples_at);
}

int play_chart(const PlayOpts *o, PlayResult *res)
{
    const double stage_at = ezTimeMsF();
    double samples_at = 0.0;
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
    int demo_volume = 100;
    double demo_up[EZ2_MAX_LANES] = { 0 };      /* when the demo lets go of each */
    const int demo_coins = g_credit.have;
    int rung_first = 0;
    struct { int set, pct, pct2, bass, treble, index, rung[2]; } before = { 0 };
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
    int own_order;               /* 2P's lanes play `chart2`: their own order ... */
    int own_chart = 0;           /* ... or their own difficulty */
    ez2_chart chart2;
    int live_pct;
    double vclock = 0.0;
    double dt_sum = 0.0;         /* the oracle's press error, signed ms */
    long   dt_n = 0;
    double now_tick = 0.0;                     /* the scroll's cursor */
    int    o_bga = 1;                          /* resolved from the ini */
    int    sample_count = 0, sample_total = 0;
    /* THE READY COUNT - see the block above the load below. */
    ez2_bga_clip *ready_clip = 0;
    ez2_bga_clip *first1_info = 0, *first1_wait = 0;   /* chart4 / chart5 */
    double        first1_at = -1.0, first1_ms = 0.0;
    EzSound      *ready_a = 0, *ready_b = 0;
    int           ready_frame = 0, ready_total = 0;
    double        ready_ms = 0.0, ready_at = -1.0;
    double        ready_held = 0.0;     /* ...kept on READY for the samples */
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
    unsigned char *chart_bytes = 0, *ezi_text = 0;
    size_t n = 0;
    ez2_chart chart;
    ez2_song_ini ini, ini2;      /* 2P's: 1P's again but for a chart of their own */
    ez2_ezi index;
    int index_ready = 0;         /* read early, with 2P's samples in it */
    ez2_chart_id id;
    ez2_gds gds;
    const char *gds_mode;
    int gds_ok = 0;
    ez2_score sc;
    /* Player 2's book on a shared field (ClubMix/SpaceMix): the lanes route
     * by their .gds key bank, each side judged on its own half. */
    ez2_score sc2;
    int duo = 0;
    /* a wide layout's seat and empty-seat state, put back on the way out */
    int seat_was = -1, solo_was = -1;
    int lane_p1 = 0;      /* where player two's lanes begin in the flat list */
    int lane_player[EZ2_MAX_LANES];
    int wrong_keys[2] = { 0, 0 };       /* presses the wrong-key rule failed */
    long total_p2 = 0;
    /* The battle meter - BattleMode::m41c060 @0x41c060's needle state
     * (f20/f24/f28/f2c) and m41bca0 @0x41bca0's winner banner, drawn only
     * in duo. */
    EzTexture *bt_needle = 0, *bt_win[3] = { 0, 0, 0 };
    /* THE METER'S BODY IS TWO CLIPS, not hand-placed plates. Measured on the
     * original's own two-player recording: `battle_OBJ.str` draws
     * battle_obj's mask and plate at (259.5,205.5) 120x140 and carries the
     * WINNER plate in its third cell at (283,219) 73x13, then the needle is
     * drawn over it, then `battle_OBJ2.str` puts battle_obj2 at (290,276)
     * 59x61 - six draws in that order. The port drew the needle and a
     * hand-placed banner and none of the dial. */
    ez2_bga_clip *bt_obj = 0, *bt_obj2 = 0;
    int bt_shown = -1;      /* which winner plate the clip's cell holds */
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
    /* ONE PLAYER ACROSS BOTH PANELS, for the effector's gestures: the 10-key,
     * 14-key and Andromeda layouts, whose ladders in Effector6thStyle::update2
     * (0x41ecf7, 0x41ef0e) take EITHER side's START, turntable and keys. */
    int    wide_fx = 0;
    /* THE START-DIAL'S ANALOG ACCUMULATOR, per side - the encoder units
     * banked toward the next 0.01 step while START is held (see the read
     * after the input loop). */
    int    dial_acc[EZ2_PLAYERS] = { 0, 0 };
    int lanes[EZ2_MAX_LANES], lane_count = 0, lane_down[EZ2_MAX_LANES];
    /* the lanes the auto assist plays, and what it has played */
    int lane_auto[EZ2_MAX_LANES], any_auto = 0;
    long auto_notes = 0;
    /* THE LONG NOTE BEING HELD on each lane, -1 none: what the flare
     * (LongNoteBomb) shows by. m42a630 @0x42a630 raises it for a head
     * graded COOL or better (f38 - 3 with a GoodBomb, which no shipped
     * style enables) whose tail is not graded yet, and m4288d0 asks for the
     * key down as well. A release grades the tail, so pressing again does
     * not bring it back. EZ2Catch keeps its own (catch_pend). */
    int    flare[EZ2_MAX_LANES], flares = 0;
    double flare_ms = 0.0, flare_at = 0.0;
    /* EZ2CATCH IS NOT A KEYS MODE. You do not press a lane; you move a
     * PADDLE across the field, and a lane the paddle covers catches whatever
     * falls down it. CatchMainGameDirector::m46d360 @0x46d360 is the whole
     * of it - the mover and the lane-open test both. */
    int   catch_mode = 0;
    /* SCRATCHMIX IS A FRET-AND-STRUM GAME - see the block at the judge. */
    int   scratch_mode = 0;
    double strum_until[EZ2_PLAYERS];   /* the fret latch, one per side */
    float paddle_x = 0.0f, paddle_half = 65.0f;
    int   paddle_open[EZ2_MAX_LANES];
    /* The paddle steps once per 60 Hz game tick (m46d360 runs once per
     * update2), so it keeps its own tick; the turntable's movement banks
     * between ticks. `catch_turn` is g_1b2e894 - the select's TURN, flipped
     * mid-song by START + pedal. */
    int   paddle_tick = -1, paddle_dacc = 0, catch_turn = 0;
    int   catch_start[2] = { 0, 0 };
    /* A caught long fruit waiting for its tail, per lane (a note index, -1
     * none). See the tail pass after the judgement walk. */
    int   catch_pend[EZ2_MAX_LANES];
    long total_notes = 0;
    const char *last_judge = 0;
    double last_judge_at = -1e9;
    int i, t, j, frames = 0, running = 1, use_wall = 0, quit = 0;
    ez2_bga *bga = 0;
    ez2_scene *scene = 0;              /* SCENE-RENDERER.md step 1: EZ2_SCENE */
    int scene_replaces = 1, scene_drew = 0;
    int scene_field_mode = 0, field_sent = 0;   /* EZ2_SCENE_FIELD: step 3 */
    int scene_rec = 0;                          /* EZ2_SCENE_RECORD: step 5 */
    int skin_play = 0;                          /* a theme's [scene.skin]: A4 */
    int scene_coins = -1;                       /* the coins the scene was told */
    EzCanvasTarget *bga_target = 0;             /* the BGA as the skin's picture */
    scene_feed_state scene_st, scene_st2;
    double scene_last = -1.0;
    double last_now = 0.0;
    double start_ms = 0.0;             /* the stage clock's zero, fractional */
    int next_auto = 0;
    int next_vol = 0;
    double end_ms = 0.0;
    int phones_said = 0;
    double end_all_ms = 0.0;          /* the last record of ANY type */
    int end_all_type = 0;
    int end_ramp = 0;                 /* the end-of-round fade's tick count */
    int walk_ended = 0;               /* m40fd20 has run */
    /* THE GAUGE-OVER RAMP. An empty gauge does not stop the stage at once:
     * Panel::m429170 @0x429170 latches b118 when the filled-segment count
     * reaches zero and raises the gauge-over flag g_1b2eba4 once g_1b5f19c
     * reaches fifty (0x429322). g_1b5f19c is NOT the stage's age, as this
     * file once read it: the sink @0x42e620 adds one per combo break
     * (0x42e720) and zeroes it on every combo increment (0x42e78d) - it is
     * the RUN of breaks, ez2_score.break_run, and the oracle's --breaks arm
     * checks it against the original's own sink. So a dead player who keeps
     * landing notes plays on. update2 @0x4249e0 then ramps g_1b2e898 one a
     * tick and at 0x78 - 120 - fires the leave and clears the flag. */
    int dead_ramp = -1;               /* -1 until the gauge-over is raised */
    /* A death stops the song: no backing, no more judging, and its clock
     * stands (the ramp's KEZPlayer teardown, see the ramp). */
    int    song_stopped = 0;
    double song_stop_ms = 0.0;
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
    int ease_entry = 0;
    int ease_prev = 0, ease_ticks = 0;  /* the same, on the picture's clock */
    /* THE FIRST NOTE NOT YET JUDGED: everything before it is judged, so the
     * scans that skip judged notes start here, not at the chart's first
     * note on every pass (PERF-REVIEW.md S2). Only ever moves forward. */
    int first_live = 0;
    /* And ONE counter that runs from the director's construction, READY
     * hold included: the fade-in below is ordered by the ctor and steps
     * once a frame from the first frame, while `tick` is zero until the
     * song starts. Same time base as the READY count (60 Hz off the real
     * clock; one frame an iteration under --fast). */
    double entry_at = -1.0, entry_ms = 0.0;
    int entry_tick = 0;
    int fx_prev_tick = 0;        /* what the effector panel has already spent */
    float fx_up = 0.0f;          /* how far up a skin's panel is (EZS_SIG_EFFECTOR) */
    int fx_up_tick = 0;
    int chart_marked = 0;        /* the oracle's chart mark, raised once */
    int stage_failed = 0;

    /* BEFORE ANYTHING READS AN OPTION. See the declaration above.
     *
     * ON A ONE-PLAYER CREDIT THERE IS NO SECOND SIDE TO RESOLVE. Player two's
     * set is taken to BE player one's, so `same` holds and not one of the
     * paths below can be reached - a stray `--p2-speed` on a solo run is not
     * a difference, because there is nobody it could differ from. */
    po[0] = o->opts[0];
    po[1] = (o->players >= 2) ? o->opts[1] : o->opts[0];
    /* 2P chose an order themselves: another one than 1P's, or the same
     * shuffle, which is then theirs to draw (ez2/playeropts.h) */
    own_order = o->players >= 2 && po[1].order >= 0 &&
                (po[1].order != po[0].order ||
                 ez2_order_option_is_random((ez2_order_option)po[1].order));
    ez2_player_opts_resolve(&po[1], &po[0]);
    same = ez2_player_opts_equal(&po[0], &po[1]);
    live_pct = (po[0].speed_index >= 0) ? ez2_speed_percent(po[0].speed_index)
                                        : 100;

    memset(res, 0, sizeof *res);
    memset(hold_owed, 0, sizeof hold_owed);
    memset(paddle_open, 0, sizeof paddle_open);
    strum_until[0] = strum_until[1] = -1.0;
    g_catch_paddle = 0;
    res->place = res->place2 = -1;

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
        if (sub) {
            gds_mode = sub;
            g_cv2_kind = ez2_cv2_submode_kind(sub);
        }
    }
    if (root && ez2_gds_load_for_mode(root, gds_mode, &gds) == EZ2_GDS_OK)
        lane_count = ez2_gds_lanes(&gds, 0, lanes, EZ2_MAX_LANES);
    if (lane_count > 0)
        gds_ok = 1;
    else
        lane_count = ez2_mode_lanes(id.mode, lanes, EZ2_MAX_LANES);
    memset(lane_player, 0, sizeof lane_player);
    /* One player: lane i is row i of the one panel. The duo arm below
     * rewrites it; reset_chart_state restores it after every chart. */
    for (i = 0; i < EZ2_MAX_LANES; i++)
        g_lane_track[i] = (unsigned char)i;
    /* THE PADDLE'S HALF-WIDTH, m46d360's own ladder: 65 by default, 47 in
     * extreme mode, and the hidden/race arms the port does not expose. */
    /* AND CV2MIX'S SUB-MODE 8 IS THE CATCH GAME. runCv2Mix @0x417a30 runs
     * `g_mixStyle == 8` through addCatchPlayer + runCatchGame - the same
     * director, paddle and judge, with its own chart and panel names
     * (m46dba0's CV2 arms). Treating it as a keys layout left the seven
     * `cv2mix1p-*-ca1` songs with no paddle at all. */
    catch_mode = (id.mode == EZ2_MODE_CATCH) ||
                 (id.mode == EZ2_MODE_CV2 && g_cv2_kind == 8);
    scratch_mode = (id.mode == EZ2_MODE_SCRATCH);
    /* 47 under hidden code 0 (`g_1b2eb70`, the same flag that picks the
     * e_rank_ tables), and 430 under autoplay (`g_1b5f2e0`) - which covers
     * every lane and pins the catcher at the right-hand clamp. */
    paddle_half = auto_play ? 430.0f : ez2_ranking_get_alt() ? 47.0f : 65.0f;
    catch_turn = o->catch_turn > 0;
    for (i = 0; i < EZ2_MAX_LANES; i++)
        catch_pend[i] = -1;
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
    /* A WIDE LAYOUT IS BOTH PANELS, WHOEVER SAT DOWN. ClubMix, SpaceMix, the
     * two wide radios and Catch put one player across the whole cabinet -
     * keys 10..17 on the left, 18..25 on the right - so the credit's seat
     * swap would mirror the field under their hands (2P's right panel
     * playing the left half), and the empty-seat silence (ezInputSolo) would
     * take half of it away. Neither is the player's own field here: both
     * are lifted for the stage and restored after it. */
    if (gds_ok && mode_is_one_player(&gds, lane_count)) {
        seat_was = ezInputSeat(0);
        solo_was = ezInputSolo(EZ_SOLO_OFF);
    }
    if (o->players >= 2 && gds_ok) {
        if (mode_is_one_player(&gds, lane_count)) {
            /* Asked for two on a wide layout. One person plays it; saying so
             * is better than quietly halving their field. */
            printf("  %s is a ONE-PLAYER mode (it uses both halves of the "
                   "cabinet) - playing it as one\n", id.mode_name);
        } else if (1) {
            /* TWO PLAYERS, AND IT IS THE SECOND SLOT THAT MAKES IT ONE.
             *
             * The mode's descriptor carries a slot per side, and the two
             * are the SAME ROW on the two banks: 5KeyMix's slot 0 is keys
             * 15/16,10-14,17 and its slot 1 keys 23/24,18-22,25 - scratch,
             * five keys, pedal, in that order both times. Appending it gives one
             * flat lane list the judge, the note store and the two scrolls
             * are already keyed by, with `lane_player` saying whose each is
             * and `lane_track` where it sits in THAT player's panel. */
            int p2[EZ2_MAX_LANES];
            int n2 = ez2_gds_lanes(&gds, 1, p2, EZ2_MAX_LANES);
            int k;

            if (n2 <= 0 || lane_count + n2 > EZ2_MAX_LANES) {
                printf("  %s has no second slot to give player two - "
                       "playing as one\n", id.mode_name);
            } else {
                lane_p1 = lane_count;
                for (k = 0; k < lane_count; k++) {
                    lane_player[k] = 0;
                    g_lane_track[k] = (unsigned char)k;
                }
                /* BOTH PLAYERS PLAY THE SAME MUSIC, AND LANE k IS LANE k.
                 *
                 * Measured twice over. On the original's own two-player
                 * recording the two fields draw the same note pattern lane
                 * for lane - 698/466/724/460/466 on 1P's five and the same
                 * five counts again 416 px to the right - while not one of
                 * the 1114 shipped 5-key charts puts a single note on the
                 * second bank's tracks (tools/ez2lanes over the whole
                 * library). So slot 1 is a KEY MAP and nothing else: it says
                 * which of player two's buttons drives which of their lanes.
                 *
                 * And the binary does exactly this copy itself. The tail of
                 * EZ2DJMainGameDirector::m421190 @0x421190
                 * (../../src/maingame.cpp) walks slot 1's entries and writes
                 * slot 0's handle into each - `f380[0x77 + i*4] = f380[0x77 +
                 * i*4 - 0x71]`, the handle at +0x18 of a 0x10-byte entry,
                 * 0x71 ints being one 0x1c4-byte list - keeping slot 1's own
                 * keys. Lane index to lane index, which is what the two
                 * slots line up by: both open on the scratch, then the five
                 * keys, then the pedal, then the extras (docs/gds-slots.md).
                 *
                 * The port had been mapping slot 1's TRACK NUMBERS back to
                 * first-bank ones by arithmetic, and the numbering does not
                 * survive it: 5KeyMix's slot 1 reads 20,14-18,19, so the
                 * scratch lane took the pedal's track and the pedal lane the
                 * scratch's, and 7StreetMix's 12,13,20,14-19 came out as a
                 * nine-lane permutation - player two's keys hitting player
                 * one's notes in the wrong order, which is the reported
                 * "keymap completely messed up". */
                /* The bound is checked above (`lane_count + n2 >
                 * EZ2_MAX_LANES` bails); said again in the loop so the
                 * vectoriser can see it too (-Wstringop-overflow). */
                for (k = 0; k < n2 && lane_count + k < EZ2_MAX_LANES; k++) {
                    lanes[lane_count + k] = k < lane_p1 ? lanes[k] : p2[k];
                    lane_player[lane_count + k] = 1;
                    g_lane_track[lane_count + k] = (unsigned char)k;
                }
                lane_count += n2;
                duo = 1;
                printf("  two players: %d lanes each\n", n2);
            }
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
    /* NOT RUBYMIX AND NOT CV2: update @0x41c8e0 draws the meter only when
     * `countListA() > 1 && g_modeIndex != 1 && g_1b2eb6c == 0`. */
    if (duo && id.mode != EZ2_MODE_RUBY && id.mode != EZ2_MODE_CV2) {
        /* The overlay's own art, System\BattleMode\ (the ctor changes into
         * that directory for its loads - src/gfpanelctor.cpp). */
        bt_needle = ezTextureLoad("system\\BattleMode\\battle_counter.abm");
        {
            char bp[2048];

            if (root && ez2_vfs_resolve(root, "system\\BattleMode\\battle_OBJ.str",
                                        bp, sizeof bp))
                ez2_bga_clip_load_all(bt_obj = ez2_bga_clip_open(bp));
            if (root && ez2_vfs_resolve(root, "system\\BattleMode\\battle_OBJ2.str",
                                        bp, sizeof bp))
                ez2_bga_clip_load_all(bt_obj2 = ez2_bga_clip_open(bp));
        }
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
    if (g_skin_p[1]) { ez2_skin_free(g_skin_p[1]); g_skin_p[1] = 0; }
    g_skin_p[0] = 0;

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
        int side = (g_seat && !duo && seat_was < 0) ? 1 : 0;

        /* EZ2CATCH'S `_N` IS THE CATCHER, NOT THE SEAT. update2 @0x446540
         * builds `STYLE_ez2catch%d_%d` from g_37dceac + 1 (`add eax,1` at
         * 0x44705f - the skin) and g_37dceb0 (the catcher), the two counters
         * on the option panel's first page; the style cycler is not read.
         * The tree ships all seventy, 1..10 by 0..6. */
        if (id.mode == EZ2_MODE_CATCH) {
            if (o->catch_skin >= 0)
                style = o->catch_skin + 1;
            side = o->catch_player >= 0 ? o->catch_player : 0;
        }
        /* CV2's catch stage is fixed: STYLE_EZ2Catch1_0.pvi and Catcher1,
         * or style 3 and Catcher3 for the two RaceMode songs
         * (CatchPlayer::m472e60, playersink.cpp:96-106, and LoadPVI's
         * tail). */
        if (catch_mode && cv2) {
            style = ez2_catch_race_song(id.song) ? 3 : 1;
            side  = 0;
        }

        /* a one-player credit on the 2P side plays the MIRRORED field,
         * STYLE_<mode>1_1.pvi - the input banks are swapped for the credit,
         * so the lanes still read 1P's channels */
        g_skin = ez2_skin_load_ex(root, skin_mode, side, po[0].black,
                                  po[0].note_style, style, cv2);
        ez2_skin_set_gf(g_skin, id.mode == EZ2_MODE_SCRATCH);
        /* the keys panel's alone: GFPanel::m461de0 and the catch field have no
         * such term */
        ez2_skin_set_note_dy(g_judge_change && id.mode != EZ2_MODE_SCRATCH
                             ? EZ2_JUDGE_CHANGE_DY : 0.0f);
        /* and the catcher that goes with it: g_1b2efa0 + 1 */
        if (catch_mode) {
            ez2_skin_set_catcher(g_skin, cv2 ? style : side + 1);
            ez2_skin_set_overlay(g_skin, g_catch_overlay);
        }
        if (g_skin)
            printf("skin: %s's own STYLE_%s%d_%s%d.pvi%s - the game's field\n",
                   skin_mode, skin_mode, style,
                   ez2_skin_is_black(g_skin) ? "Black_" : "", side, cv2 ? " (CV2Mix's)" : "");
        g_skin_p[0] = g_skin;
        /* AND THE SECOND PLAYER'S OWN PANEL. Not a mirror of the first and
         * not the same file: `_1` is a panel in its own right, with its
         * lanes on the right of the screen, its own gauge and its own score
         * row - which is why two fields need two skins and not one drawn
         * twice. Its note skin is that player's. */
        if (duo) {
            g_skin_p[1] = ez2_skin_load_ex(root, skin_mode, 1, po[1].black,
                                           po[1].note_style,
                                           cv2 ? 1 : mix_style(1) + 1, cv2);
            ez2_skin_set_gf(g_skin_p[1], id.mode == EZ2_MODE_SCRATCH);
            if (g_skin_p[1])
                printf("skin: and STYLE_%s%d_%s1.pvi for player two\n",
                       skin_mode, cv2 ? 1 : mix_style(1) + 1,
                       ez2_skin_is_black(g_skin_p[1]) ? "Black_" : "");
            else {
                printf("  player two's field (STYLE_%s%d_1.pvi) is missing - "
                       "playing as one\n", skin_mode, style);
                duo = 0;
                lane_count = lane_p1;   /* drop the lanes nobody can see */
            }
        }
    }
    /* WHICH EDGE THIS FIELD BELONGS TO. Two-player modes put 1P hard against
     * the left edge and 2P against the right; single-field modes sit centred.
     * The .pvi says which, so the skin classifies itself - see
     * ../WIDESCREEN.md part 2. At Wide = 0 the answer costs nothing either
     * way, since every anchor is the identity. */
    {
        int fl = 0, fr = 0;
        int pl;

        /* ONE ANSWER PER FIELD. Each player's panel classifies itself from
         * its OWN bounds, which is the whole point of the two files: 1P's
         * lanes sit at 39..180 and 2P's at 459..600, so on a wide canvas one
         * belongs against the left edge and the other against the right. */
        for (pl = 0; pl < EZ2_PLAYERS; pl++) {
            g_field_anchor_p[pl] = EZ2_ANCHOR_CENTER;
            if (g_skin_p[pl] && ez2_skin_field_bounds(g_skin_p[pl], &fl, &fr)) {
                g_field_anchor_p[pl] = ez2_layout_anchor_for_box(fl, fr);
                if (g_layout.gutter)
                    printf("layout: field %d %d..%d -> %s\n", pl, fl, fr,
                           g_field_anchor_p[pl] == EZ2_ANCHOR_LEFT  ? "LEFT" :
                           g_field_anchor_p[pl] == EZ2_ANCHOR_RIGHT ? "RIGHT"
                                                                    : "CENTER");
            }
        }
        g_field_anchor = g_field_anchor_p[0];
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
    /* the song's .ini first: the readout has its MeasureScale in it */
    chart_rules(chart_path, exe, id.mode, catch_mode, &ini, &g_stops);
    /* A card keeps the speed the notes go at, so its percent is this song's. */
    {
        int k, p;

        for (k = 0; k < EZ2_PLAYERS; k++) {
            p = ez2_speed_uses_index(id.mode) ? 0
                : ez2_speed_percent_for(id.mode, (int)chart.bpm, po[k].note_speed, ini.measure_scale);
            if (p > 0) {
                po[k].speed_pct = p;
                po[k].speed_index = -1;
            }
        }
    }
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
    } else if (catch_mode) {
        live_pct = EZ2_SPEED_PCT_DEFAULT_CATCH;
    } else if (!ez2_speed_uses_index(id.mode)) {
        live_pct = EZ2_SPEED_PCT_DEFAULT;
    }

    /* THE PANEL IS CV2'S WHEN THE MODE IS, not the sub-mode's. A CV2 stage
     * runs its lanes off a sub-mode descriptor ("5keymix" and the rest), and
     * passing that name here loaded the keys panel - the normal_panel plate
     * and three speedfont readouts - over a field the original gives
     * icon.str and three 42x42 dials (measured, playcv2_hits). */
    fx_load(&fx, root, gds_mode, id.mode == EZ2_MODE_CV2);
    /* The stage constructor puts the card's bass and treble back at their
     * off levels (the pan mapper @0x420360 at its centre, maingame.cpp), so
     * a boost left on last stage is flat again from here - but for a player
     * whose card keeps it (the owner, 2026-12-26). */
    fx.bass_on   = o->bass != 0;
    fx.treble_on = o->treble != 0;
    fx_tone(&fx);
    if (po[0].speed_index >= 0)
        fx.speed_index = po[0].speed_index;
    {
        char gop[2048];

        /* AND CV2 HAS ITS OWN OVERLAY AND ITS OWN STING. The effector ctor
         * @0x41dcc0 picks the .str three ways (../../src/panels.cpp:995):
         * `System\\GaugeOver\\GaugeOver.str` with the CV2 flag down,
         * `System\\CV2Mix\\Streetmix1st\\GaugeOver\\GaugeOver.str` for
         * panel style 7, and CV2Mix's own otherwise. Measured on
         * playcv2_hits: the original's dying stage paints ga_panel1 and
         * out_txt02 out of `CV2Mix\GaugeOver` for the last 260 frames and
         * the port painted nothing. */
        int cv2 = (id.mode == EZ2_MODE_CV2);
        /* The sound follows the clip: StreetMix1st's own
         * (panels.cpp:990, createSample of Streetmix1st\GaugeOver\
         * GaugeOver.wav - the tree ships .ssf). */
        const char *gsnd = !cv2 ? "system\\gaugeover\\Gaugeover.ssf"
                         : g_cv2_kind == 7
                             ? "system\\CV2Mix\\Streetmix1st\\GaugeOver\\GaugeOver.ssf"
                             : "system\\cv2mix\\gaugeover\\GaugeOver.ssf";
        const char *gstr = !cv2 ? "system\\gaugeover\\gaugeover.str"
                         : g_cv2_kind == 7
                             ? "system\\CV2Mix\\Streetmix1st\\GaugeOver\\GaugeOver.str"
                             : "system\\CV2Mix\\GaugeOver\\GaugeOver.str";

        if (ez2_vfs_resolve(root, gsnd, gop, sizeof gop) ||
            ez2_vfs_resolve(root, "system\\gaugeover\\Gaugeover.ssf", gop, sizeof gop))
            snd_gaugeover = ezSoundLoad(gop);
        /* THE STGFAIL ANIMATION IS EVERY MODE'S, not RubyMix's alone. The
         * Effector's own chart7 (effectorupdate.cpp) is Ruby/CV2 only, but
         * the full-screen fail sequence GaugeOver.str carries - stgfail_seq
         * 0..39, blend 2/2 additive - plays over the field on a gauge death
         * in the keys and street modes too: measured on the original's own
         * silent3 (5KeyMix, ez2oracle), which paints stgfail_seq0000..0022
         * over the last 150 frames of a dead stage 2 and none of the port's.
         * The owner saw exactly this on the cabinet (2026-09-12): "when the
         * bar is depleted the fail sound triggers and only when it ends the
         * fail movie appears; in the original that fail screen appears
         * directly." EZ2Catch too: its director builds the same
         * Effector6thStyle (m46c760 @0x46c760) and raises g_1b2eba4 on a
         * stage 2+ death (catchpanelgds.cpp:537), which is chart7's gate
         * (0x41dc21..0x41dc7e). */
        /* loaded whole now: it shows the moment the gauge dies, and a lazy
         * clip read its cells off the disk on exactly that frame */
        if (ez2_vfs_resolve(root, gstr, gop, sizeof gop))
            ez2_bga_clip_load_all(gaugeover_clip = ez2_bga_clip_open(gop));
    }
    fx_stamp(&fx, (int)chart.bpm, live_pct,
             green_number(ez2_readout_bpm(id.mode, (int)chart.bpm, live_pct, ini.measure_scale), 0));

    /* The note order rewrites which TRACK each lane plays, so it runs once the
     * lanes are resolved and before anything reads the chart - the keysound
     * index, the scroll, the judge. The `.gds` map is what the four mirrors
     * need, because they select lanes by CONTROL ID, not by position. */
    own_order = own_order && duo;
    if (duo && !catch_mode && id.mode != EZ2_MODE_CV2 && o->p2_chart_path && o->p2_chart_path[0] &&
        strcmp(o->p2_chart_path, chart_path) != 0)
        own_chart = second_chart(o->p2_chart_path, chart_path, exe, &chart,
                                 lanes, lane_p1, &chart2, &index);
    if (own_chart)
        own_order = index_ready = 1;
    if (po[0].order != EZ2_OPT_NONE || own_order) {
        ez2_lane_map lm;
        ez2_rng orng = EZ2_RNG_INIT;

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
        /* The original shuffles from the CRT's process-wide rand(), seeded
         * srand(time(0)) in EZ2AC's ctor @0x414ea0 - so RANDOM is a fresh
         * layout every play. A fixed seed made it one memorisable layout per
         * chart; --order-seed still pins one for tests and scripts. */
        ez2_rng_seed(&orng, po[0].order_seed_set ? po[0].order_seed
                                                  : (unsigned)time(0));
        /* 2P'S OWN ORDER, on a copy taken before 1P's touches the chart.
         * The original has one chart and one order for both sides; this is
         * the port's, like the rest of 2P's options. Their shuffle draws on
         * from 1P's, so two RANDOMs are two layouts and --order-seed still
         * makes the pair repeat. The lane map is 1P's: 2P's lanes play the
         * same tracks, lane for lane (above). */
        if (own_order && !own_chart && ez2_chart_copy(&chart, &chart2) != 0) {
            printf("order: no memory for 2P's own - both play 1P's\n");
            own_order = 0;
        }
        order_chart(&chart, &lm, po[0].order, id.mode, &orng, "", gds_ok);
        if (own_order) {
            if (po[1].order_seed_set > 0)
                ez2_rng_seed(&orng, po[1].order_seed);
            order_chart(&chart2, &lm, po[1].order, id.mode, &orng, "2P ", gds_ok);
        }
    }

    ini2 = ini;
    if (own_chart)
        chart_rules(o->p2_chart_path, exe, id.mode, catch_mode, &ini2, 0);
    /* RACEMODE (m46d360's ladder, after the extreme arm): the paddle is 65
     * wide, or 0 under autoplay, and every catch is a crash (ez2_score). */
    if (catch_mode && ini.race_mode)
        paddle_half = auto_play ? 0.0f : 65.0f;

    ez2_tempo_build(&chart, &g_tempo);
    g_tpm = chart.ticks_per_measure;
    {   /* lines past the last record, for the field's top edge at the end */
        unsigned last = 0;
        int t2, j2;

        for (t2 = 0; t2 < chart.track_count; t2++)
            for (j2 = 0; j2 < chart.tracks[t2].note_count; j2++)
                if (chart.tracks[t2].notes[j2].tick > last)
                    last = chart.tracks[t2].notes[j2].tick;
        free(g_bars);
        g_bar_n = chart_bars(&chart, last + 32u * (g_tpm ? g_tpm : 192u), &g_bars);
        if (g_bar_n < 0)
            g_bar_n = 0;
    }
    miss_window_ms = (double)(ini2.miss_ticks > ini.miss_ticks ? ini2.miss_ticks
                                                               : ini.miss_ticks) * ez2_tick_ms(ez2_tempo_slowest(&g_tempo));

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
            unsigned pics_t0;

            /* THE OPTION ROW'S OFF. m420a60 @0x420a60 leaves the song's
             * folder and loads BG\BlackBG instead (the scratch copy too);
             * the catch copy @0x46c4d0 loads nothing. The song's movie goes
             * with it (m41b900's own gate), and a user song's scene. */
            if (o->bga_off) {
                if (!catch_mode &&
                    ez2_bga_open(root, "BlackBG", &bga) == EZ2_BGA_OK)
                    ez2_bga_preload(bga, 0, 0);
                else
                    bga = 0;
                printf("background: off (the option)\n");
            } else
            /* A user-song package's BGA scene (a DJMAX `.vcq` or a `.scr`,
             * scene/bga.h) - preferred over the movie so DJM songs get their
             * native, resolution-independent sprite BGA. */
            if (ez2_usersongs_bga_scene(bgkey, mpath, sizeof mpath) &&
                ez2_bga_open_file(mpath, &bga) == EZ2_BGA_OK) {
                char pdir[2048];
                int clips = 0, texs = 0;

                /* A SHARED SCENE IS PERSONALISED FROM THE PACKAGE FOLDER.
                 * The songs with no BGA of their own point at one common
                 * clip (usersongs.h), so its `Dummy.png` placeholder is
                 * overridden by the package's own copy - the substitution
                 * the original makes with `Song\%s\MiniEyeCatch`
                 * (@0x401ae7). Only for a scene that lives OUTSIDE the
                 * package: a song with its own `bga/` keeps its own names. */
                if (ez2_usersongs_dir(bgkey, pdir, sizeof pdir) &&
                    strncmp(mpath, pdir, strlen(pdir)) != 0)
                    ez2_bga_set_texture_dir(bga, pdir);
                /* A beatmania III scene advances its program on the BAR, so
                 * it needs the song's own tempo or it drifts away from the
                 * music (scene/bga.h). Four beats to the bar. */
                if (chart.bpm > 1.0f)
                    ez2_bga_set_bar_seconds(bga, 240.0 / (double)chart.bpm);
                /* ...and better, the chart's own bar lines: the arcade counts
                 * its measure events, and a song whose bars are not all one
                 * length (a tempo change, a 3/4 bar) would drift off a fixed
                 * bar. The same lines the field draws (ez2_chart_bar_lines). */
                if (g_bar_n > 0) {
                    double *bt = (double *)malloc((size_t)g_bar_n * sizeof *bt);
                    int k;

                    if (bt) {
                        for (k = 0; k < g_bar_n; k++)
                            bt[k] = ez2_tempo_seconds(&g_tempo, g_bars[k], g_tpm);
                        ez2_bga_set_bar_times(bga, bt, g_bar_n);
                        free(bt);
                    }
                }
                /* AND ITS BACKGROUND CHANGES SEVERAL TIMES OVER. A beatmania
                 * III song names measures at which the scene is replaced
                 * rather than one scene for the whole song (scene/bga.h), four
                 * to thirty-one of them; the importer resolved each to a scene
                 * in the package. The bar length above has to be set first,
                 * which is why this follows it. */
                {
                    ez2_usersong_scene chg[64];
                    int nchg = ez2_usersongs_bga_schedule(bgkey, chg,
                                                          (int)(sizeof chg / sizeof chg[0]));
                    double bar = chart.bpm > 1.0f ? 240.0 / (double)chart.bpm : 0.0;
                    int ci, added = 0;

                    /* THE FIRST CHANGE IS THE SCENE ALREADY OPEN. The
                     * installer writes `Scene` from the schedule's own first
                     * entry, so honouring that entry re-opens what is on
                     * screen - a whole scene load for no picture. Later
                     * returns to it are real changes and are kept. */
                    for (ci = 0; ci < nchg &&
                                 strcmp(chg[ci].path, mpath) == 0; ci++)
                        ;
                    for (; ci < nchg; ci++) {
                        /* A package written before the importer timed its own
                         * measures carries the measure, and the only thing to
                         * do with one here is what the reader used to do
                         * inside the compositor: multiply by a bar of the
                         * header BPM. Re-import the song to get the real
                         * times (BM3-BGA.md 8.3). */
                        added += ez2_bga_add_change(
                            bga,
                            chg[ci].seconds >= 0.0 ? chg[ci].seconds
                                                   : chg[ci].measure * bar,
                            chg[ci].path);
                    }
                    /* EZ2_BGA_TRACE=1 makes the compositor say when each
                     * one actually lands - the only way to check a schedule
                     * without watching four minutes of song. */
                    if (getenv("EZ2_BGA_TRACE"))
                        ez2_bga_set_trace(bga, 1);
                    if (added)
                        printf("background: %d scheduled changes%s\n", added,
                               chg[0].seconds < 0.0
                                   ? " (by measure - re-import to time them)"
                                   : "");
                }
                /* AND IT IS DRAWN FULL SCREEN, as beatmania III draws it:
                 * the background fills the display and the play field sits
                 * on top. The original centres its field so the middle of
                 * the picture is what the field covers, while EZ2 puts the
                 * field at an edge and covers one side instead - but the
                 * background is full screen either way, so it is left as
                 * authored and takes the same COVER / NATIVE / BACKDROP
                 * treatment as an EZ2 scene. `ez2_bga_set_rect` can box it
                 * into part of the screen; nothing asks for that. */

                ez2_bga_preload(bga, &clips, &texs);
                printf("background: scene %s (%d clips / %d textures)\n",
                       mpath, clips, texs);
            } else
            /* A song with a background of pictures (ez2/picbga.h): it says
             * the movie's part as well, so it comes before it. */
            if (ez2_usersongs_bga_pictures(bgkey, mpath, sizeof mpath) &&
                (pics_t0 = ezTimeMs(), ez2_bga_open_pictures(mpath, &bga)) == EZ2_BGA_OK)
                printf("background: pictures %s, loaded in %u ms\n", mpath,
                       ezTimeMs() - pics_t0);
            else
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

    /* THE SCENE RENDERER'S SPIKE (SCENE-RENDERER.md step 1): EZ2_SCENE names
     * an EZ2DEMOSCENE project or preset, drawn on the chart's beat instead
     * of the BGA (EZ2_SCENE_LAYER=under keeps the BGA over it). Never in
     * faithful mode; with no library or a scene that fails, the BGA draws
     * as it always did. EZ2_SCENE_SIZE=WxH, default twice the canvas. */
    scene_rec = getenv("EZ2_SCENE_RECORD") && getenv("EZ2_SCENE_RECORD")[0];
    if (!ez2_faithful() &&
        ((getenv("EZ2_SCENE") && getenv("EZ2_SCENE")[0]) || scene_rec)) {
        int cw = SCREEN_W, ch = SCREEN_H, sw, sh;
        const char *sz = getenv("EZ2_SCENE_SIZE");
        const char *layer = getenv("EZ2_SCENE_LAYER");

        ezGetCanvas(&cw, &ch);
        sw = cw * 2;
        sh = ch * 2;
        if (sz && sscanf(sz, "%dx%d", &sw, &sh) != 2)
            sw = cw * 2, sh = ch * 2;
        scene_replaces = !(layer && strcmp(layer, "under") == 0);
        scene_field_mode = getenv("EZ2_SCENE_FIELD") && getenv("EZ2_SCENE_FIELD")[0] &&
                           getenv("EZ2_SCENE_FIELD")[0] != '0';
        scene = ez2_scene_open(getenv("EZ2_SCENE"), sw, sh);
        /* EZ2_SCENE_RECORD (step 5): record what the scene is told, for
         * EZ2SKIN's editor - with no scene, on a recorder that draws
         * nothing, so the stage looks as it always does. */
        if (scene_rec) {
            if (!scene)
                scene = ez2_scene_open_recorder();
            ez2_scene_record(scene, getenv("EZ2_SCENE_RECORD"), "play");
        }
        scene_song_words(scene, id.stem, o->table_level > 0 ? o->table_level : ini.level,
                         id.mode_name, ez2_tier_name(id.tier));
        memset(&scene_st, 0, sizeof scene_st);
        memset(&scene_st2, 0, sizeof scene_st2);
        memset(g_scene_judged, 0, sizeof g_scene_judged);
    }
    /* A THEME'S SKIN FOR THE STAGE (SKIN-EDITOR-ROADMAP.md A4): screens/
     * play.ini's [scene.skin...], the most particular role that exists -
     * mode and seats, mode, seats, every stage. It draws the whole screen;
     * the port plays the chart and feeds it, and draws only its fades. */
    {
        const char *env = getenv("EZ2_SCENES");
        static ez2_screen_spec *pspec;
        char role[64], path[1024];
        const char *const tries[4] = { "skin.%s.2p", "skin.%s", "skin.2p", "skin" };
        int k;

        pspec = screen_spec_reload(pspec, "play.ini");
        for (k = 0; !skin_play && pspec && !ez2_faithful() &&
                    (g_cfg.scenes || (env && env[0] && env[0] != '0')) && k < 4; k++) {
            if (!duo && strstr(tries[k], "2p"))
                continue;
            snprintf(role, sizeof role, tries[k], id.mode_name);
            if (ez2_screen_scene_file(pspec, role, path, sizeof path)) {
                int cw = SCREEN_W, ch = SCREEN_H;
                ez2_scene *sk;

                ezGetCanvas(&cw, &ch);
                sk = ez2_scene_open(path, cw * 2, ch * 2);
                if (sk) {
                    if (scene)
                        ez2_scene_close(scene);
                    scene = sk;
                    skin_play = 1;
                    scene_replaces = 1;
                    scene_field_mode = 1;
                    if (scene_rec)
                        ez2_scene_record(scene, getenv("EZ2_SCENE_RECORD"), "play");
                    scene_song_words(scene, id.stem,
                                     o->table_level > 0 ? o->table_level : ini.level,
                                     id.mode_name, ez2_tier_name(id.tier));
                    memset(&scene_st, 0, sizeof scene_st);
                    memset(&scene_st2, 0, sizeof scene_st2);
                    memset(g_scene_judged, 0, sizeof g_scene_judged);
                }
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
        /* StreetMix1st: no chart0 at all. The ctor (panels.cpp:506) loads
         * System\cv2mix\1steyecatch\songinfo_1p.str as chart4 with the
         * song's own <key>_info.bmp in cell 3, and streetmix1st\effector\
         * Wait_Player.str as chart5, looping; update @0x41c8e0 ticks those
         * two every frame and latches m_f2d at once, so the stage starts
         * with them. (songinfo_2p.str is for player one's slot empty.) */
        if (cv2 && g_cv2_kind == 7) {
            char rel[300];

            if (root && ez2_vfs_resolve(root,
                    "system\\cv2mix\\1steyecatch\\songinfo_1p.str",
                    full, sizeof full))
                first1_info = ez2_bga_clip_open(full);
            if (first1_info) {
                /* g_songInfoName is the SONG's key (the BG and video folders
                 * use it too), where a CV2 stem carries its chart suffix -
                 * "4Freedom-5s1" - so the suffix comes off. */
                char key[128];
                char *dash;

                snprintf(key, sizeof key, "%s", id.song);
                dash = strrchr(key, '-');
                if (dash && dash != key)
                    *dash = 0;
                snprintf(rel, sizeof rel,
                         "system\\cv2mix\\1steyecatch\\%s_info.bmp", key);
                ez2_bga_clip_set_texture(first1_info, 3, 0, rel);
            }
            if (root && ez2_vfs_resolve(root,
                    "system\\cv2mix\\streetmix1st\\effector\\Wait_Player.str",
                    full, sizeof full))
                first1_wait = ez2_bga_clip_open(full);
            printf("  ready count: none - CV2's StreetMix1st (g_mixStyle 7)\n");
        } else if (root && ez2_vfs_resolve(root, leaf, full, sizeof full))
            ready_clip = ez2_bga_clip_open(full);
        if (ready_clip) {
            ready_total = ez2_bga_clip_frames(ready_clip);
            if (ready_total <= 0) {
                ez2_bga_clip_free(ready_clip);
                ready_clip = 0;
            }
        }
        if (ready_clip) {
            /* The ctor's last act (src/panels.cpp:547) puts the word in the
             * count's cells: ROUND <stage> for a battle, GET (READY) for one
             * player, and under CV2 ROUND <stage> with no mask of its own.
             * The .str names ROUND 1, whatever the stage. */
            int  battle = duo && game_mode_index(gds_mode) != 1;
            int  beat = o->round >= 0 && o->round < 4 && !o->demo ? o->round + 1 : 1;

            if (battle || cv2) {
                if (battle && !cv2) {
                    snprintf(leaf, sizeof leaf, "%sbattle_beat_%02d_mask.bmp",
                             kReadyDir[cv2], beat);
                    ez2_bga_clip_set_texture(ready_clip, 5, 0, leaf);
                }
                snprintf(leaf, sizeof leaf, "%sbattle_beat_%02d.bmp",
                         kReadyDir[cv2], beat);
                ez2_bga_clip_set_texture(ready_clip, 6, 0, leaf);
            }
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
        int lane2 = -1;     /* the second field's copy of the same track */

        for (i = 0; i < lane_count; i++)
            if (lanes[i] == t) {
                if (lane < 0) lane = i;
                else if (lane2 < 0) lane2 = i;
            }

        for (j = 0; j < chart.tracks[t].note_count; j++) {
            const ez2_note *e = &chart.tracks[t].notes[j];
            double when;

            /* EVERY RECORD IS PART OF THE WALK. drainQueue @0x40fd70 ends
             * the run when the cursor passes the LAST RECORD of the merged
             * list, whatever its type - a trailing volume, BPM, mark,
             * scroll or type-8 record after the last note keeps the stage
             * open until its own tick. The port ended at the last note or
             * sample and cut such songs short (the owner, 2026-09-03); the
             * scroll records were still left out (they `continue` below). */
            {
                double w = ez2_tempo_ms(&g_tempo, e->tick,
                                        chart.ticks_per_measure) + LEAD_IN_MS;

                if (w > end_all_ms) {
                    end_all_ms = w;
                    end_all_type = e->type;
                }
            }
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
            /* THE TRACK'S VOLUME, walked like any record: applyEvent's kind
             * 4 (disk type 2) writes the entry's +0x18, which every later
             * trigger on that track multiplies in - the player's tracks too.
             * 61,608 of them differ from 127 across 5,733 shipped charts. */
            if (e->type == EZ2_NOTE_VOLUME) {
                if (g_vol_count < MAX_NOTES) {
                    VolEvent *ve = &g_vols[g_vol_count++];

                    ve->time_ms = ez2_tempo_ms(&g_tempo, e->tick,
                                               chart.ticks_per_measure)
                                  + LEAD_IN_MS;
                    ve->track = t;
                    ve->side  = own_order && lane >= 0 ? 0 : -1;
                    ve->value = e->value;
                }
                continue;
            }
            if (e->type != EZ2_NOTE_NOTE)
                continue;
            when = ez2_tempo_ms(&g_tempo, e->tick, chart.ticks_per_measure) + LEAD_IN_MS;

            if (own_order && lane >= 0 && lane_player[lane])
                continue;      /* 2P's alone: from their own copy, below */
            if (lane >= 0 && g_note_count < MAX_NOTES) {
                PlayNote *p = &g_notes[g_note_count++];
                play_note_make(p, e, lane, t, chart.ticks_per_measure);
                /* THE GAME'S NOTE TOTAL COUNTS A HOLD'S INSTALMENTS - each
                 * one is a scored note through the sink (see ez2/score.h),
                 * and +0xe105bc came out as 242 heads + 309 instalments on
                 * the traced stage. So does the maximum, and so does the
                 * rate. The counter is the game's own @0x42f2d0. */
                /* EZ2CATCH COUNTS EVERY RECORD ONCE. CatchPlayer::m473400
                 * @0x473400 adds 1 per hit while g_catchJudging is 0 -
                 * which it always is (the select's ctor clears it and no
                 * reachable code sets it) - so a long fruit is one note,
                 * kinds 9..12 included. */
                total_notes += catch_mode ? 1
                             : ez2_note_counted(p->kind, chart.ticks_per_measure,
                                                (unsigned)e->length,
                                                g_cv2_kind == 7 ? EZ2_HOLD_MIXSTYLE7 : 0);
                if (duo && lane_player[lane])
                    total_p2 += ez2_note_counted(p->kind,
                                                 chart.ticks_per_measure,
                                                 (unsigned)e->length,
                                                 g_cv2_kind == 7 ? EZ2_HOLD_MIXSTYLE7 : 0);
                /* AND THE OTHER FIELD'S COPY. Two players is two notes to
                 * hit, judged and scored apart - one note object each, the
                 * same tick. */
                if (lane2 >= 0 && !own_order && g_note_count < MAX_NOTES) {
                    PlayNote *q = &g_notes[g_note_count++];

                    *q = *p;
                    q->lane = lane2;
                    total_notes += ez2_note_counted(q->kind,
                                                    chart.ticks_per_measure,
                                                    (unsigned)e->length,
                                                    g_cv2_kind == 7 ? EZ2_HOLD_MIXSTYLE7 : 0);
                    if (lane_player[lane2])
                        total_p2 += ez2_note_counted(q->kind,
                                                     chart.ticks_per_measure,
                                                     (unsigned)e->length,
                                                     g_cv2_kind == 7 ? EZ2_HOLD_MIXSTYLE7 : 0);
                }
            } else if (lane < 0 && g_auto_count < MAX_NOTES) {
                AutoNote *a = &g_auto[g_auto_count++];
                a->time_ms   = when;
                a->key_index = e->key_index;
                a->velocity  = e->velocity;
                a->pan       = e->pan;
                a->kind      = e->unknown;
                a->track     = t;
                a->fired     = 0;
            }
        }
    }
    /* 2P'S LANES FROM 2P'S OWN ORDER: the notes, and the volume records that
     * moved with them. All else - the backing, the tempo, the scroll - is the
     * same record on both and was read above. */
    for (i = 0; own_order && i < lane_count; i++) {
        t = lanes[i];
        if (!lane_player[i] || t < 0 || t >= chart2.track_count)
            continue;
        for (j = 0; j < chart2.tracks[t].note_count; j++) {
            const ez2_note *e = &chart2.tracks[t].notes[j];

            if (e->type == EZ2_NOTE_VOLUME && g_vol_count < MAX_NOTES) {
                VolEvent *ve = &g_vols[g_vol_count++];

                ve->time_ms = ez2_tempo_ms(&g_tempo, e->tick,
                                           chart.ticks_per_measure) + LEAD_IN_MS;
                ve->track = t;
                ve->side  = 1;
                ve->value = e->value;
            } else if (e->type == EZ2_NOTE_NOTE && g_note_count < MAX_NOTES) {
                PlayNote *p = &g_notes[g_note_count++];
                long counted;

                play_note_make(p, e, i, t, chart.ticks_per_measure);
                counted = ez2_note_counted(p->kind, chart.ticks_per_measure,
                                           (unsigned)e->length,
                                           g_cv2_kind == 7 ? EZ2_HOLD_MIXSTYLE7 : 0);
                total_notes += counted;
                total_p2    += counted;
            }
        }
    }
    if (own_order)
        ez2_chart_free(&chart2);
    qsort(g_notes, (size_t)g_note_count, sizeof g_notes[0], cmp_note);
    qsort(g_auto,  (size_t)g_auto_count,  sizeof g_auto[0],  cmp_auto);
    qsort(g_vols,  (size_t)g_vol_count,   sizeof g_vols[0],   cmp_vol);
    qsort(g_scrollpts, (size_t)g_scrollpt_count, sizeof g_scrollpts[0],
          cmp_scrollpt);

    /* THE OPTION TABLE (ez2/optword.h): the song select's publish, then
     * beginStage's copy into each player, then what beginStage and the panel
     * do with it before the first frame - in the original's order: the 5D
     * note rates first (randomizeHits, from beginStage), the 4D lane factors
     * after (resetLanes, from the panel beginStage builds). One player's
     * table is the other's unless 2P chose their own. */
    {
        int pl, li, ni;
        char *cv2_stem = g_song_stem;

        snprintf(g_song_stem, sizeof g_song_stem, "%s", id.stem);
        strip_variant(g_song_stem);
        g_cv2_scroll = (id.mode == EZ2_MODE_CV2);
        for (pl = 0; pl < EZ2_PLAYERS; pl++) {
            ez2_optword_select sel;
            int rev;

            memset(&sel, 0, sizeof sel);
            sel.mode_index = (int)id.mode;
            sel.fader = po[pl].fader;
            sel.order = po[pl].order;
            sel.panel = po[pl].panel;
            /* g_37dcef8: the select's dial, which its ctor starts at 1 */
            sel.cv2_speed = po[pl].speed_index >= 0
                ? ez2_speed_step_song(po[pl].speed_index, 0,
                                      EZ2_SPEED_STEPS - 1, cv2_stem)
                : 1;
            memset(&g_ow[pl], 0, sizeof g_ow[pl]);
            rev = ez2_optwords_publish(&g_ow[pl], &sel);
            g_reverse[pl] = rev;
            g_rung[pl] = ez2_optwords_rung(&g_ow[pl]);
        }
        for (pl = 0; pl < (duo ? EZ2_PLAYERS : 1); pl++) {
            if (!g_ow[pl].a[EZ2_OW_5D])
                continue;
            /* track by track, each track's hits in time order */
            for (li = 0; li < lane_count; li++) {
                if ((duo ? (lane_player[li] ? 1 : 0) : 0) != pl)
                    continue;
                for (ni = 0; ni < g_note_count; ni++)
                    if (g_notes[ni].lane == li)
                        g_notes[ni].rate = ez2_optwords_note_rate();
            }
        }
        for (pl = 0; pl < (duo ? EZ2_PLAYERS : 1); pl++) {
            if (!g_ow[pl].a[EZ2_OW_4D])
                continue;
            for (li = 0; li < lane_count; li++)
                if ((duo ? (lane_player[li] ? 1 : 0) : 0) == pl)
                    g_lane_rate[li] = ez2_optwords_lane_factor();
        }
        if (g_cv2_scroll) {
            /* THE SCROLL IS THE RUNG'S. live_pct stays in step with it from
             * here on (cv2_speed_key), so every percent-based line below
             * drives the ladder without knowing it. */
            live_pct = rung_pct(0);
            rung_first = g_rung[0];
            fx.speed_index = g_rung[0];
            fx_stamp(&fx, (int)chart.bpm, live_pct,
                     green_number(ez2_readout_bpm(id.mode, (int)chart.bpm, live_pct, ini.measure_scale), 0));
        }
        for (pl = 0; pl < (duo ? EZ2_PLAYERS : 1); pl++)
            if (po[pl].fader || po[pl].panel)
                printf("  %soptions: fader %d, panel %d%s%s%s\n",
                       pl ? "2P " : "", po[pl].fader, po[pl].panel,
                       g_reverse[pl] ? " - REVERSE" : "",
                       g_ow[pl].a[EZ2_OW_4D] ? " - 4D" : "",
                       g_ow[pl].a[EZ2_OW_5D] ? " - 5D" : "");
        if (!duo)
            g_reverse[1] = g_reverse[0];   /* a lone player's whole screen */
        if (g_cv2_scroll)
            printf("  scroll: CV2Mix rung %d = x%.2f (g_panelRateLadder)\n",
                   g_rung[0], (double)ez2_speed_rate(g_rung[0]));
    }

    /* AND THE GEOMETRY, once the chart's own scroll events are collected.
     * MeasureScale is the lane's base rate (resetLanes @0x427680 out of the
     * director's f320), forced to 1.6 outside modes 6/7/8/9/12 by m420640
     * @0x420640 - ez2_song_ini_apply_measure_scale has already done that. */
    ez2_scroll_init(&g_scroll[0], ini.measure_scale, chart_beat(),
                    ez2_scroll_target(live_pct, g_chart_mult));

    /* PLAYER TWO'S OWN OPTIONS.
     *
     * `same` is the fidelity switch and it was decided at the top of this
     * function, from the two RESOLVED sets. When it holds - every one-player
     * run, and every credit where 2P opened no panel - nothing here happens,
     * `g_scroll_split` stays clear, the second scroll is never consulted, and
     * the field is drawn exactly as it was before per-player options existed.
     * ez2/playeropts.h states that rule; this is where it is kept.
     *
     * When the two sides DO differ: the dial is a lane's own scroll, the note
     * skin and the black panel are 2P's own skin, the fader and panel rows
     * their own option table, and the order their own copy of the chart. */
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
            if (po[1].black != po[0].black)
                printf("  2P plays the %s panel - their field is their own "
                       "STYLE file, so this one does apply\n",
                       po[1].black ? "Black" : "ordinary");
            g_scroll_split = (live_pct2 != live_pct);
        }
    }
    if (g_cv2_scroll) {
        /* CV2MIX: each side's own rung, equal unless 2P chose their own
         * dial - the percent the 2P branch above took is the effector's,
         * which does not move CV2's notes. */
        live_pct2 = rung_pct(1);
        g_scroll_split = duo && live_pct2 != live_pct;
    }
    ez2_scroll_init(&g_scroll[1], ini.measure_scale, chart_beat(),
                    ez2_scroll_target(live_pct2, g_chart_mult));
    /* NO OPTION PANEL OVER THE FIELD. The song select's EffectPanel.str was
     * drawn here for a while and it was the wrong asset: the original has a
     * DEDICATED, reduced in-play panel - system\InGameEffector\ - and the
     * port already draws it (FxPanel, fx_load/fx_stamp above). It carries
     * what belongs in a song: the speed readout and the two boosts. The
     * select panel's arrangement, fade and BG rows are pre-song choices, and
     * a 363 px page over the play field to show them was covering the notes
     * the player was trying to hit. */
    /* The map the file-scope draw helpers read. `lane_player[]` is this
     * function's local and they cannot see it. It is published for ANY
     * two-player stage, not only a speed-split one: it is what picks a
     * lane's FIELD, and with two fields that decides which half of the
     * screen a note is drawn on. Gated on the split, both players' notes
     * came out on player one's field. */
    if (duo || g_scroll_split) {
        int li;

        for (li = 0; li < EZ2_MAX_LANES; li++)
            g_lane_player[li] = (unsigned char)(lane_player[li] ? 1 : 0);
    }
    /* AND WHETHER THE SEATS ARE BOTH TAKEN, which is what decides the
     * keysound pan (lane_pan_pos). Not the same question as the split. */
    g_two_players = duo;
    {
        int li;

        for (li = 0; li < EZ2_MAX_LANES; li++) {
            ez2_track_role r = li < lane_count ? ez2_track_role_of(lanes[li]) : EZ2_TRACK_KEY_1P;

            g_lane_role[li] = (unsigned char)(
                r == EZ2_TRACK_SCRATCH_1P || r == EZ2_TRACK_SCRATCH_2P ? EZS_LANE_SCRATCH :
                r == EZ2_TRACK_PEDAL_1P || r == EZ2_TRACK_PEDAL_2P ? EZS_LANE_PEDAL :
                r == EZ2_TRACK_EFFECTOR_1P || r == EZ2_TRACK_EFFECTOR_2P ? EZS_LANE_EFFECTOR :
                EZS_LANE_KEY);
        }
        g_scene_roles_sent = 0;
        memset(g_scene_timing, 0, sizeof g_scene_timing);
    }
    if (g_scroll_split)
        printf("  scroll: 2P runs %d%% where 1P runs %d%% - the field is "
               "split\n", live_pct2, live_pct);

    /* 2P'S OWN NOTE SKIN needs nothing here any more: their field is a skin
     * of its own, loaded above with po[1].note_style. This used to reach
     * into player ONE's skin and set the style on the lanes numbered past
     * its own - the shared-field arrangement, left behind when the second
     * field arrived. */
    printf("  scroll: %d%% x MeasureScale %.2f = %.2f px/tick, "
           "%d BPM readout%s\n",
           live_pct, (double)ini.measure_scale,
           (double)ez2_scroll_offset(&g_scroll[0], 1.0, 0.0, 1.0f, 1.0f),
           ez2_readout_bpm(id.mode, (int)chart.bpm, live_pct, ini.measure_scale),
           g_scrollpt_count ? " (the chart moves it)" : "");

    /* WHEN THE STAGE IS OVER: when the player's walk runs off the end of
     * the chart (drainQueue @0x40fd70 drops the playing flag, update2
     * @0x4249e0 reads it back as `notify->playState() == 0` and calls m424830,
     * which orders the 26-tick fade @0x450420 and nothing else - no tail,
     * no held-key gate; SCREEN-AUDIT.md 5.3). The end is the last record -
     * its START: the walk applies a record at its own tick, and a long
     * note is one record. The port added a final hold's length, which kept
     * the stage open until the tail. */
    for (i = 0; i < g_note_count; i++)
        if (g_notes[i].time_ms > end_ms) end_ms = g_notes[i].time_ms;
    for (i = 0; i < g_auto_count; i++)
        if (g_auto[i].time_ms > end_ms) end_ms = g_auto[i].time_ms;
    if (end_all_ms > end_ms) {
        printf("  song end: last record is type %d at %.1f s, %.1f s after "
               "the last note or sample\n", end_all_type, end_all_ms / 1000.0,
               (end_all_ms - end_ms) / 1000.0);
        end_ms = end_all_ms;
    }
    if (o->demo && end_ms > LEAD_IN_MS + o->demo * 1000.0)
        end_ms = LEAD_IN_MS + o->demo * 1000.0;

    /* An EZ2DJ 1st background is authored on the CHART clock - measures and
     * beats - so now that the tempo map is known it can be put on the
     * scene player's 60 Hz one (B1). Every other scene ignores this. */
    if (bga)
        ez2_bga_retime(bga, bga_chart_ms, &chart.ticks_per_measure);

    /* --- samples --- */
    if (!ez2_vfs_sibling(chart_path, "ezi", sibling, sizeof sibling))
        snprintf(sibling, sizeof sibling, "%s", chart_path);
    ezi_text = index_ready ? 0 : ez2_file_read_decrypted(sibling, exe, EZ2_KEY_EZI, &n);
    if (index_ready ||
        (ezi_text && ez2_ezi_parse((const char *)ezi_text, n, &index) == EZ2_EZI_OK)) {
        char dir[1024], swapped[EZ2_EZI_NAME];
        const char *slash = strrchr(chart_path, '/');
        snprintf(dir, sizeof dir, "%.*s",
                 slash ? (int)(slash - chart_path) : 1, slash ? chart_path : ".");
        for (i = 0; i < index.count; i++) {
            const ez2_ezi_entry *e = &index.entries[i];
            if (e->note < 0 || e->note >= EZ2_EZI_SLOTS)
                continue;
            /* A REPEATED NOTE KEEPS ITS LAST ENTRY. loadEZI @0x411090 stores
             * each line into sampleTable[note] as it reads, so a later line
             * overwrites; the port kept the first (A5 - one shipped file). */
            if (ez2_ezi_lookup(&index, e->note) != e)
                continue;
            if (!ez2_ezi_resolve(e->name, swapped, sizeof swapped))
                continue;
            samples_add(e->note, swapped);
        }
        sample_total = index.count;
        warm_stop();                    /* these read what it had left */
        samples_at = ezTimeMsF();
        samples_start(dir);
        ez2_ezi_free(&index);
    }
    warm_stop();                        /* the select's read-ahead of them */

    /* AN OUTPUT THAT STOPPED in an earlier stage (unplugged, an exclusive
     * endpoint gone, an ASIO reset) played that stage on the wall clock;
     * this one gets its sound back (PERF-REVIEW.md P11). */
    if (ezAudioRecover())
        printf("  audio: the output was reopened\n");
    /* The voices - a sample's two channels - open with it, before the song,
     * not on first use: a first hit allocated its channel and could grow
     * the mixer's registry under the mixer's lock (PERF-REVIEW.md P7). The
     * entries start at the stage's reset - unbound, 127, centre.
     *
     * THE LOUDNESS TRIM goes on them as they open: the chart's measured
     * level against settings.ini's Loudness policy (ez2/loudness.h), 0 dB
     * - the song as shipped - when there is nothing to do. Only these
     * voices: the stage's own sounds (READY, gauge over) keep their level. */
    {
        char lkey[EZ2_LOUD_KEY];

        g_voice_trim_db = ez2_loud_chart_key(chart_path, lkey, sizeof lkey, 0, 0)
                        ? ezp_loud_trim(0, lkey) : 0.0;
        if (g_voice_trim_db != 0.0)
            printf("  loudness: %s %+.1f dB\n", lkey, g_voice_trim_db);

    }
    /* Under a READY count they come in while it shows (samples.c); with no
     * count, or where a run counts its frames, all of them now. */
    if (!counting || fast || !warm_is_on())
        samples_in(-1.0, &sample_count);
    if (!samples_left()) {
        printf("  samples: %d of %d named by the .ezi\n", sample_count, sample_total);
        load_say(chart_path, stage_at, samples_at, sample_count);
    }
    ez2_kez_reset(&g_kez);
    moments_find(chart_path);

    /* A carried gauge is never zero (a dead stage is game over), so zero -
     * a caller that filled PlayOpts with memset - means full too. */
    ez2_score_init(&sc, o->gauge_in > 0.0f ? o->gauge_in : EZ2_GAUGE_MAX,
                   EZ2_GAUGE_MAX);
    ez2_score_init(&sc2, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    /* EZ2CATCH scores by a different model, not a different constant - see
     * ez2/score.h. Chosen from the chart's own mode. */
    if (catch_mode) {
        ez2_score_set_model(&sc, EZ2_SCORE_CATCH);
        ez2_score_set_model(&sc2, EZ2_SCORE_CATCH);
        sc.cv2_catch = sc2.cv2_catch = (id.mode == EZ2_MODE_CV2);
        sc.race = sc2.race = ini.race_mode != 0;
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
    /* g_modeIndex == 1: RubyMix's break run waits for the game-over latch
     * (0x42e710) - see ez2_score.break_run. */
    sc.ruby = sc2.ruby = (id.mode == EZ2_MODE_RUBY);
    /* StreetMix1st pays a hold's instalments without the -1 (holdtick.cpp,
     * `if (g_mixStyle != 7)`; PORT-DELTAS finding 4) - AND its note total
     * counts no instalments at all (@0x42f354: `g_mixStyle == 7` jumps to
     * the kind-6-only arm), so on the cabinet a perfect StreetMix1st play
     * scores past its own maximum: 4Freedom-5s1 pays 735 KOOLs against a
     * total of 502. Faithful, not a port bug; the CV2 grade reads the hit
     * ladder and caps at S. */
    if (g_cv2_kind == 7) {
        sc.hold_flags |= EZ2_HOLD_MIXSTYLE7;
        sc2.hold_flags |= EZ2_HOLD_MIXSTYLE7;
    }
    memset(lane_down, 0, sizeof lane_down);
    /* THE AUTO ASSIST (o->opts[0].auto_assist, one for the whole stage: the
     * flags m41fb20 @0x41fb20 asks are global). It takes a lane by the keys
     * that drive it. Full autoplay is its own thing and comes first. */
    for (i = 0; i < EZ2_MAX_LANES; i++)
        flare[i] = -1;
    memset(lane_auto, 0, sizeof lane_auto);
    if (gds_ok && !auto_play && !catch_mode && !scratch_mode)
        for (i = 0; i < lane_count && i < EZ2_MAX_LANES; i++) {
            int slot = duo && i >= lane_p1, at = slot ? i - lane_p1 : i;

            if (at < gds.slots[slot].count &&
                (ez2_auto_assist_key(id.mode, o->opts[0].auto_assist,
                                     gds.slots[slot].lanes[at].key) ||
                 ez2_auto_assist_key(id.mode, o->opts[0].auto_assist,
                                     gds.slots[slot].lanes[at].key2))) {
                lane_auto[i] = any_auto = 1;
                ez2_skin_set_auto(skin_for_lane(i), track_for_lane(i));
            }
        }

    printf("%s\n  %s %s, %d lanes, %ld notes, %d backing  (%s)\n", chart_path,
           ez2_mode_name(id.mode), ez2_tier_name(id.tier), lane_count,
           total_notes, g_auto_count,
           gds_ok ? "lane order and key map from the mode's .gds"
                  : "no .gds - lane order is a guess");
    printf("  windows %d/%d/%d/%d ticks (%s) = %.0f/%.0f/%.0f/%.0f ms "
           "at %.1f bpm\n",
           ini.kool_ticks, ini.cool_ticks, ini.good_ticks, ini.miss_ticks,
           catch_mode ? "raw" : id.mode == EZ2_MODE_CV2 ? "+1 widened" : "+3 widened",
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
        {
            ez2_mode em = ez2_mode_from_name(gds_mode);

            wide_fx = !duo && (g_cv2_kind == 5 ||
                               em == EZ2_MODE_CLUB || em == EZ2_MODE_10RADIO ||
                               em == EZ2_MODE_SPACE || em == EZ2_MODE_14RADIO);
            printf("  effector: %s, START+scratch the 0.01 dial, START+D/J -/+10\n",
                   em == EZ2_MODE_SPACE || em == EZ2_MODE_14RADIO
                       ? "pedals speed -/+25, START+pedals boosts"
                       : "1/2 boosts, 3/4 speed -/+25");
        }
    }
    if (o_bga && o->bga_off)
        printf("  bga: off (the option)\n");
    else if (o_bga && bga == 0)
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
        /* Under the screen oracle the audio device is SDL's dummy, whose
         * clock moves but not at real time (a chart ran at half speed
         * against the frames, 2026-09-08); the wall clock is what the
         * original's recording is keyed to. */
        if (ezAudioTimeMsF() == start_ms || getenv("EZ2_ORACLE_OUT")) {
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
    /* the picture's clock: the wall clock's distance to the song's, followed
     * slowly (see THE DISPLAY TIME below) */
    double disp_ofs = 0.0;
    int disp_locked = 0;
    /* THE SONG'S FRAMES, for its line in the log (written at the stage's
     * end): every present from the end of the READY count on, with the song
     * time it showed, and the picture clock's steps. A cabinet's "sometimes
     * it is not smooth" then says which song, and when. */
    ez2_frame_acc song_frames, song_clock;
    unsigned long long song_seq = 0;
    double song_last_disp = 0.0;
    int song_acc = 0;
    while (running && (frame_limit < 0 || frames < frame_limit)) {
        double now, disp;
        EzInputEvent ev[32];
        int nev;
        /* THE LATE PRESENT CHOOSES THE PASS THAT DRAWS before it starts
         * (PERF-REVIEW.md P5): the others pump, judge and sound, and skip
         * the frame - drawing every pass and showing one in three made the
         * cabinet's passes longer than the margin. Always 1 when nothing
         * gates (no vsync, --fast, a frame budget). */
        int draw_pass = ezPresentDue();

        if (draw_pass)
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
        /* NO TEST HERE. The main game director never reads the TEST button:
         * its only input exits (0x424da6..0x424e3b) are getState(0) and, with
         * g_1b2eb44 up, START held 5 s. Measured 2026-09-28 (tools/oracle,
         * ez2oracle/testmid5k): TEST pressed 150 frames into a 5KeyMix chart
         * was delivered and ignored - no test screen, the stage played on.
         * The port used to stop the stage and open the test menu. The
         * runners' code-6 arm exists (session.h, EZ2_GAME_TEST), but TEST is
         * not what produces it. */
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
            /* THE SAMPLES COME IN MEANWHILE, and the word READY stays until
             * the last is there: past the first cue the count is the song's. */
            if (samples_left()) {
                const double hold = (ready_cue[0] - 1) * 1000.0 / 60.0;

                samples_in(2.0, &sample_count);
                if (!samples_left()) {
                    printf("  samples: %d of %d named by the .ezi, the last %.1f s into READY\n",
                           sample_count, sample_total,
                           ((double)ezTimeMs() - ready_at) / 1000.0 + ready_held / 1000.0);
                    load_say(chart_path, stage_at, samples_at, sample_count);
                    if (ready_held > 0.0)
                        ezLogf("load: READY waited %.0f ms for them\n", ready_held);
                } else if (ready_ms > hold) {
                    ready_held += ready_ms - hold;
                    ready_at += ready_ms - hold;
                    ready_ms = hold;
                }
            }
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
            /* THE ORACLE'S CHART MARK GOES ONE FRAME BEFORE THE ZERO. The
             * recorder hooks the original at KSongPlayerBase::start, and
             * its song clock - the audio position - begins some 12 ms after
             * that call, so the original's mark leads its zero; the port's
             * mark and zero fell on the same tick and every note and beam
             * sat 3-5 px (a sub-frame) ahead of the original's at the same
             * recorded time. Marking on the count's last frame puts the two
             * marks in the same relation to their zeros within a few ms. */
            /* AND IT IS LATCHED, NOT AN EQUALITY. `ready_frame` is derived
             * from the wall clock, so one long frame steps it past the
             * count's last and the mark was never raised at all - the whole
             * stage then recorded as one `play` screen and the comparer
             * paired a chart against a READY count (measured on
             * playcatch_hits: 6782 frames of "play" and no "chart"). */
            if (!chart_marked && ready_frame >= ready_total - 1 &&
                getenv("EZ2_ORACLE_OUT")) {
                chart_marked = 1;
                /* THE RECORDING'S MARK ONLY. The script's chart clock is
                 * raised a frame later, when the song's clock actually
                 * starts - see the note on ezOracleMark. Sharing the one
                 * call stamped every generated press a frame early. */
                ezOracleMark("chart");
            }
            if (ready_frame >= ready_total) {
                counting = 0;
                if (getenv("EZ2_TRACE_SCREENS"))
                    printf("ready count over: the notes at %.3f, the dial at %.3f\n",
                           (double)g_scroll[0].rate,
                           (double)ez2_scroll_target(live_pct, g_chart_mult));
                /* for the screen oracle: which recorded frame is the chart's
                 * zero (frames.txt carries the same clock) */
                if (getenv("EZ2_ORACLE_OUT")) {
                    printf("  chart zero at %u ms\n", ezTimeMs());
                }
                /* AND THE SCRIPT'S CHART CLOCK STARTS HERE, with the song's
                 * - the zero every generated press is stamped from. */
                if (getenv("EZ2_ORACLE_OUT"))
                    ezOracleScriptScreen("chart");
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
        if (frames == 30 && !o->demo)   /* settled: the result, meanwhile */
            warm_result(root, gds_mode, id.stem, ini.level);
        /* The chart's VOLUME records first, so a note at the same moment
         * already takes the new level. A record lands on the track's own
         * entry and on every lane that plays the track. */
        while (!counting && next_vol < g_vol_count &&
               g_vols[next_vol].time_ms <= now) {
            const VolEvent *ve = &g_vols[next_vol++];
            int li;

            if (KEZ_TRACK_ENTRY(ve->track) < EZ2_KEZ_ENTRIES)
                ez2_kez_track_volume(&g_kez, KEZ_TRACK_ENTRY(ve->track),
                                     ve->value);
            for (li = 0; li < lane_count && li < EZ2_MAX_LANES; li++)
                if (lanes[li] == ve->track &&
                    (ve->side < 0 || ve->side == (lane_player[li] ? 1 : 0)))
                    ez2_kez_track_volume(&g_kez, li, ve->value);
        }
        while (!counting && !song_stopped && next_auto < g_auto_count &&
               g_auto[next_auto].time_ms <= now) {
            AutoNote *a = &g_auto[next_auto++];
            if (a->time_ms < 1.0 && getenv("EZ2_TRACE_SCREENS"))
                printf("backing: key %d fires at chart %.1f ms, frame %d\n",
                       a->key_index, now, frames);
            /* applyEvent @0x40fc50 kind 1 on the track's own entry - the
             * matched setters (ez2_ds_level / ez2_ds_pan, oracle-checked)
             * with the track's volume in, on the sample's next buffer. */
            if (KEZ_TRACK_ENTRY(a->track) < EZ2_KEZ_ENTRIES)
                kez_sound(KEZ_TRACK_ENTRY(a->track), EZ2_PAN_CENTRE,
                          a->key_index, a->velocity, a->pan, a->kind);
        }

        /* --- input --- */
        nev = ezInputEvents(ev, 32);
        credit_pump(ev, nev);
        if (o->demo) {
            /* NOBODY PLAYS IT: whatever a panel says ends it, or nothing does */
            for (i = 0; i < nev && running; i++) {
                int ch = ev[i].channel, by = ch == EZ_IN_START ? DEMO_P1_START
                                           : ch == EZ_IN_P2_START ? DEMO_P2_START
                                           : ch == EZ_IN_TEST ? DEMO_TEST : 0;

                if (!ev[i].down || !by ||
                    (by != DEMO_TEST && (g_credit.have == 0 || !ez2_credit_enough(&g_credit))))
                    continue;
                res->demo_out = by;
                running = 0;
            }
            nev = 0;
            if (draw_pass)
                cards_tick();
            if (running && (cards_in() || cards_asked() || (g_credit.need && g_credit.have != demo_coins))) {
                res->demo_out = DEMO_LEFT;
                running = 0;
            }
            /* the last second and a half goes out softly. As loud as the title's
             * song, and silent when that is */
            {
                double left = (end_ms - now) / 1500.0;
                int v = !title_sings() ? 0
                      : counting || left >= 1.0 ? 100 : left <= 0.0 ? 0 : (int)(left * 100.0);

                if (v != demo_volume) {
                    demo_volume = v;
                    ezp_volume_apply();
                    ezAudioMasterVolume(ezAudioMasterVolumeGet() * v / 100);
                }
            }
        }
        /* THE FLOW FILE'S OVERLAY (flow.c / screens.c): drawn at the end of
         * this frame, dismissed by its own press - which the game still
         * sees; a hint never eats a note. */
        if (screen_overlay_live()) {
            /* every pass's events, until a pass that draws hands them over */
            int room = (int)(sizeof g_overlay_ev / sizeof g_overlay_ev[0]) - g_overlay_events;
            int take = nev < room ? nev : room;

            memcpy(g_overlay_ev + g_overlay_events, ev, (size_t)take * sizeof ev[0]);
            g_overlay_events += take;
        }
        for (i = 0; i < nev; i++) {
            int lane = -1;
            int fx_lane = 0;          /* an effector button playing a lane */
            /* Which lanes this event actually plays. One, normally; in
             * ScratchMix a strum fires every fret that is down. */
            int fire[EZ2_MAX_LANES], nfire = 0, fi;
            double ks_press = 0.0;   /* the press stamp reseedLane gets */

            /* Channel to lane. The scratch is two directions onto one lane;
             * beyond that this is positional and follows mode.c's order,
             * which is the part that is NOT verified - see mode.h. */
            /* The effector row rides above the lane mapping - update2
             * @0x41e620's model. START arms the speed section; effector
             * keys 1/2 toggle the boosts (control ids 6/7); the turntable
             * with START held is the speed dial (commands 0x22/0x23,
             * handlers +/-25 @0x422f48/0x422fd7 = ez2_speed_step_percent).
             * EFFECT3/4 keep the port's bare +/- for scripting. */
            /* EZ2CATCH'S MID-SONG TURN. Effector6thStyle::update2 @0x41e67f,
             * mode 10: either START held (4 or 5 in state 3) and a pedal
             * pressed (0x11 or 0x19 in state 2) flips g_1b2e894, the
             * paddle's reverse. Both seats count - one player stands across
             * the whole cabinet in this mode. */
            if (catch_mode && (ev[i].channel == EZ_IN_START ||
                               ev[i].channel == EZ_IN_P2_START))
                catch_start[ev[i].channel == EZ_IN_P2_START] = ev[i].down;
            if (catch_mode && ev[i].down &&
                (ev[i].channel == EZ_IN_PEDAL ||
                 ev[i].channel == EZ_IN_P2_PEDAL) &&
                (catch_start[0] || catch_start[1])) {
                catch_turn = !catch_turn;
                continue;
            }
            if (ev[i].channel == EZ_IN_START ||
                ((duo || wide_fx) && ev[i].channel == EZ_IN_P2_START)) {
                int side = (ev[i].channel == EZ_IN_P2_START) ? 1 : 0;

                start_held[side] = ev[i].down;
                if (duo && ev[i].down && !g_cv2_scroll) {
                    /* the panel stays up while it is held, and says theirs */
                    int pct = side ? live_pct2 : live_pct;

                    fx_stamp(&fx, (int)chart.bpm, pct,
                             green_number(ez2_readout_bpm(id.mode, (int)chart.bpm, pct, ini.measure_scale), side));
                }
                continue;
            }

            /* PER MODE, per Effector6thStyle::update2 @0x41e620 (SCREEN-
             * AUDIT.md 5.6): in 7StreetMix and StreetMix (3/7) nothing on
             * the effector row fires unless a seated side holds START; in
             * SpaceMix and 14RadioMix (5/9) the row jumps to its radio
             * ladder before keys 8/9 are read, so effector 3/4 do nothing
             * and the +-25 is on the PEDALS (0x11 down, 0x19 up) without
             * START - and with START held the pedals are the boosts. The row
             * is four lanes there and nothing else, START held or not.
             * CV2's AndromedaMix (0x41e620's style 5) has the pedals as lanes
             * too, so nothing fires without a START: 1P's makes the pedals
             * the boosts and 2P's makes them the speed. */
            {
                /* THE ROLE OF THE EFFECTOR ROW FOLLOWS THE DESCRIPTOR THE
                 * LANES CAME FROM, and on CV2 that is the SUB-mode. A CV2
                 * stage runs 5-key, 7-key, club or space charts under
                 * `CV2Mix`, so asking the session's mode name gave EZ2_MODE_CV2
                 * here, `is37` came out false, and its 7-key charts had their
                 * two extra lanes - which ARE the effector buttons - eaten by
                 * the boost toggles instead of judged (the owner, 2026-09-08:
                 * "for 7k mode the two effector keys didn't register").
                 * gds_mode is the same name gds_key_for_channel resolved the
                 * lanes with, so the two cannot disagree again. */
                ez2_mode em = ez2_mode_from_name(gds_mode);
                int start_any = start_held[0] || start_held[1];
                int is37 = em == EZ2_MODE_7STREET || em == EZ2_MODE_RADIO;
                int is59 = em == EZ2_MODE_SPACE || em == EZ2_MODE_14RADIO;
                int andro = g_cv2_kind == 5;

                /* In the 7-key and 14-key families the effector buttons
                 * ARE lanes (gds_key_for_channel: keys 6/7, and 8/9 in the
                 * 14-key ones), so with START up they go to the lane switch
                 * below and skip every gesture. START held keeps them the
                 * gestures they are everywhere else. */
                fx_lane = (!start_any &&
                           (is37 && (ev[i].channel == EZ_IN_EFFECT1 ||
                                     ev[i].channel == EZ_IN_EFFECT2 ||
                                     /* AND 8/9 ARE THE SIXTH AND SEVENTH KEYS
                                      * OF THE OTHER PANEL. With one player
                                      * they belong to nobody and are dropped
                                      * below; with two they are player two's
                                      * two extra lanes, the same buttons
                                      * 6/7 are for player one. */
                                     (duo && (ev[i].channel == EZ_IN_EFFECT3 ||
                                              ev[i].channel == EZ_IN_EFFECT4))))) ||
                          ((is59 || andro) && ev[i].channel >= EZ_IN_EFFECT1 &&
                                              ev[i].channel <= EZ_IN_EFFECT4);
                if (is37 && !start_any && !fx_lane &&
                    ev[i].channel >= EZ_IN_EFFECT1 &&
                    ev[i].channel <= EZ_IN_EFFECT4)
                    continue;
                if ((is59 || (andro && start_any)) && ev[i].down &&
                    (ev[i].channel == EZ_IN_PEDAL ||
                     ev[i].channel == EZ_IN_P2_PEDAL)) {
                    if (andro ? start_held[0] : start_any) {
                        if (ev[i].channel == EZ_IN_PEDAL)
                            fx.bass_on = !fx.bass_on;
                        else
                            fx.treble_on = !fx.treble_on;
                        fx_tone(&fx);
                        fx_stamp(&fx, (int)chart.bpm, live_pct,
                                 green_number(ez2_readout_bpm(id.mode, (int)chart.bpm, live_pct, ini.measure_scale), 0));
                        fx.frame = 0;
                    } else if (g_cv2_scroll) {
                        dial_turn(&fx, BOTH, ev[i].channel == EZ_IN_PEDAL ? -1 : 1,
                                  duo, &live_pct, &live_pct2);
                        fx_stamp(&fx, (int)chart.bpm, live_pct,
                                 green_number(ez2_readout_bpm(id.mode, (int)chart.bpm, live_pct, ini.measure_scale), 0));
                        fx.frame = 0;
                    } else {
                        dial_turn(&fx, BOTH, ev[i].channel == EZ_IN_PEDAL ? -25 : 25,
                                  duo, &live_pct, &live_pct2);
                        fx_stamp(&fx, (int)chart.bpm, live_pct,
                                 green_number(ez2_readout_bpm(id.mode, (int)chart.bpm, live_pct, ini.measure_scale), 0));
                        fx.frame = 0;
                    }
                    if (andro)
                        continue;   /* a gesture, not the lane it plays */
                    /* SpaceMix's descriptor has no pedal lane, so the lane
                     * switch below drops it */
                }
            }
            if (!fx_lane && ev[i].down && (ev[i].channel == EZ_IN_EFFECT1 ||
                                           ev[i].channel == EZ_IN_EFFECT2)) {
                /* Effector keys 1/2 (control ids 6/7): the boost toggles
                 * (commands 0x1b/0x1c), stamped on the panel and heard
                 * through the mixer's tone shelves (fx_tone). */
                if (ev[i].channel == EZ_IN_EFFECT1)
                    fx.bass_on = !fx.bass_on;
                else
                    fx.treble_on = !fx.treble_on;
                fx_tone(&fx);
                fx_stamp(&fx, (int)chart.bpm, live_pct,
                         green_number(ez2_readout_bpm(id.mode, (int)chart.bpm, live_pct, ini.measure_scale), 0));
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

                int side = BOTH;   /* whose dial this gesture turns */

                if (ev[i].down && !fx_lane) {
                    /* The effector row is 1P's hardware - there is no second
                     * one on the cabinet (platform.h's channel list), so
                     * these turn both sides'. */
                    if (ev[i].channel == EZ_IN_EFFECT4)      sd =  25;
                    else if (ev[i].channel == EZ_IN_EFFECT3) sd = -25;
                    else if (start_held[0] || (wide_fx && start_held[1])) {
                        side = 0;
                        /* START + keys 4/2 stay digital edges (+/-10); the
                         * turntable dial is read from the analog encoder
                         * after this loop, not as a scratch edge. */
                        if (ev[i].channel == EZ_IN_KEY4)              sd = 10;
                        else if (ev[i].channel == EZ_IN_KEY2)         sd = -10;
                        else if (wide_fx && ev[i].channel == EZ_IN_P2_KEY4) sd = 10;
                        else if (wide_fx && ev[i].channel == EZ_IN_P2_KEY2) sd = -10;
                    }
                    /* AND 2P'S OWN, off 2P's own bank. Checked second so a
                     * 1P gesture is never reattributed; the two banks are
                     * disjoint channels, so nothing can match both. */
                    if (sd == 0 && duo && start_held[1]) {
                        if (ev[i].channel == EZ_IN_P2_KEY4)             sd = 10;
                        else if (ev[i].channel == EZ_IN_P2_KEY2)        sd = -10;
                        if (sd != 0)
                            side = 1;
                    }
                }
                if (sd != 0 && g_cv2_scroll) {
                    /* CV2MIX: the +/-25 pair is speed keys 9/10 and moves
                     * the rungs; the +/-10 and +/-1 arms move only
                     * g_speedPercent, which nothing in CV2 reads. */
                    if (sd == 25 || sd == -25) {
                        dial_turn(&fx, BOTH, sd, duo, &live_pct, &live_pct2);
                        fx_stamp(&fx, (int)chart.bpm, live_pct,
                                 green_number(ez2_readout_bpm(id.mode, (int)chart.bpm, live_pct, ini.measure_scale), 0));
                        fx.frame = 0;
                    }
                    continue;
                }
                if (sd != 0 && side == 1) {
                    dial_turn(&fx, 1, sd, duo, &live_pct, &live_pct2);
                    fx_stamp(&fx, (int)chart.bpm, live_pct2,
                             green_number(ez2_readout_bpm(id.mode, (int)chart.bpm, live_pct2, ini.measure_scale), 1));
                    fx.frame = 0;
                    continue;
                }
                if (sd != 0) {
                    dial_turn(&fx, side, sd, duo, &live_pct, &live_pct2);
                    /* The rate EASES to the new dial - the panels chase it a
                     * tenth of the gap per tick rather than jumping. Nothing
                     * to do here but move the dial; the frame loop's
                     * ez2_scroll_tick does the rest. */
                    fx_stamp(&fx, (int)chart.bpm, live_pct,
                             green_number(ez2_readout_bpm(id.mode, (int)chart.bpm, live_pct, ini.measure_scale), 0));
                    fx.frame = 0;
                    continue;
                }
            }
            if ((start_held[0] || (wide_fx && start_held[1])) &&
                (ev[i].channel == EZ_IN_SCRATCH_UP ||
                 ev[i].channel == EZ_IN_SCRATCH_DOWN ||
                 ev[i].channel == EZ_IN_KEY2 || ev[i].channel == EZ_IN_KEY4))
                continue;   /* held START makes these the dial, not hits */
            if ((start_held[1] || (wide_fx && start_held[0])) &&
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

                /* A BUTTON THE DESCRIPTOR DOES NOT NAME PLAYS NOTHING. The
                 * place it had above is a guess for a run without one: the
                 * last lane is the pedal's there, and in SpaceMix, which has
                 * no pedal lane, it was 2P's turntable. */
                lane = -1;
                if (gl >= 0)
                    lane = gl;
                else if (duo && gk >= 0) {
                    /* AND PLAYER TWO'S HANDS FIND THEIRS IN SLOT 1. The
                     * second slot is the mirrored bank - 5KeyMix's is tracks
                     * 20/14-18/19 against slot 0's 10/3-7/11 - and its lanes
                     * were appended after the first player's, so its index
                     * is offset by however many the first has. */
                    gl = ez2_gds_lane_for_key(&gds, 1, gk);
                    if (gl >= 0)
                        lane = lane_p1 + gl;
                }
            }
            if (lane < 0 || lane >= lane_count)
                continue;
            /* AN ASSISTED LANE DOES NOT HEAR ITS KEYS: m41fb20 goes on to the
             * next key without a word to the player - no sound, no beam. */
            if (lane_auto[lane])
                continue;
            lane_down[lane] = ev[i].down;
            if (!ev[i].down && !auto_play)
                flare[lane] = -1;
            /* NOTHING JUDGES AND NOTHING SOUNDS while the count runs -
             * update2 @0x4249e0 returns before any of it. Hammering the keys
             * over the countdown must not spend the notes waiting behind
             * it. */
            if (counting)
                continue;
            /* A RELEASE CAN CUT THE SOUND. PlayerSlot::handleEvent
             * @0x430970 sends it to the tail grader @0x4268c0: of the record
             * at or before now and the one after, the first that is a hold
             * whose head was hit (f7 >= 2) and whose tail is still open
             * (f8 == 0 - the expiry scan closes it once the clock reaches
             * `start + width - 1`) is graded against that tail, and a 2 -
             * the FAIL band, or no window at all - makes vtable slot 33
             * (0x4100d0) stop the lane's buffer. Let go of a long note early
             * and its sound goes with it; let go on time and it rings out.
             * Not EZ2Catch (no keys) nor ScratchMix (its own judge). */
            if (!ev[i].down && !auto_play && !catch_mode && !scratch_mode &&
                !song_stopped && lane < EZ2_MAX_LANES) {
                double rel = now;
                unsigned int age = ezTimeMs() - ev[i].time_ms;
                int cand[2] = { -1, -1 }, c, h = -1;

                if (age <= 200u)
                    rel = now - (double)age;
                for (j = 0; j < g_note_count; j++) {
                    if (g_notes[j].lane != lane)
                        continue;
                    if (g_notes[j].time_ms <= rel)
                        cand[0] = j;
                    else {
                        cand[1] = j;
                        break;
                    }
                }
                for (c = 0; c < 2 && h < 0; c++) {
                    const PlayNote *q = cand[c] >= 0 ? &g_notes[cand[c]] : 0;

                    if (q && q->hold_ticks && q->head_grade != EZ2_J_NONE &&
                        q->head_grade != EZ2_J_MISS && !q->tail_done &&
                        rel < q->tail_ms)
                        h = cand[c];
                }
                if (h >= 0) {
                    PlayNote *q = &g_notes[h];
                    ez2_judgement tg = ez2_judge((rel - q->tail_ms) /
                                                 q->tick_ms_size, LANE_INI(lane));

                    q->tail_done = 1;            /* the commit's f8 = r */
                    bga_notice(tg);
                    if (ez2_kez_release_cuts(tg)) {
                        int v = ez2_kez_release(&g_kez, lane);

                        if (v != EZ2_KEZ_NONE && g_voice[v])
                            ezSoundStop(g_voice[v]);
                        if (trace_voices())
                            printf("voice: lane %d released %.1f ms before "
                                   "its tail - buffer %d stopped\n", lane,
                                   q->tail_ms - rel, v);
                    }
                }
            }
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
             *   0 || bx[2] > 0) handleEvent(i, 1)` and then `handleEvent(i,
             *   st)` - kind 1 the RELEASE (judgeRelease @0x4268c0, closing
             *   anything open) and kind 2 the PRESS that judges the note
             *   (judgePress @0x426700; PlayerRecord::handleEvent @0x466da0,
             *   the kinds as the decomp names them since 4c1c096).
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

                /* WHOSE HANDS THESE ARE. m45d200 reads the two banks as two
                 * players - 0x0f/0x10 against 0x17/0x18 - so a strum arms
                 * ITS OWN side's latch and sweeps ITS OWN side's frets. The
                 * port swept every lane on the field and kept one latch, so
                 * with two people playing each scratch fired the other's
                 * held keys and opened the other's window. */
                int pl = duo ? (int)lane_player[lane] : 0;

                if (strum) {
                    /* The strum: arm the latch, then play and judge every
                     * fret already down. The turntable's own lane carries no
                     * notes and is not judged here. */
                    int L;
                    /* The PEDAL is not a fret. m45d200's arm excludes codes
                     * 0x11 and 0x19 outright (`code != 0x11 && code != 0x19`)
                     * - they are the effector chord in race mode - and the
                     * shipped charts put nothing on that lane anyway, so
                     * firing it would only sound a note that is not there.
                     * Player two's pedal is their own bank's (0x19). */
                    int pedal = gds_ok
                              ? ez2_gds_lane_for_key(&gds, pl,
                                    gds_key_for_channel(pl ? EZ_IN_P2_PEDAL
                                                           : EZ_IN_PEDAL))
                              : -1;

                    if (pedal >= 0 && pl)
                        pedal += lane_p1;
                    strum_until[pl] = now + STRUM_WINDOW_MS;
                    for (L = 0; L < lane_count && nfire < EZ2_MAX_LANES; L++)
                        if (L != lane && L != pedal && lane_down[L] &&
                            (int)lane_player[L] == pl)
                            fire[nfire++] = L;
                } else if (ev[i].channel == EZ_IN_PEDAL ||
                           ev[i].channel == EZ_IN_P2_PEDAL) {
                    continue;   /* not a fret - see the strum arm above */
                } else if (strum_until[pl] >= 0.0 && now <= strum_until[pl]) {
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
            /* AT THE PRESS'S OWN TIME, like the judge below. reseedLane is
             * handed the same stamp the judge gets - `max(clock - 5, 1)`
             * (KEZPlayer slot 22 @0x40f450) - and the port's equivalent of
             * that stamp is the key's own edge (see the judge's comment);
             * the pick used the frame clock, up to a frame late, and near a
             * midpoint that picks the wrong neighbour (A5). */
            {
                unsigned int ks_age = ezTimeMs() - ev[i].time_ms;

                ks_press = (ks_age <= 200u) ? now - (double)ks_age : now;
            }
            for (fi = 0; fi < nfire; fi++) {
              int lane = fire[fi];
              {
                /* A STOPPED SONG'S KEYS STILL SOUND: handleEvent @0x430970
                 * calls reseedLane whatever the judge says, and it picks by
                 * the clock, which stands. Not ScratchMix's: its ramp turns
                 * the master volume down and leaves it there (@0x45f350's
                 * f754 -= 50), the others' is back within six ticks. */
                int k = keysound_pick(lane, song_stopped ? song_stop_ms : ks_press);

                if (k >= 0 && lane < EZ2_MAX_LANES && !(song_stopped && scratch_mode))
                    note_sound(&g_notes[k], ks_press);
            }
            /* judgePress @0x426700: nothing while the player is not running */
            if (song_stopped)
                continue;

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

                while (first_live < g_note_count && g_notes[first_live].judged)
                    first_live++;
                for (j = first_live; j < g_note_count; j++) {
                    PlayNote *p = &g_notes[j];
                    double dt, win;
                    if (p->judged || p->lane != lane)
                        continue;
                    dt = press - p->time_ms;
                    /* The early exit uses the chart's widest possible window;
                     * candidacy uses this note's own, because a tick is worth
                     * a different number of milliseconds at every BPM. */
                    if (dt < -miss_window_ms) break;        /* sorted by time */
                    win = (double)LANE_INI(lane)->miss_ticks * p->tick_ms_size;
                    if (dt > win || dt < -win) continue;
                    if (dt < 0 ? -dt : dt) {
                        double a = dt < 0 ? -dt : dt;
                        if (a < best_dt) { best_dt = a; best = j; }
                    } else { best_dt = 0; best = j; }
                }
                /* THE WRONG-KEY RULE. A press that hits nothing on its own
                 * track is not free: judgePress @0x426700 hands a grade-0
                 * stray to m4266c0, which walks the OTHER tracks the
                 * descriptor's JudgmentLink groups with this one (5keymix:
                 * all five keys) and answers 1 - grade 2, a FAIL committed
                 * to the lane, combo broken and the .ini's Miss rate taken -
                 * when any of them has a NOTE inside the window
                 * (m4265b0 @0x4265b0: one starting before now + late, or
                 * after now - early; whether it was already hit is not
                 * asked). So mashing every key through a dense chart FAILs
                 * once per wrong press near a note, which the port did not
                 * do: "I can still cheese through Bedlam level 16 by
                 * mashing keys" (the owner, cabinet 2026-09-12). Not for
                 * EZ2Catch (no presses), ScratchMix (PlayerRecord's own
                 * judge) or the auto-assists. */
                if (best < 0 && gds_ok && !auto_play && !catch_mode && !scratch_mode) {
                    /* THE CHART'S TRACK, which is what the groups name -
                     * not track_for_lane, the lane's place in the panel: that
                     * numbering starts at 0 and only overlaps 3..7 by luck,
                     * so keys 1 and 2 were never in a group. And SLOT 0'S
                     * GROUPS FOR BOTH SIDES: here 2P's lanes carry slot 0's
                     * tracks (above, "lane k is lane k"), where the cabinet
                     * gives them slot 1's and slot 1's groups - the same
                     * keys by another number. */
                    int my_track = lanes[lane], g, k, hit = 0;
                    StrayView view = { LANE_INI(lane), duo && lane_player[lane] ? 1 : 0 };
                    const int *grp = 0;
                    int gn = 0;

                    for (g = 0; g < gds.links[0].group_count && !grp; g++)
                        for (k = 0; k < gds.links[0].groups[g].count; k++)
                            if (gds.links[0].groups[g].tracks[k] == my_track) {
                                grp = gds.links[0].groups[g].tracks;
                                gn  = gds.links[0].groups[g].count;
                                break;
                            }
                    /* Every NOTE counts, long-note heads too (J1 - the
                     * port used to skip holds, reading search's filter 1
                     * as "a tap"; it is the record kind NoteConvert gives
                     * every note). ez2_judge_stray is the rule. */
                    if (grp)
                        hit = ez2_judge_stray(stray_note, &view, my_track,
                                              grp, gn, press, miss_window_ms);
                    if (hit) {
                        wrong_keys[view.player]++;
                        ez2_score_apply(duo && lane_player[lane] ? &sc2 : &sc,
                                        EZ2_J_FAIL, LANE_INI(lane));
                        bga_judge(bga, lane, EZ2_J_FAIL);
                        ez2_skin_on_judge(skin_for_lane(lane), EZ2_J_FAIL,
                                          track_for_lane(lane), 0);
                        last_judge = ez2_judgement_name(EZ2_J_FAIL);
                        last_judge_at = now;
                    }
                }
                if (best >= 0) {
                    ez2_judgement v = ez2_judge(
                        (press - g_notes[best].time_ms) / g_notes[best].tick_ms_size,
                        LANE_INI(lane));
                    if (v != EZ2_J_NONE && !catch_mode && !scratch_mode &&
                        !ez2_note_commits(g_notes[best].kind, sc.hold_flags)) {
                        /* Kinds 7..12: the note is taken and nothing else
                         * happens - no score, no readout (@0x42fd90 returns
                         * first; ez2_note_commits). The background still
                         * hears it (the sink calls m45cb20 either way). */
                        g_notes[best].judged = 1;
                        bga_notice(v);
                    } else if (v != EZ2_J_NONE) {
                        /* for the screen oracle: where the presses land */
                        dt_sum += press - g_notes[best].time_ms;
                        dt_n++;
                        trace_hit(&res->trace, duo && lane_player[lane] ? 1 : 0, press - g_notes[best].time_ms, v);
                        g_notes[best].judged = 1;
                        g_notes[best].head_grade = (unsigned char)v;
                        if (g_notes[best].hold_ticks &&
                            g_notes[best].lane < EZ2_MAX_LANES &&
                            (v == EZ2_J_KOOL || v == EZ2_J_COOL)) {
                            flare[g_notes[best].lane] = best;
                            flares++;
                        }
                        if (v != EZ2_J_MISS && g_notes[best].hold_ticks) {
                            /* The head commits like a tap and the hold
                             * starts: instalments then pay while held and
                             * FAIL while released - see ez2/score.h. */
                            ez2_score_hold_press(duo && lane_player[lane] ? &sc2 : &sc, lane, v,
                                                 g_notes[best].hold_ticks + 6,
                                                 g_notes[best].tick,
                                                 g_notes[best].kind,
                                                 chart.ticks_per_measure, LANE_INI(lane));
                        } else {
                            ez2_score_apply(duo && lane_player[lane] ? &sc2 : &sc, v, LANE_INI(lane));
                        }
                        bga_judge(bga, lane, v);
                        bga_notice(v);
                        ez2_skin_on_judge(skin_for_lane(lane), v,
                                          track_for_lane(lane),
                                          press < g_notes[best].time_ms ? 1 : 0);
                        g_scene_timing[duo && lane_player[lane] ? 1 : 0] =
                            press < g_notes[best].time_ms ? 1 : 2;
                        last_judge = ez2_judgement_name(v);
                        last_judge_at = now;
                    }
                }
              }
            }
        }

        /* --- THE START + TURNTABLE SPEED DIAL, analog ---------------------
         *
         * m422f20's dial arm reads the encoder's RUNNING TOTAL (accum[side]
         * past +/-10, effectorinput.cpp @0x41d... ) and steps the 0.01 dial
         * once per crossing, so a spin moves the speed for as long and as
         * fast as it turns. A digital scratch EDGE fires once for a whole
         * spin, which is why holding START and turning the platter moved the
         * speed by a single 0.01 and no more (the owner, cabinet 2026-09-12).
         * Read here from ezAnalogDelta, one player or two; drained every
         * frame so a dial opened mid-song does not jump on the movement the
         * platter banked while it was playing scratch notes. Ten encoder
         * units is the effector's threshold - about 14 degrees of a 256-count
         * wheel. */
        {
            const int DIAL_UNITS = 10;
            int dprim = ezAnalogDelta(EZ_TT_P1);
            int dsec  = ezAnalogDelta(EZ_TT_P2);
            int side;

            /* ...and the catcher's own reading of the same wheel, banked
             * for its next tick. A virtual turntable is the scratch KEYS,
             * which the paddle reads as keys (below). */
            if (catch_mode) {
                if (ezAnalogBound(EZ_TT_P1) && !ezAnalogVirtual(EZ_TT_P1))
                    paddle_dacc += dprim;
                if (ezAnalogBound(EZ_TT_P2) && !ezAnalogVirtual(EZ_TT_P2))
                    paddle_dacc += dsec;
            }

            for (side = 0; side < (duo ? 2 : 1); side++) {
                int d = duo ? (side == 0 ? dprim : dsec) : dprim + dsec;
                int steps = 0;

                if (!(start_held[side] || (wide_fx && start_held[1])) ||
                    auto_play || g_cv2_scroll) { dial_acc[side] = 0; continue; }
                dial_acc[side] += d;
                while (dial_acc[side] >=  DIAL_UNITS) { dial_acc[side] -= DIAL_UNITS; steps++; }
                while (dial_acc[side] <= -DIAL_UNITS) { dial_acc[side] += DIAL_UNITS; steps--; }
                if (!steps)
                    continue;
                dial_turn(&fx, side, steps, duo, &live_pct, &live_pct2);
                {
                    int pct = side ? live_pct2 : live_pct;

                    fx_stamp(&fx, (int)chart.bpm, pct,
                             green_number(ez2_readout_bpm(id.mode, (int)chart.bpm, pct, ini.measure_scale), side));
                    fx.frame = 0;
                }
            }
        }

        /* AN OPERATOR'S COMBO LEAVES THE SONG'S SETTINGS ALONE (platform.h,
         * ezInputCombo): what its first buttons did before the rest came down
         * is taken back, or the card would keep it. */
        {
            int combo = ezInputCombo();

            if (combo == 0) {
                before.pct = live_pct;
                before.pct2 = live_pct2;
                before.bass = fx.bass_on;
                before.treble = fx.treble_on;
                before.index = fx.speed_index;
                before.rung[0] = g_rung[0];
                before.rung[1] = g_rung[1];
                before.set = 1;
            } else if (combo == 2 && before.set &&
                       (live_pct != before.pct || live_pct2 != before.pct2 ||
                        g_rung[0] != before.rung[0] || g_rung[1] != before.rung[1] ||
                        fx.bass_on != before.bass || fx.treble_on != before.treble)) {
                live_pct = before.pct;
                live_pct2 = before.pct2;
                fx.speed_index = before.index;
                g_rung[0] = before.rung[0];
                g_rung[1] = before.rung[1];
                fx.bass_on = before.bass;
                fx.treble_on = before.treble;
                fx_tone(&fx);
                fx_stamp(&fx, (int)chart.bpm, live_pct,
                         green_number(ez2_readout_bpm(id.mode, (int)chart.bpm, live_pct, ini.measure_scale), 0));
                fx.frame = 0;
            }
        }

        /* --- notes that aged out, and auto-play --- */
        while (first_live < g_note_count && g_notes[first_live].judged)
            first_live++;
        for (j = first_live; !song_stopped && j < g_note_count; j++) {
            PlayNote *p = &g_notes[j];
            if (p->judged)
                continue;
            /* THE ASSIST PLAYS ITS NOTES FOR NOTHING. Judge::tick @0x426ab0
             * grades them 5 at their start as it does an autoplayed note,
             * but the commit @0x42fd90 then sounds the lane and drops the
             * grade to 0: no score, no combo, no gauge and no miss, and a
             * long note's instalments are never paid. They still count in
             * the chart's total, so the rate is what the hands earned. */
            if (any_auto && p->lane < EZ2_MAX_LANES && lane_auto[p->lane]) {
                if (now < p->time_ms)
                    break;                       /* sorted */
                p->judged = 1;
                p->tail_done = 1;
                p->head_grade = EZ2_J_KOOL;
                bga_notice(EZ2_J_KOOL);
                if (!ez2_note_commits(p->kind, sc.hold_flags))
                    continue;                    /* 7..12: not even a sound */
                auto_notes++;
                if (p->hold_ticks) {
                    flare[p->lane] = j;
                    flares++;
                }
                note_sound(p, now);
                ez2_skin_on_assist(skin_for_lane(p->lane), track_for_lane(p->lane));
                continue;
            }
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
                    /* AND A CLOSED LANE IS NOT A MISS YET. Judge::tick
                     * @0x426ab0 drops an unhit note only at `start +
                     * windows[1][2] + 1` - the chart's raw Miss window
                     * (0x426b82..0x426bab) - so a paddle that reaches the
                     * lane inside it still catches the fruit, at grade 5.
                     * The port dropped it the instant it reached the line. */
                    if (now - p->time_ms <
                        (double)(LANE_INI(p->lane)->miss_ticks + 1) * p->tick_ms_size)
                        continue;
                    p->judged = 1;
                    p->fell = 1;
                    ez2_score_apply(duo && lane_player[p->lane] ? &sc2 : &sc,
                                    EZ2_JUDGE_UNHIT, LANE_INI(p->lane));
                    bga_judge(bga, p->lane, EZ2_JUDGE_UNHIT);
                    bga_notice(EZ2_JUDGE_UNHIT);
                    ez2_skin_on_judge(skin_for_lane(p->lane), EZ2_JUDGE_UNHIT,
                                      track_for_lane(p->lane), -1);
                    last_judge = "MISS";
                    last_judge_at = now;
                    continue;
                }
                p->judged = 1;
                /* graded KOOL like every autoplayed or caught note below -
                 * the scene's bursts read it (scene_judged_send); a release
                 * never grades a tail here (it is a human's only) */
                p->head_grade = EZ2_J_KOOL;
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
                    note_sound(p, now);
                }
                /* Kinds 7..12 commit nothing in the keys modes, autoplay
                 * included - it presses through the same judge. */
                bga_notice(EZ2_J_KOOL);
                if (!catch_mode && !scratch_mode &&
                    !ez2_note_commits(p->kind, sc.hold_flags))
                    continue;
                /* A CAUGHT LONG FRUIT IS ONE NOTE, SCORED AT ITS END. With
                 * g_catchJudging 0, CatchPlayer::m473c60 @0x473c60 meets a
                 * caught head (width > 6) by reseeding the lane's sound and
                 * returning - no commit, no combo. Judge::tick @0x426ab0
                 * then closes the tail itself at `start + width - 1`,
                 * whatever the paddle does, and the release arm commits ONE
                 * grade 5 there. No instalments: the keys hold machine this
                 * used to start was fed `lane_down`, which nothing holds in
                 * this mode, so every caught hold paid FAILs. */
                if (catch_mode && p->hold_ticks && p->lane < EZ2_MAX_LANES) {
                    catch_tail_close(catch_pend, p->lane, &sc, &ini, bga);
                    catch_pend[p->lane] = j;
                    ez2_skin_set_long_held(skin_for_lane(p->lane),
                                           track_for_lane(p->lane), 1);
                    if (auto_play)
                        note_sound(p, now);
                    continue;
                }
                if (p->hold_ticks && p->lane < EZ2_MAX_LANES) {
                    flare[p->lane] = j;
                    flares++;
                }
                if (p->hold_ticks)
                    ez2_score_hold_press(duo && lane_player[p->lane] ? &sc2 : &sc, p->lane, EZ2_J_KOOL,
                                         p->hold_ticks + 6, p->tick, p->kind,
                                         chart.ticks_per_measure, LANE_INI(p->lane));
                else
                    ez2_score_apply(duo && lane_player[p->lane] ? &sc2 : &sc, EZ2_J_KOOL, LANE_INI(p->lane));
                bga_judge(bga, p->lane, EZ2_J_KOOL);
                ez2_skin_on_judge(skin_for_lane(p->lane), EZ2_J_KOOL,
                                  track_for_lane(p->lane), -1);
                last_judge = "KOOL";
                last_judge_at = now;
            } else if (now - p->time_ms > (double)LANE_INI(p->lane)->miss_ticks * p->tick_ms_size) {
                p->judged = 1;
                /* The expiry scan @0x426ab0 goes through the same commit,
                 * so an unhit kind 7..12 note is not even a MISS - but the
                 * background's swap hears it. */
                bga_notice(EZ2_JUDGE_UNHIT);
                if (!catch_mode && !scratch_mode &&
                    !ez2_note_commits(p->kind, sc.hold_flags))
                    continue;
                bga_judge(bga, p->lane, EZ2_JUDGE_UNHIT);
                if (p->hold_ticks) {
                    /* An unhit hold starts its hold at MISS (the game's
                     * expiry scan goes through the press commit): the
                     * remaining instalments tick out as MISSes while the
                     * key stays up, and holding it late recovers GOOD. */
                    ez2_score_hold_press(duo && lane_player[p->lane] ? &sc2 : &sc, p->lane, EZ2_JUDGE_UNHIT,
                                         p->hold_ticks + 6, p->tick, p->kind,
                                         chart.ticks_per_measure, LANE_INI(p->lane));
                    ez2_score_hold_set_held(duo && lane_player[p->lane] ? &sc2 : &sc, p->lane, lane_down[p->lane]);
                } else {
                    ez2_score_apply(duo && lane_player[p->lane] ? &sc2 : &sc, EZ2_JUDGE_UNHIT, LANE_INI(p->lane));
                }
                ez2_skin_on_judge(skin_for_lane(p->lane), EZ2_JUDGE_UNHIT,
                                  track_for_lane(p->lane), -1);
                last_judge = "MISS";
                last_judge_at = now;
            } else if (any_auto && now >= p->time_ms) {
                continue;     /* still the player's to hit; the assist's next */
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
            if (auto_play && p->lane < EZ2_MAX_LANES)
                note_sound(p, now);
            if (o->demo && p->lane < EZ2_MAX_LANES)
                demo_up[p->lane] = demo_release(j);
        }

        /* THE DEMO PRESSES ITS BUTTONS: the key lights on the field and its lamp
         * on the panel together, so who walks by sees which one plays which. */
        for (i = 0; o->demo && gds_ok && i < lane_count && i < EZ2_MAX_LANES; i++) {
            int slot = duo && i >= lane_p1, at = slot ? i - lane_p1 : i;

            lane_down[i] = now < demo_up[i];
            if (at < gds.slots[slot].count)
                ez2_lights_auto(gds.slots[slot].lanes[at].key, lane_down[i]);
        }

        /* The flare goes out at the tail, held or not (the expiry scan). */
        for (i = 0; !catch_mode && i < lane_count && i < EZ2_MAX_LANES; i++) {
            if (flare[i] >= 0 && now >= g_notes[flare[i]].tail_ms)
                flare[i] = -1;
            ez2_skin_set_long_held(skin_for_lane(i), track_for_lane(i),
                                   flare[i] >= 0);
            if (flare[i] >= 0 && now > flare_at)
                flare_ms += now - flare_at;
        }
        flare_at = now;

        /* The key state feeds the hold machine: a held lane pumps its
         * instalments at the head's grade, a released one ticks the rest
         * out as FAILs. AUTOPLAY never lets go, so it keeps every one - which
         * is what makes its max combo the chart's full total and lets
         * AUTOPLAY PERFECT stay a real check. The clock is the song's own,
         * in chart ticks, as the game runs it. */
        if (!auto_play && !catch_mode)
            for (i = 0; i < lane_count; i++)
                ez2_score_hold_set_held(duo && lane_player[i] ? &sc2 : &sc, i, lane_down[i]);
        /* EZ2CATCH's held fruit close on their own clock (above). */
        if (catch_mode && !song_stopped)
            for (i = 0; i < lane_count && i < EZ2_MAX_LANES; i++)
                if (catch_pend[i] >= 0 &&
                    (now >= g_notes[catch_pend[i]].tail_ms || now > end_ms)) {
                    catch_tail_close(catch_pend, i, &sc, &ini, bga);
                    last_judge = "KOOL";
                    last_judge_at = now;
                }

        /* THE PADDLE. m46d360 @0x46d360, once per 60 Hz tick, per side:
         *
         *   v = delta[side]        the encoder's movement THIS TICK
         *   v *= 0.8 / 1.2 / 1.5   while keys 0xa / 0xc / 0xe are HELD
         *                          (B1 / B3 / B5 - all those keys do here)
         *   getState(0x0f) down:   v = (5 > v)  ? v*v*6  : v*30   (right)
         *   getState(0x10) down:   v = (v > -5) ? v*v*-6 : v*30   (left)
         *   x = paddle + v (- v under TURN), clamped to
         *       [0, (lanes-1)*width - half]
         *
         * 0x0f is tested first and is the POSITIVE direction - the scratch
         * UP channel, raised by a positive delta (platform/common/ezpad.c).
         * The decomp's C has the two arms the other way round; the bytes at
         * 0x46d42e..0x46d698 do not (REQUESTS.md S1). So 1 count a tick is
         * 6 px, 2 is 24, 4 is 96, 5 and up 30 a count, and a wheel that
         * stops stops the catcher.
         *
         * ONE STEP PER TICK, NOT PER PASS. The loop runs unpaced (hundreds
         * of passes a second under the late present), and the step used to
         * run on every one of them - 2.4x too fast at 144 Hz, ~14x on the
         * cabinet.
         *
         * A KEYBOARD has one bit, so a held key is a steady delta - a feel
         * constant, not a reading (NEEDS-OWNER item D.2): sqrt(0.5) through
         * the same curve, 3 px a tick, which the owner played and kept
         * (2026-09-03). A bound analog turntable is read as the cabinet's
         * was.
         *
         * NOT DURING READY: update2 returns before m46d360 until the
         * BattleMode is ready (@0x46e586). */
        if (catch_mode && lane_count > 0) {
            float width = (float)ez2_skin_lane_width(g_skin, lane_count);
            int ptick = (int)(now * 60.0 / 1000.0);
            int nt = paddle_tick < 0 ? 0 : ptick - paddle_tick;
            int analog = (ezAnalogBound(EZ_TT_P1) && !ezAnalogVirtual(EZ_TT_P1)) ||
                         (ezAnalogBound(EZ_TT_P2) && !ezAnalogVirtual(EZ_TT_P2));
            int li, t;

            paddle_tick = ptick;
            if (nt < 0) nt = 0;
            if (nt > 60) nt = 60;
            if (counting) {
                nt = 0;
                paddle_dacc = 0;
            }
            for (t = 0; t < nt; t++) {
                float v = 0.0f, hi;
                /* the movement banked since the last tick, spread over the
                 * ticks this pass covers */
                int d = paddle_dacc / (nt - t);

                paddle_dacc -= d;
                if (analog) {
                    v = (float)d;
                } else if (ezInputDown(EZ_IN_SCRATCH_UP) ||
                           ezInputDown(EZ_IN_P2_SCRATCH_UP)) {
                    v = 0.70710678f;
                } else if (ezInputDown(EZ_IN_SCRATCH_DOWN) ||
                           ezInputDown(EZ_IN_P2_SCRATCH_DOWN)) {
                    v = -0.70710678f;
                }
                if (v != 0.0f) {
                    if (ezInputDown(EZ_IN_KEY1) || ezInputDown(EZ_IN_P2_KEY1)) v *= 0.8f;
                    if (ezInputDown(EZ_IN_KEY3) || ezInputDown(EZ_IN_P2_KEY3)) v *= 1.2f;
                    if (ezInputDown(EZ_IN_KEY5) || ezInputDown(EZ_IN_P2_KEY5)) v *= 1.5f;
                    if (v > 0.0f)
                        v = (5.0f > v) ? v * v * 6.0f : v * 30.0f;
                    else
                        v = (v > -5.0f) ? v * v * -6.0f : v * 30.0f;
                }
                hi = (float)(lane_count - 1) * width - paddle_half;
                /* TURN is g_1b2e894: `if (g_1b2e894 > 0) x = f18 - v;
                 * else x = f18 + v`. */
                if (catch_turn)
                    v = -v;
                paddle_x += v;
                if (paddle_x > hi) paddle_x = hi;
                else if (0.0f > paddle_x) paddle_x = 0.0f;
            }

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
                ez2_skin_on_judge(skin_for_lane(i),
                                  ez2_score_judgement_of(ls->holds[i].grade),
                                  track_for_lane(i), -1);
            hold_owed[i] = ls->holds[i].active ? owed : 0;
        }
        {
            long paid = sc.hold_paid;
            long paid2 = sc2.hold_paid;
            if (!song_stopped)          /* the holds pay by the song's clock */
                ez2_score_hold_advance(&sc, ez2_tempo_tick_at_ms(&g_tempo,
                                                              now - LEAD_IN_MS,
                                                              chart.ticks_per_measure),
                                   &ini);
            if (duo)
                ez2_score_hold_advance(&sc2, ez2_tempo_tick_at_ms(&g_tempo,
                                                              now - LEAD_IN_MS,
                                                              chart.ticks_per_measure),
                                   &ini2);
            if (!counting && !walk_ended)
                trace_gauge(&res->trace, (now - LEAD_IN_MS) / (end_ms > LEAD_IN_MS ? end_ms - LEAD_IN_MS : 1.0), &sc, duo ? &sc2 : 0);
            /* The pump draws a judgement per instalment; so does the HUD -
             * AND EACH FIELD DRAWS ITS OWN. Two players is two panels with
             * a judgement plate and a combo readout each, so a plate raised
             * on the shared skin pointer put player two's hold, and player
             * two's combo, on player one's field. */
            if (sc.hold_paid != paid) {
                last_judge = ez2_judgement_name(sc.last_hold_grade);
                last_judge_at = now;
                ez2_skin_on_judge(g_skin_p[0], sc.last_hold_grade, -1, -1);
            }
            if (duo && sc2.hold_paid != paid2)
                ez2_skin_on_judge(g_skin_p[1], sc2.last_hold_grade, -1, -1);
            /* The combo clip restarts on every change. */
            {
                static long shown_combo = -1;
                static long shown_combo2 = -1;
                if (sc.combo != shown_combo) {
                    ez2_skin_on_combo(g_skin_p[0], sc.combo);
                    shown_combo = sc.combo;
                }
                if (duo && sc2.combo != shown_combo2) {
                    ez2_skin_on_combo(g_skin_p[1], sc2.combo);
                    shown_combo2 = sc2.combo;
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
        /* NO LEAD IN FAITHFUL MODE: the original draws the chart at the
         * clock it reads, not at the time the picture will be shown, and
         * the port's half-frame prediction put every note and beam 3-5 px
         * ahead of the original's at the same recorded time (tools/oracle,
         * 2026-09-08). The lead is the port's own latency trim. */
        /* NO FRAME THIS PASS: the input, the judgement and the sound above
         * are done; the picture and its 60 Hz bookkeeping below wait for the
         * pass that draws, whose `dticks` takes every tick since. */
        if (!draw_pass)
            goto pass_end;
        g_ready_counting = counting;
        /* THE PICTURE RUNS ON A SMOOTH CLOCK. `now` is the sound card's
         * position, which moves in buffer-sized steps; read between them it
         * gave the frames of a 144 Hz run steps of 2.9 to 11.6 ms for an
         * even 6.9 (EZ2_TRACE_FRAMES' `clock:` line), so the notes jerked
         * at a perfect frame rate - the cabinet's "choppy, though not by
         * much" (2026-10-04). The picture takes the wall clock instead and
         * follows the song's distance from it slowly (a second or so); a
         * jump of more than 30 ms - the start, a stalled device - is taken
         * at once. Judgement and sound keep `now`. */
        if (fast || counting || ez2_faithful()) {
            disp = now;
            disp_locked = 0;
        } else {
            double wall = ezTimeMsF(), ofs = now - wall;

            if (!disp_locked || ofs - disp_ofs > 30.0 || disp_ofs - ofs > 30.0) {
                disp_ofs = ofs;
                disp_locked = 1;
            } else
                disp_ofs += (ofs - disp_ofs) * 0.02;
            disp = wall + disp_ofs + ezPresentEtaMs();
        }
        {
            /* THE READERS' SPEED KEYS: each its own player's dial. */
            const int pct[EZ2_PLAYERS] = { live_pct, live_pct2 };
            int by[EZ2_PLAYERS], green[EZ2_PLAYERS], p;

            for (p = 0; p < EZ2_PLAYERS; p++) {
                const ez2_covers *c = cards_cover(duo ? p : 0), *was = &g_cover_said[p];

                green[p] = ez2_cover_number(c, ez2_readout_bpm(id.mode, (int)chart.bpm, pct[p],
                                                               ini.measure_scale));
                if ((duo || !p) && (c->cover.on != was->cover.on || c->cover.at != was->cover.at ||
                                    c->lift.on != was->lift.on || c->lift.at != was->lift.at)) {
                    /* moved on the reader: the panel comes up with the number */
                    g_cover_said[p] = *c;
                    fx_stamp(&fx, (int)chart.bpm, pct[p], green[p]);
                    fx.frame = 0;
                }
            }
            if (!o->demo && cards_play_tick(id.stem[0] ? id.stem : id.song, pct, green, duo, g_cv2_scroll, by))
                for (p = 0; p < EZ2_PLAYERS; p++) {
                    int to;

                    if (!by[p])
                        continue;
                    if (g_cv2_scroll)       /* its presses, a rung each */
                        for (to = by[p] < 0 ? -by[p] : by[p]; to > 1; to--)
                            dial_turn(&fx, p, by[p], duo, &live_pct, &live_pct2);
                    dial_turn(&fx, p, by[p], duo, &live_pct, &live_pct2);
                    to = p ? live_pct2 : live_pct;
                    fx_stamp(&fx, (int)chart.bpm, to,
                             green_number(ez2_readout_bpm(id.mode, (int)chart.bpm, to, ini.measure_scale), p));
                    fx.frame = 0;
                }
        }
        if (!o->demo && !auto_play) {
            static ez2_chart_id two;        /* 2P's own chart, when it is another one */
            const PhoneSide by[EZ2_PLAYERS] = { { &sc, duo ? total_notes - total_p2 : total_notes, (int)id.tier, ini.level, 0, 0, 0 },
                                                { &sc2, total_p2, (int)(own_chart ? two.tier : id.tier), ini2.level, 0, 0, 0 } };

            if (own_chart && !phones_said)
                ez2_chart_id_parse(o->p2_chart_path, &two);
            phones_said = 1;
            phones_play(id.mode_name, id.stem[0] ? id.stem : id.song,
                        (now - LEAD_IN_MS) / (end_ms > LEAD_IN_MS ? end_ms - LEAD_IN_MS : 1.0), by, duo);
        }
        ezTraceClock(counting ? -1.0 : disp);   /* EZ2_TRACE_FRAMES: its steps */

        {
            static double fx3_at = -1.0, fx4_at = -1.0;
            /* The same rule and the same reason as the edge arm above: the
             * descriptor the lanes came from, not the session's mode. */
            ez2_mode em = ez2_mode_from_name(gds_mode);
            int start_any = start_held[0] || (duo && start_held[1]);
            int blocked = (em == EZ2_MODE_SPACE || em == EZ2_MODE_14RADIO) ||
                          g_cv2_kind == 5 ||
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

                        for (t = 0; t < dticks; t++) {
                            dial_turn(&fx, BOTH, c ? 25 : -25, duo, &live_pct, &live_pct2);
                        }
                        fx_stamp(&fx, (int)chart.bpm, live_pct,
                                 green_number(ez2_readout_bpm(id.mode, (int)chart.bpm, live_pct, ini.measure_scale), 0));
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
        /* the scroll's ease is the picture's: `now` is read at an uneven
         * point of the frame, so its ticks come 0, 2, 1 where the screen
         * moved one refresh each time. Same clock as `now` when faithful. */
        ease_ticks = (int)(disp * 60.0 / 1000.0) - ease_prev;
        ease_prev += ease_ticks;
        /* AND THROUGH THE READY COUNT IT IS THE STAGE'S: the song's stands at
         * zero there, so a speed set during READY moved the number and not the
         * notes, and all of it came at the song's first beat - the notes stood
         * still, or went backwards (the owner's cabinet, 2026-12-26). */
        if (counting && !ez2_faithful())
            ease_ticks = entry_tick - ease_entry;
        ease_entry = entry_tick;
        if (ease_ticks < 0)
            ease_ticks = 0;
        if (ease_ticks > 60)
            ease_ticks = 60;

        /* THE GAUGE OVER, before the end-of-song gate: a stage that dies
         * does not reach its last note.
         *
         * WHETHER A DEAD GAUGE ENDS THE STAGE is m420570 @0x420570's
         * decision (../../src/ez2djfinish.cpp) around Panel::m429170's raise,
         * arm by arm: under CV2 always; in a TWO-UP game never - update2
         * @0x4249e0 gates the ramp and the leave on `countListA() != 2`
         * (0x424f9b, 0x425049), and m429170 returns early with two players;
         * in the FIRST element of the credit (`g_elemCount == 0`) not at all
         * - the stage plays to its last note, the sink's g_1b2ea34 marks the
         * first-stage death and the session goes on to the mode intro and
         * the next select with no result (ez2/session.c); otherwise once the
         * dead panel has seen fifty combo breaks IN A ROW
         * (ez2_score_gauge_over; RubyMix's run only starts at the death).
         * Measured against the running original (tools/oracle, silent3,
         * 2026-09-08): stage 1 played all 8178 frames on a gauge dead at its
         * 21st miss; a silent stage 2 breaks on every note, so there the run
         * and the old stage-age reading could not be told apart.
         *
         * PAST THE FIRST STAGE THE DEATH IS THE END, AT ONCE. The fifty-break
         * run let a player whose gauge was empty play on as long as they
         * landed a note every fifty, and the cabinet's original does not:
         * "there should be an instant fail on song 2 and 3 of a credit" (the
         * owner, 2026-10-02, the second time of asking - NEEDS-OWNER N). So
         * from stage 2 the ramp - the fail animation and gaugeover.wav -
         * starts the moment the gauge reaches zero, and the session ends the
         * credit after it (main.c, game_over_round). Stage 1 is unchanged. */
        if (dead_ramp < 0 && !duo && sc.failed) {
            if (id.mode == EZ2_MODE_CV2)
                dead_ramp = 0;
            else if (o->round >= 1)
                dead_ramp = 0;
            else if (id.mode != EZ2_MODE_RUBY)
                ;                                 /* the first stage plays on */
            else if (ez2_score_gauge_over(&sc))
                dead_ramp = 0;
        }
        if (dead_ramp == 0 && dticks > 0 && snd_gaugeover) {
            ezSoundStop(snd_gaugeover);
            ezSoundPlay(snd_gaugeover, 0);
        }
        /* THE RAMP STOPS THE SONG ON ITS FIRST TICK, in every mode: update2
         * (@0x4249e0 the keys', gfupdate2's ScratchMix, @0x46e550 EZ2Catch)
         * calls the notify's slot 11 and slot 10 on every ramp tick, and the
         * notify is the KEZPlayer (ez2djload.cpp, gfload.cpp, catchload.cpp):
         * slot 10 is m410230, the teardown that stops both players and every
         * entry, slot 11 the master volume. So the music and the keysounds
         * stop with the sting, nothing more is judged (Judge asks whether
         * the player runs), and the notes stand where they were: the panel
         * draws them by the same clock (Panel::update @0x42d5c0). */
        if (dead_ramp == 0 && dticks > 0 && !song_stopped) {
            int q;

            if (trace_voices())
                printf("voice: the stage failed at %.1f s, the song stops\n", now / 1000.0);
            song_stop_ms = now;
            song_stopped = 1;
            for (q = 0; q < (int)(sizeof g_voice / sizeof g_voice[0]); q++)
                if (g_voice[q])
                    ezSoundStop(g_voice[q]);
            for (q = 0; q < lane_count && q < EZ2_MAX_LANES; q++)
                ez2_skin_set_long_held(skin_for_lane(q), track_for_lane(q), 0);
            for (q = 0; q < EZ2_MAX_LANES; q++)
                flare[q] = -1;
        }
        if (dead_ramp >= 0) {
            dead_ramp += dticks;
            gaugeover_frame += dticks;
        }
        if (dead_ramp > 120) {
            stage_failed = 1;
            /* AND IT LEAVES THROUGH THE FADE: at g_1b2e898 >= 0x78, m46c240
             * starts the 26-tick ScrFader(2, 10) and the exit follows from
             * its sink (tinyleaves.cpp:188), as the song's own end does. */
            if (catch_mode) {
                end_ramp += dticks;
                if (end_ramp >= transition_frames(1, 26) + transition_hold_frames())
                    running = 0;
            } else {
                running = 0;
            }
        }

        /* THE WALK'S END SILENCES THE ENTRIES. drainQueue @0x40fd70 calls
         * m40fd20 @0x40fd20 in the step that applies the last record: slot
         * 5 - stop - on every entry's current buffer, the backing track's
         * among them (C4). A sound the last record itself started is cut
         * in the same step; a buffer an entry already let go of rings on.
         * The port let every voice ring through the fade. */
        if (!walk_ended && !song_stopped && now >= end_ms) {
            int vs[2 * EZ2_EZI_SLOTS], nv, q;

            walk_ended = 1;
            nv = ez2_kez_walk_end(&g_kez, vs, (int)(sizeof vs / sizeof vs[0]));
            if (trace_voices())
                printf("voice: walk end at %.1f s stops %d entry buffer(s)\n",
                       now / 1000.0, nv);
            for (q = 0; q < nv; q++)
                if (vs[q] >= 0 && vs[q] < (int)(sizeof g_voice / sizeof g_voice[0]) &&
                    g_voice[vs[q]])
                    ezSoundStop(g_voice[vs[q]]);
        }
        if (now > end_ms && !song_stopped) {    /* a failed one leaves by its ramp */
            /* m424830 @0x424830 -> ScrFader::m450420(2, 10): the frame
             * fades ten a tick from 0x100, 26 ticks, then the hand-over. */
            end_ramp += dticks;
            /* a theme's way between screens: its pace, and the gap's hold */
            if (end_ramp >= transition_frames(1, 26) + transition_hold_frames())
                running = 0;
        }
        /* The scene, on the same clock: the chart's beat under the needle
         * drives its loop, so it turns on the beat of THIS song. */
        scene_drew = 0;
        field_sent = 0;
        if (scene) {
            EzsClock ck;
            double tk = ez2_tempo_tick_at_ms_f(&g_tempo, disp - LEAD_IN_MS, g_tpm);
            int cw = SCREEN_W, ch = SCREEN_H;

            double wall = ezTimeMsF();

            /* The chart's clock stands still through the ready count, so
             * until it runs the scene runs on its own (song_ms < 0); the
             * library joins the chart's beat when it starts. */
            ck.song_ms = counting ? -1.0 : disp - LEAD_IN_MS;
            ck.beat = tk / (double)chart_beat();
            ck.bpm = ez2_tempo_bpm_at(&g_tempo, tk > 0 ? (unsigned)tk : 0u);
            ck.dt_ms = scene_last < 0 ? 0.0f : (float)(wall - scene_last);
            scene_last = wall;
            /* Each player's own score, against its own share of the notes
             * (the result screen's t1 / t2). */
            scene_feed(scene, &scene_st, &sc, duo ? total_notes - total_p2 : total_notes,
                       lane_down, lane_count, 0,
                       disp - LEAD_IN_MS, end_ms - LEAD_IN_MS, stage_failed);
            if (duo)
                scene_feed(scene, &scene_st2, &sc2, total_p2, lane_down, lane_count, 1,
                           disp - LEAD_IN_MS, end_ms - LEAD_IN_MS, stage_failed);
            scene_judged_send(scene);
            /* the press beams (a skinned stage ticks the classic skins
             * itself: nothing draws their field) */
            scene_beams(scene, lane_count, disp, lane_down, duo ? 2 : 1, skin_play);
            /* A4: what else the stage shows - the ready count, the stage's
             * state, the speed and the options in force */
            ez2_scene_signal(scene, EZS_SIG_READY, counting ? 1.0f : 0.0f);
            ez2_scene_signal(scene, EZS_SIG_PHASE_PROGRESS,
                             counting && ready_total > 0
                                 ? (float)ready_frame / (float)ready_total : 0.0f);
            ez2_scene_signal(scene, EZS_SIG_STAGE_STATE,
                             stage_failed ? 2.0f : now > end_ms ? 1.0f : 0.0f);
            ez2_scene_signal(scene, EZS_SIG_SPEED, (float)live_pct);
            /* the effector panel, which a skin draws itself: up while its
             * chart runs (the stage's start, each action replays it) or
             * START holds it */
            {
                /* how far up the panel is, 0..1, for a skin to fade it by:
                 * it rises over twelve ticks while the panel's chart runs
                 * (an action restarts the chart - the panel stays up) or
                 * START holds it, and sinks over twenty, ending with the
                 * chart's own tail */
                int n = fx.main ? ez2_bga_clip_frames(fx.main) : 0;
                int up = start_held[0] || (wide_fx && start_held[1]) || (n > 0 && fx.frame < n - 20);
                int dt = entry_tick - fx_up_tick;

                if (dt < 0 || dt > 30)
                    dt = 1;
                fx_up_tick = entry_tick;
                fx_up += up ? (float)dt / 12.0f : -(float)dt / 20.0f;
                if (fx_up < 0.0f) fx_up = 0.0f;
                if (fx_up > 1.0f) fx_up = 1.0f;
                ez2_scene_signal(scene, EZS_SIG_EFFECTOR, fx_up);
            }
            ez2_scene_signal(scene, EZS_SIG_EFFECTOR_HELD,
                             start_held[0] || (wide_fx && start_held[1]) ? 1.0f : 0.0f);
            ez2_scene_signal(scene, EZS_SIG_BASS_BOOST, fx.bass_on ? 1.0f : 0.0f);
            ez2_scene_signal(scene, EZS_SIG_TREBLE_BOOST, fx.treble_on ? 1.0f : 0.0f);
            ez2_scene_signal(scene, EZS_SIG_NOTE_ORDER, (float)po[0].order);
            ez2_scene_signal(scene, EZS_SIG_NOTE_SKIN, (float)po[0].note_style);
            ez2_scene_signal(scene, EZS_SIG_NOTE_STYLE, (float)po[0].note_style);
            ez2_scene_signal(scene, EZS_SIG_P2 + EZS_SIG_NOTE_STYLE, (float)po[1].note_style);
            ez2_scene_signal(scene, EZS_SIG_FADER, (float)po[0].fader);
            ez2_scene_signal(scene, EZS_SIG_PANEL, (float)po[0].panel);
            ez2_scene_signal(scene, EZS_SIG_MODE, (float)id.mode);
            ez2_scene_signal(scene, EZS_SIG_SEATED, 1.0f);
            ez2_scene_signal(scene, EZS_SIG_P2 + EZS_SIG_SEATED, duo ? 1.0f : 0.0f);
            /* the credit plate the stage shows too */
            ez2_scene_signal(scene, EZS_SIG_CREDIT_SHOWN, 1.0f);
            scene_credit_feed(scene, &scene_coins);
            {
                /* THE DECK (the input loop's arms): keys, turntable and
                 * pedal play; the effector boosts and sets the speed, or is
                 * lanes in the 7- and 14-key families; START only modifies */
                ez2_mode em = ez2_mode_from_name(gds_mode);
                int is37 = em == EZ2_MODE_7STREET || em == EZ2_MODE_RADIO;
                int is59 = em == EZ2_MODE_SPACE || em == EZ2_MODE_14RADIO;
                DeckHints dh;
                int side, k;

                deck_hints_clear(&dh);
                for (side = 0; side < (duo || wide_fx ? 2 : 1); side++) {
                    deck_hints_keys(&dh, side, DECK_KEY1, DECK_KEY1 + 4, EZS_ACT_PLAY);
                    dh.side[side][DECK_TT] = dh.side[side][DECK_PEDAL] = EZS_ACT_PLAY;
                }
                if (is59) {
                    for (k = 0; k < 4; k++)
                        dh.fx[k] = EZS_ACT_PLAY;
                    dh.side[0][DECK_PEDAL] = EZS_ACT_SPEED_DOWN;
                    dh.side[1][DECK_PEDAL] = EZS_ACT_SPEED_UP;
                } else if (is37) {
                    dh.fx[0] = dh.fx[1] = EZS_ACT_PLAY;
                    if (duo)
                        dh.fx[2] = dh.fx[3] = EZS_ACT_PLAY;
                } else {
                    dh.fx[0] = dh.fx[1] = EZS_ACT_EFFECT;
                    dh.fx[2] = EZS_ACT_SPEED_DOWN;
                    dh.fx[3] = EZS_ACT_SPEED_UP;
                }
                scene_deck_feed(scene, &dh);
            }
            /* the BGA as a picture, when the skin shows it: drawn by the
             * port's own BGA engine into a texture the size of the canvas */
            if (skin_play && bga && ez2_scene_wants_image(scene, "bga")) {
                int bw = SCREEN_W, bh = SCREEN_H;
                double at = (disp - LEAD_IN_MS) / 1000.0;

                if (!bga_target)
                    bga_target = ezCanvasTargetNew();
                bga_flush(bga, at);
                ezGetCanvas(&bw, &bh);
                if (bga_target && ezCanvasTargetBegin(bga_target, bw, bh)) {
                    bga_draw_layout(bga, at);
                    ezCanvasTargetEnd();
                    ez2_scene_image_gl(scene, "bga", ezCanvasTargetGL(bga_target), bw, bh);
                }
            }
            /* The field, at the tick the 2D field is about to use. */
            field_sent = (scene_field_mode || scene_rec) && g_skin_p[0] &&
                         scene_field_send(scene, tk, lane_count, lane_down);
            ezGetCanvas(&cw, &ch);
            ezPushAnchor(EZ_ANCHOR_CANVAS);
            scene_drew = ez2_scene_draw(scene, &ck, 0.0f, 0.0f, (float)cw, (float)ch);
            ezPopAnchor();
        }
        /* the background as a video file too, when asked (--bga-out) */
        bga_out_frame(bga, (disp - LEAD_IN_MS) / 1000.0);
        /* Behind everything, and on the chart's clock rather than the frame
         * loop's: the scene is authored against the song. */
        g_scene_field = scene_drew && field_sent && scene_field_mode;
        /* EZ2CATCH's BACKGROUND IS BLACK UNTIL THE SONG STARTS: its update
         * @0x46b570 clears and draws nothing while f18 is down, and only the
         * start hook (CatchTimed::m46b760, from the director's start once
         * the READY battle mode is done) raises it - where the port showed
         * the clip's first frame behind READY. */
        if (bga && !(scene_drew && scene_replaces) && !(skin_play && scene_drew) &&
            !(catch_mode && counting)) {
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

            /* one advance per frame, from everything judged since the last */
            bga_flush(bga, at);
            bga_draw_layout(bga, at);
        }
        {
            /* The cursor, FRACTIONAL - a whole-tick cursor steps the field
             * 1.6px at a time. Then the chart's own multiplier catches up to
             * it and the live rate eases a tenth of the way, which is what
             * chaseKeysScrollRate does per panel tick. */
            if (!song_stopped)
                now_tick = ez2_tempo_tick_at_ms_f(&g_tempo, disp - LEAD_IN_MS,
                                                  g_tpm);
            /* update2 @0x4249e0: output 4 on for two thirds of every beat
             * (`f34c` = the beat the sink's tempo query returns - 48 on a
             * shipped chart, the chart's own on a converted one). */
            if (!counting) {
                int b = chart_beat();
                int ph = ((int)now_tick % b + b) % b;

                /* EZ2CATCH's update2 @0x46e5f2 lights it only NEAR the
                 * beat: `if (f334 - 8 > now && now > 8)` off, else on -
                 * eight ticks either side of each boundary, on the same
                 * beat-length counter as the keys rule. */
                if (catch_mode)
                    ez2_lights_beat(ph <= 8 || ph >= b - 8);
                else
                    ez2_lights_beat(ph < b * 2 / 3);
            }
            scroll_mult_advance(now_tick);
            /* ONCE PER 60 Hz TICK, not once per pass: chaseKeysScrollRate
             * runs from Panel::update2 @0x429dd0, one call a frame, and this
             * loop is unpaced (hundreds of passes a second), so a per-pass
             * chase finished a 370 ms ease in about 30. */
            {
                int k;

                for (k = 0; k < ease_ticks; k++) {
                    if (g_scroll_split)
                        ez2_scroll_tick(&g_scroll[1],
                                        ez2_scroll_target(live_pct2,
                                                          g_chart_mult));
                    ez2_scroll_tick(&g_scroll[0],
                                    ez2_scroll_target(live_pct, g_chart_mult));
                }
            }
        }
        ez2_skin_set_chart_pos(g_skin, (int)now_tick, chart_beat());
        if (duo && g_skin_p[1])
            ez2_skin_set_chart_pos(g_skin_p[1], (int)now_tick, chart_beat());
        /* THE SKIN IS THE WHOLE SCREEN (A4) - but only past the cursor and
         * the scroll's chase above: the speed the effector sets reaches the
         * field (and the skin's notes) through it, and the lamps' beat. */
        if (skin_play && scene_drew) {
            /* the effector panel's own clock, which its classic drawing
             * below ticks: a skin draws the panel from it (EZS_SIG_EFFECTOR) */
            if (fx.main || fx.point) {
                if ((start_held[0] || ((duo || wide_fx) && start_held[1])) && fx.frame >= 60)
                    fx.frame = 60;
                if (fx.frame < 9999) {
                    fx.frame += entry_tick - fx_prev_tick;
                    fx_prev_tick = entry_tick;
                }
            }
            goto play_skinned;
        }
        /* REVERSE: everything from here to the frame's end mirrors, as
         * every quad the original draws does while g_d36cb0 is up - the
         * background above excepted, whose draws zero it (bgupdate.cpp).
         * draw_playfield turns each field by its own player's row and leaves
         * the flag as the shared pieces after it want it. */
        ez2_skin_set_speed(g_skin_p[0], live_pct);
        ez2_skin_set_speed(g_skin_p[1], live_pct2 > 0 ? live_pct2 : live_pct);
        draw_playfield(lane_count, disp, now_tick, lane_down, &sc, &ini,
                       total_notes, last_judge, last_judge_at,
                       duo ? &sc2 : 0);

        /* BattleMode::update @0x41c8e0: the meter, its needle, its hub, and
         * the count last, so READY and FIGHT pass over the meter. */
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
            /* THE DIAL, UNDER THE NEEDLE. Its third cell is the winner
             * plate - 1p, 2p or 3p for a draw - which the original latches
             * rather than redrawing, so it is stamped only when the answer
             * changes. */
            {
                int w = sc.score > sc2.score ? 0
                      : sc.score < sc2.score ? 1 : 2;

                if (bt_obj && w != bt_shown) {
                    static const char *const kWin[3] = {
                        "system\\BattleMode\\battle_1pwin.bmp",
                        "system\\BattleMode\\battle_2pwin.bmp",
                        "system\\BattleMode\\battle_3pwin.bmp"
                    };

                    ez2_bga_clip_set_texture(bt_obj, 3, 0, kWin[w]);
                    bt_shown = w;
                }
            }
            if (bt_obj && ez2_bga_clip_frames(bt_obj) > 0)
                ez2_bga_clip_draw(bt_obj,
                                  entry_tick % ez2_bga_clip_period(bt_obj));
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
                /* (270,238) AND NOT THE 268,236 THE RECORDING SHOWS.
                 * draw_texture_rot's origin is not draw_texture's: it turns
                 * the quad about its centre, so the corner the recorder logs
                 * is not the argument. Measured both ways - 268 put the
                 * needle 2.5 px from the original's, 270 puts it the half
                 * pixel every textured quad differs by. */
                draw_texture_rot(bt_needle, 270.0f, 238.0f, 0.0f, 0.0f,
                                 bx, 0xffffffff);
                ezSetBlend(5, 6);
            }
            /* And the sub-plate over the needle's hub. */
            if (bt_obj2 && ez2_bga_clip_frames(bt_obj2) > 0)
                ez2_bga_clip_draw(bt_obj2,
                                  entry_tick % ez2_bga_clip_period(bt_obj2));
        }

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
        /* StreetMix1st's two charts in chart0's place, on the same 60 fps
         * clock the count uses: the song info plays once, the wait plate
         * loops (attach(res, 1)). */
        if (first1_info || first1_wait) {
            int f1;

            if (first1_at < 0.0)
                first1_at = fast ? 0.0 : (double)ezTimeMs();
            if (fast)
                first1_ms += 1000.0 / 60.0;
            else
                first1_ms = (double)ezTimeMs() - first1_at;
            f1 = (int)(first1_ms * 60.0 / 1000.0);
            ezPushAnchor(EZ_ANCHOR_CENTER);
            if (first1_info && f1 < ez2_bga_clip_frames(first1_info))
                ez2_bga_clip_draw(first1_info, f1);
            if (first1_wait && ez2_bga_clip_period(first1_wait) > 0)
                ez2_bga_clip_draw(first1_wait,
                                  f1 % ez2_bga_clip_period(first1_wait));
            ezPopAnchor();
        }

        /* The effector panel: the point chart draws every frame (it carries
         * the readouts), the main chart with it; while START is held the
         * charts park at frame 60 (update2's seek), otherwise the frame
         * runs on and the .str's own tail slides the panel away. */
        if (fx.main || fx.point) {
            int mf = fx.frame;

            if ((start_held[0] || ((duo || wide_fx) && start_held[1])) && fx.frame >= 60)
                fx.frame = 60;
            /* CV2'S PANEL LOOPS. The ctor attaches the keys charts with 0 and
             * `icon.str` with 1 (../../src/panels.cpp:919), and icon.str is
             * ten frames: played once it vanished after ten, where the
             * original's panel is on the screen for the whole stage. */
            if (fx.cv2 && fx.main && ez2_bga_clip_period(fx.main) > 0)
                mf = fx.frame % ez2_bga_clip_period(fx.main);
            /* It is the player's own panel, so it travels with the field. */
            ezPushAnchor(g_field_anchor);
            ezSetFlipY(g_reverse[0]);
            ez2_bga_clip_draw_at(fx.point, fx.frame, fx.px, fx.py);
            ez2_bga_clip_draw_at(fx.main, mf, fx.x, fx.y);
            ezSetFlipY(g_reverse[0] && g_reverse[1]);
            ezPopAnchor();
            /* IT RUNS ON THE ENTRY CLOCK, NOT THE SONG'S. The panel is the
             * director's own chart, ticked once a frame from construction,
             * so on the original it has popped up and slid away again before
             * the READY count ends: measured on play10k_hits, its 182 frames
             * are the FIRST 182 of the play screen and it never appears on
             * the chart. The port advanced it by the song's ticks, which are
             * zero until the music starts, so the panel sat frozen through
             * READY and then played out over the first 183 frames of the
             * song - on screen for three seconds of the chart the original
             * has it gone for. */
            if (fx.frame < 9999) {
                fx.frame += entry_tick - fx_prev_tick;
                fx_prev_tick = entry_tick;
            }
        }
        /* THE CREDIT PLATE, over the play screen too: the original draws
         * credits_mask + freeplay at (191.5, 439.5) on every play frame
         * (play5k_hits, chart frame 1000), the same plate the select and
         * mode screens carry. The port drew none here. */
        /* AND THE BOTH-BANK MODES PARK IT OFF THE BOTTOM, as EZ2CATCH does.
         * Two different rules, one per director:
         *
         *   the keys director's m420d90 @0x420d90 places it at 735 for mode
         *   indices 4, 5, 8 and 9 - ClubMix, SpaceMix and the two radio
         *   twins, the modes whose field spans both banks and would have the
         *   plate sitting over player two - and 435 for everything else; in
         *   CV2 the same test is against the mix STYLE (3, 4, 5 or 7)
         *   (../../src/showcreditsetup.cpp);
         *
         *   the catch and GF directors read theirs from the mode's own .gds
         *   `[ShowCredit] Coord1` (../../src/maingame.cpp:406 and :597) -
         *   664 for EZ2CATCH and 435 for ScratchMix in the shipped tree.
         *
         * setPos adds five to whichever it is, which is where the 440 the
         * plate defaults to comes from. Measured on the recordings: 740 on
         * ClubMix and SpaceMix, 668 on catch, 440 on the other seven. */
        {
            int cmi = game_mode_index(o->mode_name);
            float cy = 0.0f;                       /* 0 = the plate's 440 */

            if (catch_mode)
                cy = 669.0f;                       /* 664 + 5, from its .gds */
            else if (id.mode == EZ2_MODE_CV2)
                cy = (g_cv2_kind == 3 || g_cv2_kind == 4 ||
                      g_cv2_kind == 5 || g_cv2_kind == 7) ? 740.0f : 0.0f;
            else if (cmi == 4 || cmi == 5 || cmi == 8 || cmi == 9)
                cy = 740.0f;                       /* 735 + 5 */
            credit_plate_set_y(cy);
        }
        if (o->demo)
            demo_draw(entry_tick);
        credit_plate_draw(root);
        /* THE OTHER SIDE'S WAIT PLATE, on the play screen: ShowCredit's
         * setup (showcreditsetup.cpp:60) raises b10 for a lone player in
         * modes 1, 2 and 3 - Ruby, Street, 7Street, the 1P layouts - and
         * ShowCredit::update @0x450040 then runs %dPLAYERWAIT.str for the
         * unseated side every frame. Measured: pleasewait at (506.5,445.5)
         * on every Ruby play frame, none in 5K. */
        if (!duo && (id.mode == EZ2_MODE_RUBY || id.mode == EZ2_MODE_STREET ||
                     id.mode == EZ2_MODE_7STREET || id.mode == EZ2_MODE_SCRATCH)) {
            /* ...and the GF director's (maingame.cpp:600): countListC() < 2. */
            static ez2_bga_clip *wait2;
            static int wait2_tried, wait2_frame;

            if (!wait2_tried) {
                char wp[2048];

                wait2_tried = 1;
                if (ez2_vfs_resolve(root, "system\\Common\\2PLAYERWait.str", wp, sizeof wp))
                    ez2_bga_clip_load_all(wait2 = ez2_bga_clip_open(wp));
            }
            if (wait2 && ez2_bga_clip_frames(wait2) > 0) {
                ez2_bga_clip_draw(wait2, wait2_frame % ez2_bga_clip_period(wait2));
                wait2_frame += dticks;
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
play_skinned:
        {
            /* a theme's way between screens runs them at its own pace */
            int pin = transition_frames(0, 26), pout = transition_frames(1, 26);

            if (entry_tick < pin)
                draw_fade(pin == 26 ? (entry_tick * 10 > 255 ? 255 : entry_tick * 10)
                                    : 255 * entry_tick / pin);
            else if (end_ramp > 0)
                draw_fade(pout == 26 ? (end_ramp * 10 >= 255 ? 0 : 255 - end_ramp * 10)
                                     : (end_ramp >= pout ? 0 : 255 - 255 * end_ramp / pout));
        }

        /* No "SPEED %d%%" flash: the effector panel's own digits are the
         * game's only readout (SCREEN-AUDIT.md 5.11). */
        ezSetFlipY(0);   /* the port's own overlay is not the game's */
        if (screen_overlay_live()) {
            screen_overlay_frame(g_overlay_ev, g_overlay_events);
            g_overlay_events = 0;
        }
        {
            /* EZ2_TEST_SCROLL=1: two bars falling at 4 px a refresh down the
             * screen's left edge, to tell a display chain that shows a frame
             * twice from a clock that moves unevenly (the cabinet's "choppy
             * though the fps is right", 2026-10-04). The LEFT bar counts the
             * frames drawn and reads no clock: a stutter in it is the driver,
             * the compositor or a scaler repeating or dropping a frame. The
             * RIGHT one is placed by the picture's clock (`disp`) at the same
             * 240 px a second: a stutter in it alone is the timing. */
            static int test = -1;
            static unsigned test_frames;

            if (test < 0)
                test = getenv("EZ2_TEST_SCROLL") && getenv("EZ2_TEST_SCROLL")[0] == '1';
            if (test) {
                float yf = (float)((test_frames++ * 4u) % 480u);
                float yc = (float)fmod(disp * 0.24, 480.0);

                if (yc < 0.0f)
                    yc += 480.0f;
                ezSetCombiner(0);
                ezSetBlend(5, 6);
                ezDrawRect(6.0f, yf, 26.0f, yf + 24.0f, 0xffffffff);
                ezDrawRect(32.0f, yc, 52.0f, yc + 24.0f, 0xffffff00);
            }
        }
        ezEndFrame();
        if (o->demo)
            take_shot(shot);          /* --screen demo --shot FILE */
        /* Capture the LAST frame, not the first: at frame 1 the lead-in has
         * not elapsed and the field is empty, which looks like a broken
         * renderer rather than a working one. */
        if (shot && frame_limit > 0 && frames == frame_limit - 1) {
            printf("screenshot: %s\n", ezScreenShot(shot) ? "written" : "FAILED");
            /* and the frame's quads, as every other screen's shot does
             * (take_shot) - the play screen never wrote them */
            if (g_shot_draws)
                ezDrawListWrite(g_shot_draws);
        }
        ezPresent();
        if (!counting) {
            unsigned long long seq = ezFrameHistorySeq();

            if (!song_acc) {
                double hz = ezDisplayRefreshHz();

                ez2_frame_acc_init(&song_frames, 1000.0 / (hz > 1.0 ? hz : 60.0));
                ez2_frame_acc_init(&song_clock, 0.0);
                song_acc = 1;
            } else {
                static double iv[EZ_FRAME_HISTORY];
                int fresh = seq > song_seq ? (int)(seq - song_seq) : 0, n, k;

                if (fresh > EZ_FRAME_HISTORY)
                    fresh = EZ_FRAME_HISTORY;
                n = fresh ? ezFrameHistory(iv, 0, 0, fresh) : 0;
                for (k = 0; k < n; k++)
                    ez2_frame_acc_add(&song_frames, iv[k], disp);
                ez2_frame_acc_add(&song_clock, disp - song_last_disp, disp);
            }
            song_seq = seq;
            song_last_disp = disp;
        }
pass_end:
        frames++;
        if (frame_limit < 0 && !fast)
            ezSleepMs(1);
    }

    ezSetLatePresent(0);
    if (o->demo)
        ezAudioMasterVolume(0);     /* what still rings; run_demo gives it back */

    /* THE SONG'S LINE IN THE LOG - always, one line: the frames it showed,
     * the hitches (a frame over one and a half refreshes) and WHEN the worst
     * were, the picture clock's evenness, and the sync in force. */
    if (song_acc && song_frames.n > 0) {
        const char *base = strrchr(chart_path, '/');
        char worst[160], screen[160];
        int k, o = 0;

        ezPresentNote(screen, sizeof screen);
        worst[0] = 0;
        for (k = 0; k < song_frames.ntop && song_frames.top_ms[k] > song_frames.expect_ms * 1.5; k++) {
            double at = song_frames.top_at[k] / 1000.0;

            o += snprintf(worst + o, sizeof worst - (size_t)o, "%s%.1f ms at %d:%04.1f",
                          o ? ", " : " - worst ", song_frames.top_ms[k],
                          (int)(at / 60.0), fmod(at > 0.0 ? at : 0.0, 60.0));
        }
        ezLogf("song: %s - %d frames, %.1f fps, %d hitch%s%s; clock steps %.2f ms, "
               "spread %.2f, worst %.2f; vsync %s, hard sync %s; %s\n",
               base ? base + 1 : chart_path, song_frames.n,
               1000.0 / ez2_frame_acc_mean(&song_frames), song_frames.hitches,
               song_frames.hitches == 1 ? "" : "es", worst,
               ez2_frame_acc_mean(&song_clock), ez2_frame_acc_spread(&song_clock),
               song_clock.worst_ms, ezVsyncActive() ? "on" : "off",
               g_cfg.hard_sync ? "on" : "off", screen);
    }

    /* The stage is over: setFlags(0) and the three unroutes, which is what
     * MainGameDirector's teardown does (src/maingame.cpp, four sites). */
    lights_off();

    printf("  ---\n");
    printf("  %d frames, %.1f s of chart on the %s clock\n",
           frames, last_now / 1000.0,
           fast ? "virtual" : (use_wall ? "wall" : "audio"));
    if (dt_n)
        printf("  presses landed %+.1f ms from their notes on average (%ld judged)\n",
               dt_sum / dt_n, dt_n);
    printf("  KOOL %ld  COOL %ld  GOOD %ld  MISS %ld\n",
           sc.counts[EZ2_J_KOOL], sc.counts[EZ2_J_COOL],
           sc.counts[EZ2_J_GOOD], sc.counts[EZ2_J_MISS]);
    printf("  FAIL %ld, wrong keys %d", sc.counts[EZ2_J_FAIL], wrong_keys[0]);
    if (duo)
        printf("  (P2 %ld, %d)", sc2.counts[EZ2_J_FAIL], wrong_keys[1]);
    printf("\n  dial %d%%, bass boost %s, treble boost %s\n", live_pct,
           fx.bass_on ? "on" : "off", fx.treble_on ? "on" : "off");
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

    if (!o->demo && root && id.mode != EZ2_MODE_UNKNOWN && rank_key[0]) {
        ez2_chart_id id2 = id;
        int second;     /* 2P's goes first: the better of two on one chart */

        if (own_chart)
            ez2_chart_id_parse(o->p2_chart_path, &id2);
        /* TWO SCORES. The original places none with two players (main.c's
         * ranking step); the port places each on its own chart, and on one
         * chart the lower below the higher, as two stages would leave it. */
        second = duo && !sc2.failed && !ez2_faithful();
        if (second && id2.tier == id.tier && (sc.failed || sc2.score > sc.score)) {
            res->place2 = rank_place(o, id.mode, id2.tier, rank_key, &sc2, total_p2,
                                     o->p2_name ? o->p2_name : player, -1, &res->table2);
            res->place = rank_place(o, id.mode, id.tier, rank_key, &sc, duo ? total_notes - total_p2 : total_notes, player,
                                    res->place2 >= 0 ? (int)sc2.score : -1, &res->table);
        } else {
            res->place = rank_place(o, id.mode, id.tier, rank_key, &sc, duo ? total_notes - total_p2 : total_notes, player, -1,
                                    &res->table);
            if (second)
                res->place2 = rank_place(o, id.mode, id2.tier, rank_key, &sc2, total_p2,
                                         o->p2_name ? o->p2_name : player,
                                         id2.tier == id.tier && !sc.failed &&
                                         res->place >= 0 ? (int)sc.score : -1,
                                         &res->table2);
        }
        res->have_table = 1;
        snprintf(res->rank_key, sizeof res->rank_key, "%.63s", rank_key);
        res->rank_tier = (int)id.tier;
        res->rank_tier2 = (int)id2.tier;
        res->order = o->opts[0].order;
        res->auto_assist = o->opts[0].auto_assist;
    } else if (save) {
        fprintf(stderr, "ez2play: --save needs --root and a chart whose name "
                        "gives a mode and a song\n");
    }

    if (age_n)
        printf("  input: %lu edges, mean %.1f ms behind the frame that "
               "judged them, worst %lu\n",
               age_n, (double)age_sum / (double)age_n, age_max);
    if (flares)
        printf("  long notes: %d flared, for %.0f ms\n", flares, flare_ms);
    if (any_auto)
        printf("  auto assist: %ld notes played, for no score\n", auto_notes);
    if (!auto_play)
        printf("  keys: %d lanes down at once at most (%ld hold frames with "
               "the key up)\n", held_peak, hold_broken);

    if (bga)
        ez2_bga_close(bga);
    deck_forget(scene);
    ez2_scene_close(scene);
    g_scene_field = 0;
    fx_free(&fx);
    /* AND THE PLATE GOES BACK WHERE THE OTHER SCREENS WANT IT. Its y is a
     * module-level setting, and every screen in the original places its OWN
     * ShowCredit (ezscreens.cpp calls setPos(-1, 435) on each) - so a stage
     * that moved it must put it back or the result and the ranking inherit
     * the field's 740 and draw the plate off the bottom. */
    credit_plate_set_y(0.0f);
    if (snd_gaugeover) { ezSoundStop(snd_gaugeover); ezSoundFree(snd_gaugeover); }
    ez2_bga_clip_free(gaugeover_clip);
    if (ready_clip) ez2_bga_clip_free(ready_clip);
    if (first1_info) ez2_bga_clip_free(first1_info);
    if (first1_wait) ez2_bga_clip_free(first1_wait);
    if (ready_a) { ezSoundStop(ready_a); ezSoundFree(ready_a); }
    if (ready_b) { ezSoundStop(ready_b); ezSoundFree(ready_b); }
    if (bt_needle) ezTextureFree(bt_needle);
    ez2_bga_clip_free(bt_obj);
    ez2_bga_clip_free(bt_obj2);
    for (i = 0; i < 3; i++)
        if (bt_win[i]) ezTextureFree(bt_win[i]);
    ez2_chart_free(&chart);
    free(chart_bytes);
    free(ezi_text);

    if (g_skin) { ez2_skin_free(g_skin); g_skin = 0; }
    if (g_skin_p[1]) { ez2_skin_free(g_skin_p[1]); g_skin_p[1] = 0; }
    g_skin_p[0] = 0;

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
    if (seat_was >= 0) {
        ezInputSeat(seat_was);
        ezInputSolo(solo_was);
    }
    res->stage_failed = stage_failed;
    res->sc          = sc;
    res->id          = id;
    res->total_notes = total_notes;
    res->quit        = quit;
    res->played      = 1;
    res->level       = ini.level;
    res->level2      = ini2.level;
    res->tier2       = id.tier;
    if (own_chart) {
        ez2_chart_id two;

        ez2_chart_id_parse(o->p2_chart_path, &two);
        res->tier2 = two.tier;
    }
    res->duo         = duo;
    res->sc2         = sc2;
    res->t1          = duo ? total_notes - total_p2 : total_notes;
    res->t2          = total_p2;
    res->speed_pct   = live_pct;
    res->speed_pct2  = live_pct2;
    /* left alone, it stays what the card said: a song that cannot reach it, or
     * only to the nearest percent, does not wear it down */
    res->bass   = fx.bass_on;
    res->treble = fx.treble_on;
    res->note_speed  = po[0].note_speed > 0 && live_pct == po[0].speed_pct ? po[0].note_speed
                     : ez2_readout_bpm(id.mode, (int)chart.bpm, live_pct, ini.measure_scale);
    res->note_speed2 = po[1].note_speed > 0 && live_pct2 == po[1].speed_pct ? po[1].note_speed
                     : ez2_readout_bpm(id.mode, (int)chart.bpm, live_pct2, ini.measure_scale);
    res->rung        = g_rung[0];
    res->rung2       = g_rung[1];
    cards_play_end();
    cover_free();
    res->rung_first  = rung_first;
    return 0;
}

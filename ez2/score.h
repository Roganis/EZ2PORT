/* EZ2AC judgement, scoring, combo and the groove gauge.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * ALL OF THIS IS IN THE "MUST BE EXACT" COLUMN (../../docs/PORTING.md 4d). A
 * port may draw a note anywhere and mix it any way it likes, but a replay of
 * the same chart with the same inputs has to produce the same tally, the same
 * combo curve, the same gauge and the same grade.
 *
 * Sources, in order of authority:
 *   ../../src/scorerank.cpp   ScoreKeeper::rank @0x472b40 - MATCHED. The grade
 *                             ladders AND the per-note score formula.
 *   ../../wip/scorekeeper.cpp ScoreKeeper::commit @0x472d10 - decoded. Which
 *                             counter is which.
 *   ../../docs/judge-timing.md  what a "press time" is, and what unit the
 *                             windows are in. Read it before touching
 *                             ez2_judge().
 *   the per-chart .ini        the judgement windows and gauge rates - DATA,
 *                             not code. See songini.h.
 *   ../../../EZ2REWRITE/bible/behavior/judgment-scoring.md - the prior RE,
 *                             which usefully separates what was read from the
 *                             binary from what its own fork merely chose.
 *                             Only the former is followed here.
 */
#ifndef EZ2_SCORE_H
#define EZ2_SCORE_H

#include "songini.h"

#ifdef __cplusplus
extern "C" {
#endif

/* THE PORT NUMBERS THESE BEST-FIRST; THE GAME NUMBERS THEM WORST-FIRST.
 *
 * Read from the score commit @0x472fc0, which ends with
 *
 *     add dword [this + 0x1c4 + grade*4], 1
 *
 * so the game's grade IS the index of its counter, and the block at
 * +0x1c8..+0x1d8 runs grade 1..5. `wip/scorekeeper.cpp` had already derived
 * that the top two tiers live at +0x1d8 and +0x1d4; this is the same ordering
 * read directly instead. The two numberings are exact reverses:
 *
 *     game grade   5 KOOL   4 COOL   3 GOOD   2 FAIL   1 MISS
 *     ez2_judgement 1        2        3        4        5
 *     -> game = 6 - ez2_judgement, and the judge itself never emits 1.
 */
typedef enum ez2_judgement {
    EZ2_J_NONE = 0,   /* the press was outside every window: a stray */
    EZ2_J_KOOL = 1,   /* game grade 5 */
    EZ2_J_COOL = 2,   /* game grade 4 */
    EZ2_J_GOOD = 3,   /* game grade 3 */
    EZ2_J_FAIL = 4,   /* game grade 2 - the mash band, and it IS reachable */
    EZ2_J_MISS = 5    /* game grade 1 - only ever a note that was not pressed */
} ez2_judgement;

/* The game's own numbering, for anything that has to speak to the original's
 * tables (the per-grade counters, and the gauge rates the director indexes at
 * +0x314 + grade*4). */
#define EZ2_GAME_GRADE(j) (6 - (int)(j))

const char *ez2_judgement_name(ez2_judgement j);

/* ---- the clock ---------------------------------------------------------- *
 *
 * THE JUDGE COUNTS TICKS, NOT MILLISECONDS, AND THE TICK IS 1/192 BEAT.
 * `KEZPlayer.f7258` is the judge's clock: it starts at 1 in play() @0x40fa00
 * and the pump thread advances it by one per step @0x40fd70, a step being
 * `60000 / ((i88/4) * bpm)` ms with i88 = 192. The `.ez` file's own grid is
 * 1/48 beat; the director's chart-load @0x423c18 rescales every record by 4 to
 * this one and logs `m_nTPB = 192`. See ../../docs/judge-timing.md.
 *
 * The consequence for a port is not cosmetic: judgement windows are
 * BEAT-RELATIVE. The same `.ini` numbers are a third as wide in milliseconds
 * at 200 BPM as they are at 66, so a port that judges in milliseconds is
 * playing a different game on every chart but one.
 *
 * 192 is a constant here because it is one in the data: swept over the whole
 * shipped library, 12,359 of 12,359 parseable charts carry 192 ticks per
 * measure (= 48 per beat, x4 at load) and no other value. If a chart ever
 * turned up with a different rate this would have to become
 * `chart.ticks_per_measure`, and so would ez2play's tick_ms(). */
#define EZ2_TICKS_PER_BEAT 192

/* Milliseconds per judge tick at `bpm` - 312.5/bpm. 2.60 ms at 120 BPM, 1.56
 * at 200. Use it to convert a press delta into the judge's unit; with a tempo
 * map, use the BPM in effect AT THE NOTE. */
double ez2_tick_ms(double bpm);

/* The original's fixed input-latency compensation: the press timestamp is
 * `max(clock - 5, 1)` (KEZPlayer vtable slot 22 @0x40f450), taken when the
 * frame PROCESSES the press rather than when the key went down.
 *
 * The port does not apply it, and that is a decision rather than an omission.
 * The 5 ticks are there to cancel the mean of the original's 0..1 frame
 * sampling delay (~8 ms; the compensation is ~10 ms at 150 BPM), and the port
 * has no such delay - it timestamps the real edge (PORTING.md 15). Applying
 * both the true edge time and the compensation would bias every press early by
 * the full 10 ms; applying neither reproduces the original's NET timing to
 * within a couple of milliseconds. This constant exists so that a port that
 * ever goes back to frame-sampled input has the number written down. */
#define EZ2_PRESS_COMP_TICKS 5

/* ---- judging ------------------------------------------------------------ */

/* Grade a press against a note.
 *
 * `dt_ticks` is press-time minus note-time IN JUDGE TICKS (see above); only its
 * magnitude matters. The windows are NESTED, and the outermost - `miss_ticks` -
 * is the point at which the press stops belonging to the note at all:
 *
 *     |dt| <= kool  -> KOOL      |dt| <= good  -> GOOD
 *     |dt| <= cool  -> COOL      |dt| <= miss  -> FAIL   (consumes the note)
 *     otherwise     -> NONE      (a stray; the note stays unjudged)
 *
 * THE BAND BETWEEN GOOD AND MISS IS **FAIL**, NOT MISS - corrected 2026-08-09.
 * The judge core @0x426500 emits game grade 2 there, and grade 2 is the +0x1cc
 * counter; game grade 1 (the +0x1c8 counter) is emitted only for a note that
 * was never pressed. That part stands.
 *
 * WHAT THAT ENTRY THEN SAID ABOUT THE CONSEQUENCES WAS WRONG IN BOTH HALVES,
 * corrected 2026-08-10 against the KEYS MODES' sink @0x42e620. It had been
 * read off `ScoreKeeper::commit` @0x472fc0, which is **EZ2CATCH's** - a
 * different director with a different layout, the same trap this file's own
 * closing note in the roadmap warns about. For the twelve keys modes:
 *
 *   - a press in that band drains the .ini's `Miss` rate (-1.8 by default),
 *     NOT its `Fail` rate (-4.2/-4.8). The sink indexes
 *     `director + 0x308 + grade*4` and the section parser @0x4206e0 fills
 *     those slots in file order (Cool, Good, Miss, Fail), so grade 1 - the
 *     unpressed note - is the one that takes `Fail`. It is the SOFTER
 *     outcome, and the .ini's names line up with its own JudgmentDelta
 *     section once you read them that way: `Miss` is the outermost WINDOW
 *     there and the cost of a press inside it here.
 *   - and it DOES break the combo. @0x42e747 puts grades 5, 4 and 3 in the
 *     increment arm and grades 2 and 1 in the reset arm; only grade 1 also
 *     bumps the global tally at 0x1b2e704.
 *
 * So mashing costs both, and costs less gauge than ignoring the note - which
 * is what the binary does and the opposite of what this header claimed.
 *
 * `ini` must already have been through ez2_song_ini_apply_judge_widening() -
 * the game judges with the file's numbers plus 3, never with the raw ones.
 */
ez2_judgement ez2_judge(double dt_ticks, const ez2_song_ini *ini);

/* The same thing for a caller holding a millisecond delta and the BPM in
 * effect at the note. Convenience only - it is ez2_judge(dt_ms /
 * ez2_tick_ms(bpm), ini), and a caller with a tempo map should keep the tick
 * size it already computed rather than re-deriving it per press. */
ez2_judgement ez2_judge_ms(double dt_ms, double bpm, const ez2_song_ini *ini);

/* A note that was never pressed. Separate from ez2_judge so a caller cannot
 * accidentally get a MISS out of a stray press. */
#define EZ2_JUDGE_UNHIT EZ2_J_MISS

typedef struct ez2_score {
    long  counts[6];      /* indexed by ez2_judgement */
    long  notes;          /* notes resolved so far */
    /* TWO combo counters, and the distinction is forced by the matched code.
     *
     * `combo` is the SCORING combo: it advances once per scored note and is
     * what ez2_score_note_value is asked about. `display_combo` additionally
     * counts a held note's beat ticks, which is what the player sees and what
     * max_combo tracks.
     *
     * Why they must differ: rank() @0x472b40 divides the score by the log-sum
     * over the NOTE COUNT, and its top grade is "rate >= 100". For a perfect
     * play to come out at exactly 100 - rather than over it, which would make
     * S4 reachable with misses on any chart containing holds - the score has
     * to accrue value(1..noteCount) and nothing else. Hold ticks therefore
     * cannot advance the scoring combo. Merging the two counters produces
     * 101.02% on a real full-combo play; that is how this was found. */
    long  combo;
    long  display_combo;
    long  max_combo;
    long  score;
    float gauge;
    float gauge_max;
    int   failed;         /* the gauge reached zero at least once */
    int   model;          /* an ez2_score_model; KEYS unless set */
    /* CV2's combo LATCH - `f1c0` @0x42e72e. The first scoring hit after a
     * break ASSIGNS `count - 1` where every later one adds, so CV2's combo
     * runs one behind: 0 on the first note, 1 on the second. Modelled rather
     * than compensated for in the score, because the counter is also what the
     * display and max_combo read - which is how the oracle's sink arm found
     * it, with the score already agreeing to the point. */
    int   cv2_started;

    /* Holds being paid out - see ez2_score_hold_begin. Sized for the widest
     * layout in the game (AndromedaMix, 18 lanes) with room over. */
    struct {
        int    active;
        long   total, paid;
        double t0_ms, step_ms;
    } holds[24];
} ez2_score;

/* The cabinet's ceiling is 100.0 (@0x48dbfc) and play starts full. */
#define EZ2_GAUGE_MAX 100.0f

void ez2_score_init(ez2_score *s, float gauge_start, float gauge_max);

/* THE SINK'S OWN SHAPE - `PlayerSlot::commit` @0x42e620, matched at 100%.
 *
 * `ez2_score_apply` below is this with both extra parameters pinned at 1, which
 * is what this file offered until 2026-08-10. Pinning them hid two behaviours
 * the original really has, and a player notices both:
 *
 *   `count`  advances the COMBO by count while tallying ONE grade and scoring
 *            ONE grade's worth. Not a loop - the counter bump and the score add
 *            never mention `count`. `SlotOwner::applyTracks` @0x422bf0 (matched,
 *            src/playerslot.cpp) sums a helper over the player's whole track
 *            list and commits `m42e620(5, total, 1)` in a single call, so this
 *            is real gameplay rather than a reachable-in-principle path.
 *
 *   `flag`   gates the combo AND NOTHING ELSE. Zero still scores and still
 *            moves the gauge - it simply does not touch the combo. Only the
 *            keys commit @0x42fd90 passes it variable (its two sites
 *            0x43026c/0x4304d8, zero on the release path); every other site
 *            passes 1. (Site attribution corrected 2026-08-10; 0x42f66e is
 *            in the unread caller @0x42f4e0, not the hold pump, and passes
 *            a constant 1.)
 *
 * Prefer this in anything replaying the original's own event stream; prefer
 * `ez2_score_apply` for an ordinary judged note. */
void ez2_score_commit(ez2_score *s, ez2_judgement j, long count, int flag,
                      const ez2_song_ini *ini);

/* Apply one resolved judgement: tally, combo, score and gauge. */
void ez2_score_apply(ez2_score *s, ez2_judgement j, const ez2_song_ini *ini);

/* ---- what a note is worth ------------------------------------------------
 *
 * THE KEYS MODES SCORE BY TIER, NOT BY COMBO, AND THE MAXIMUM IS FLAT.
 * Corrected 2026-08-09; see the end of ../../docs/judge-timing.md.
 *
 * `PlayerSlot::commit` @0x42e620 builds a six-entry table on its stack and
 * adds `table[grade]` to the score at +0x1e4. In normal mode - the global at
 * 0x1b2eb6c being zero, which is the branch at 0x42e793 - it adds it FLAT,
 * with no combo multiplier at all:
 *
 *     KOOL 300   COOL 150   GOOD 41   FAIL 0   MISS 0
 *
 * and the keys modes' rank @0x42e190 divides the score by `count * 300`
 * (`shl 4; sub` for count*15, then *5 *2 *2). A full combo is therefore
 * exactly 100.00%, which is what confirms the reading.
 *
 * THE ALTERNATE MODE IS CV2MIX, and it is now modelled - see EZ2_SCORE_CV2.
 * `g_1b2eb6c` is set to 1 by `runCv2Mix` @0x417a3f and by nothing else, so
 * every branch in the sink that tests it is CV2 against the other twelve. Its
 * table is {GOOD 40, COOL 100, KOOL 170} and it IS multiplied by the combo.
 *
 * The alternate table is also used by 5RadioMix and RadioMix (modes 6 and 7)
 * whenever `g_1b2ea20` is set (@0x42e638) - two modes that otherwise score
 * normally. That gate IS read now: it is a player-toggleable HARD option on
 * the mode-select screen - the two-position selector at director +0x95f4,
 * confirmed @0x44d802, which sets `g_1b2ea20` and `g_1b2e89c` together (the
 * latter makes the section parser DOUBLE every gauge rate, @0x4207af). The
 * scoring side is EZ2_SCORE_KEYS_ALT below; the gauge doubling is a
 * parse-time transform on the .ini rates and belongs to whoever loads them. */
long ez2_score_value(ez2_judgement j);

/* The same table under the hard option: {GOOD 40, COOL 100, KOOL 170},
 * still added FLAT - the multiplier branch @0x42e793 tests `g_1b2eb6c`
 * (CV2), not this. */
long ez2_score_value_alt(ez2_judgement j);

/* The theoretical maximum over `notes` notes: `notes * 300`, flat. */
long ez2_score_max(long notes);

/* ---- and EZ2CATCH's, which is a different model entirely -----------------
 *
 * `ScoreKeeper::rank` @0x472b40 - matched, ../../src/scorerank.cpp - belongs
 * to EZ2CATCH: the only thing that calls it is `ScoreKeeper::commit`
 * @0x472d10, whose one caller is `CatchMainGameDirector::m46c7e0`. It scores
 * by COMBO and its maximum is a logarithmic sum:
 *
 *     250 - (int)((log10(combo) * 0.2f) * -250.0f)
 *
 * i.e. 250 + 50*log10(combo) TRUNCATED, not rounded - the prior RE's
 * `round()` diverges as early as the third note, 273 against 274.
 *
 * Kept because ez2catch is one of the thirteen modes `ez2/mode.c` maps, and
 * because port/oracle checks these two against the original's own compiled
 * code. The GRADE LADDERS below are shared by both models - the keys modes'
 * rank @0x42e190 uses the identical thresholds - so only the value and the
 * maximum are mode-specific. */
long ez2_catch_note_value(long combo);
long ez2_catch_score_max(long notes);

/* WHICH OF THE TWO MODELS A CHART SCORES BY. They are not variants of one
 * formula: the keys modes add a flat per-tier value (PlayerSlot::commit
 * @0x42e620) while EZ2CATCH adds a logarithmic per-note value that grows with
 * the combo (ScoreKeeper::rank @0x472b40). Picking the wrong one does not
 * scale the score, it computes a different number.
 *
 * This existed as two unconnected pairs of functions until EZ2CATCH became
 * playable, at which point catch charts were silently scored as keys. */
typedef enum ez2_score_model {
    EZ2_SCORE_KEYS = 0,     /* eleven of the thirteen modes */
    EZ2_SCORE_CATCH,        /* EZ2CATCH only */
    EZ2_SCORE_CV2,          /* CV2Mix only - see below */
    EZ2_SCORE_KEYS_ALT      /* 5RadioMix/RadioMix under the hard option */
} ez2_score_model;

/* ---- KEYS_ALT, the fourth state -----------------------------------------
 *
 * Modes 6 and 7 with `g_1b2ea20` set - the mode-select hard option. The sink
 * @0x42e620 gives them the ALTERNATE value table (its gate at 0x42e638:
 * `g_1b2eb6c == 0 && (mode == 6 || mode == 7)` reads `g_1b2ea20`), and
 * NOTHING ELSE changes: `g_1b2eb6c` is still zero, so the combo rules stay
 * the keys ones (GOOD advances it, grades 2 and 1 break it), the value is
 * added flat with no multiplier, and the rank @0x42e190 still walks the
 * eleven-step score ladder against an unconditional `notes * 300`.
 *
 * The consequence is real and byte-verified end to end: a FLAWLESS play
 * scores notes*170 against notes*300 = 56.67%, which on that ladder is
 * grade 1. If that looks like a bug in the game, it may be one; what it is
 * not is a gap in the reading (PORT-ROADMAP.md Block 1). */

/* ---- CV2MIX, the third model --------------------------------------------
 *
 * Read out of the sink @0x42e620 and the keys rank @0x42e190, both of which
 * branch on `g_1b2eb6c`. CV2Mix differs from the other keys modes in four
 * places at once, which is why it is a model and not a constant:
 *
 *   value        {GOOD 40, COOL 100, KOOL 170}, not {41, 150, 300}
 *   multiplier   the value is scaled by the COMBO and TRUNCATED:
 *                  score += (int)((float)value * mult[min(combo, 1499)])
 *                where mult[c] = 1 + log10(c)/3 and mult[0] = mult[1] = 1.
 *                The original reads that from a 1,500-entry table @0x4a9160;
 *                the port COMPUTES it, because the table is the game's data
 *                and reproducing it to one ulp is both possible and required.
 *   combo        only KOOL and COOL advance it - a GOOD scores and does not -
 *                and the first hit after a break ASSIGNS `count - 1` where
 *                every later one adds (the `f1c0` latch @0x42e72e), so the
 *                combo reads one behind: 0 on the first note, 1 on the second.
 *   grade        NOT the score percentage. @0x42e1ef selects the (KOOL+COOL)
 *                over notes ladder, which has seven steps instead of eleven -
 *                ez2_score_rank_hits, which already existed for Catch's arm
 *                and which nothing selected until now.
 *
 * One CV2 rule is read but not modelled: a GOOD BREAKS the combo when the
 * director's `fd18` is set (@0x42e6c9). Nothing in the port sets that flag and
 * what sets it in the game has not been read, so the port takes the branch
 * that does nothing - which is what happens with the flag clear. */

/* mult[c] for the CV2 model - `1 + log10(c)/3`, in float, clamped at c=1499. */
float ez2_cv2_multiplier(long combo);
/* (int)((float)value * mult[combo]), which is the truncation the original's
 * `cvttss2si` performs. */
long  ez2_cv2_note_value(ez2_judgement j, long combo);
/* A full-combo CV2 score: the same accumulation, run over `notes` notes. */
long  ez2_cv2_score_max(long notes);

/* THE GAME-OVER RULE, and it depends on the player COUNT. Read off the
 * sink's two clamp helpers: with one player (@0x42ea05) a zero gauge raises
 * game over on its own; with two (@0x42e83e) each player is clamped
 * independently on EVERY commit by EITHER player, the down flags are sticky,
 * and game over is raised only when BOTH are down - a run where one player
 * dies plays on to the end of the stage. Pass NULL for `b` in a one-player
 * session. `failed` is already sticky (a dead gauge stays dead), which is
 * what makes this a pure function of the two states. */
int ez2_score_game_over(const ez2_score *a, const ez2_score *b);

/* Defaults to EZ2_SCORE_KEYS at init. Set it before the first judgement. */
void ez2_score_set_model(ez2_score *s, ez2_score_model m);
ez2_score_model ez2_score_model_of(const ez2_score *s);

/* The theoretical maximum under whichever model. */
long ez2_score_max_for(ez2_score_model m, long notes);

/* The result-screen rate, as a percentage: score / max * 100. */
double ez2_score_rate(const ez2_score *s, long notes);

/* The 0..10 grade from the score percentage (F E D C B A S S1 S2 S3 S4). */
int ez2_score_rank(double rate_pct);

/* The 0..6 grade from the (KOOL+COOL) percentage, used when the mode flag at
 * 0x1b2eb6c is set - i.e. by CV2Mix. */
int ez2_score_rank_hits(const ez2_score *s, long notes);

/* THE GRADE FOR THIS PLAY, under whichever model - use this rather than
 * ez2_score_rank(ez2_score_rate(...)), which is right for two models of three.
 * The keys rank @0x42e190 computes the score percentage AND the hit rate and
 * then branches (@0x42e1ef) on which ladder to walk; CV2Mix takes the hit rate
 * over seven steps where everything else takes the score over eleven. */
int ez2_score_grade(const ez2_score *s, long notes);

/* Its display name. CV2's seven steps are their own set, not the top seven of
 * the eleven; no sprite table has been read for them, so the letters below F..S
 * are the port's own presentation choice rather than a reading. */
const char *ez2_score_grade_name(const ez2_score *s, int grade);

const char *ez2_rank_name(int rank);

/* Add a held note's beat ticks to the DISPLAY combo only - not to the scoring
 * combo, not to accuracy, not to the gauge. */
void ez2_score_add_hold_ticks(ez2_score *s, long ticks);

/* ---- holds pay out OVER TIME, not at the head -----------------------------
 *
 * The hold sustain pump @0x42f880 credits a held note's tick combo **one per
 * grid step while it is held**, at the grade the head earned. So letting go
 * early costs the rest of them: the displayed combo stops climbing, and the
 * max combo a run reports is lower than the chart's tick total.
 *
 * `ez2_score_add_hold_ticks` above pays the whole thing at once, which is
 * correct only where the hold is KNOWN to complete - `ez2judge` presses every
 * note perfectly by construction, so it is right there and wrong in a real
 * play. These three are the faithful form:
 *
 *     begin   at the head, once it has been judged something other than MISS
 *     advance every frame, with the clock the notes use
 *     release when the lane comes up
 *
 * `step_ms` is the hold's duration divided by its tick count - the pump's
 * grid step, not the judgement's 1/192-beat tick. */
void ez2_score_hold_begin(ez2_score *s, int lane, long ticks,
                          double now_ms, double step_ms);
void ez2_score_hold_release(ez2_score *s, int lane);
void ez2_score_hold_advance(ez2_score *s, double now_ms);

/* How many hold ticks are registered but not yet paid - what a release would
 * cost from here. Diagnostics and tests. */
long ez2_score_hold_pending(const ez2_score *s);

/* Long-note tick combo. While a hold is held, combo increments on a beat grid
 * whose divisor comes from the note's sub-type (the `.ez` record's former
 * `unk` byte): {2, 6, 8, 16, 24} for sub-types 1..5, and 4 for anything else.
 * Ticks affect COMBO ONLY - not accuracy, not gauge, not score.
 *
 * The prior RE states every note in every shipped chart carries sub-type 0.
 * That is not quite right: 155 notes across 19 charts carry 6 (x132), 20 (x22)
 * and 3 (x1). Only 1..5 select a non-default divisor, so exactly ONE note in
 * the whole game - the sub-type 3 - actually gets a different tick grid. The
 * conclusion survives; the premise does not, and the table is honoured. */
int ez2_long_note_divisor(int note_subtype);

/* How many combo ticks a hold of `ticks` chart-ticks produces. */
long ez2_long_note_ticks(unsigned int hold_ticks, unsigned int ticks_per_measure,
                         int note_subtype);

#ifdef __cplusplus
}
#endif

#endif /* EZ2_SCORE_H */

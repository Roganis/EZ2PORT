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

typedef enum ez2_judgement {
    EZ2_J_NONE = 0,   /* the press was outside every window: a stray */
    EZ2_J_KOOL = 1,
    EZ2_J_COOL = 2,
    EZ2_J_GOOD = 3,
    EZ2_J_FAIL = 4,
    EZ2_J_MISS = 5
} ez2_judgement;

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
 *     |dt| <= cool  -> COOL      |dt| <= miss  -> MISS   (consumes the note)
 *     otherwise     -> NONE      (a stray; the note stays unjudged)
 *
 * The band between GOOD and MISS resolving as a real MISS - full combo break
 * and gauge drain, not a soft "late" - is the deliberate part of the model:
 * it makes off-beat mashing cost something.
 *
 * `ini` must already have been through ez2_song_ini_apply_judge_widening() -
 * the game judges with the file's numbers plus 3, never with the raw ones.
 *
 * EZ2_J_FAIL is a defined tier that this configuration cannot produce, because
 * the graded zone ends exactly where the GOOD window does. It is kept because
 * the counters and gauge rate for it exist in the data.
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
} ez2_score;

/* The cabinet's ceiling is 100.0 (@0x48dbfc) and play starts full. */
#define EZ2_GAUGE_MAX 100.0f

void ez2_score_init(ez2_score *s, float gauge_start, float gauge_max);

/* Apply one resolved judgement: tally, combo, score and gauge. */
void ez2_score_apply(ez2_score *s, ez2_judgement j, const ez2_song_ini *ini);

/* What the `combo`-th scored note is worth.
 *
 * From the matched rank(): `250 - (int)((log10(combo) * 0.2f) * -250.0f)`,
 * which is 250 + 50*log10(combo) TRUNCATED, not rounded. The prior RE
 * describes it as `round(50*log10(combo) + 250)`; that differs from the
 * matched code as early as the third note (273 vs 274). The matched code is
 * the authority - see score.c.
 *
 * `combo` is the combo value AFTER the increment, so the first note scores
 * value(1) = 250 exactly. */
long ez2_score_note_value(long combo);

/* The theoretical maximum over `notes` notes: the same value accumulated for
 * combo 1..notes, which is what rank() computes to divide by. Not
 * `notes * 300`. */
long ez2_score_max(long notes);

/* The result-screen rate, as a percentage: score / max * 100. */
double ez2_score_rate(const ez2_score *s, long notes);

/* The 0..10 grade from the score percentage (F E D C B A S S1 S2 S3 S4). */
int ez2_score_rank(double rate_pct);

/* The 0..6 grade from the (KOOL+COOL) percentage, used when the mode flag at
 * 0x1b2eb6c is set. */
int ez2_score_rank_hits(const ez2_score *s, long notes);

const char *ez2_rank_name(int rank);

/* Add a held note's beat ticks to the DISPLAY combo only - not to the scoring
 * combo, not to accuracy, not to the gauge. */
void ez2_score_add_hold_ticks(ez2_score *s, long ticks);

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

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

/* Grade a press against a note.
 *
 * `dt_ms` is press-time minus note-time; only its magnitude matters. The
 * windows are NESTED, and the outermost - `miss_ms` - is the point at which
 * the press stops belonging to the note at all:
 *
 *     |dt| <= kool  -> KOOL      |dt| <= good  -> GOOD
 *     |dt| <= cool  -> COOL      |dt| <= miss  -> MISS   (consumes the note)
 *     otherwise     -> NONE      (a stray; the note stays unjudged)
 *
 * The band between GOOD and MISS resolving as a real MISS - full combo break
 * and gauge drain, not a soft "late" - is the deliberate part of the model:
 * it makes off-beat mashing cost something.
 *
 * EZ2_J_FAIL is a defined tier that this configuration cannot produce, because
 * the graded zone ends exactly where the GOOD window does. It is kept because
 * the counters and gauge rate for it exist in the data.
 */
ez2_judgement ez2_judge(double dt_ms, const ez2_song_ini *ini);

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

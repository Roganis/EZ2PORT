/* EZ2AC per-chart `.ini` - the judgement and gauge constants.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * THE JUDGEMENT WINDOWS ARE DATA, NOT CODE. Every chart ships its own, in a
 * sibling `.ini` encrypted with the same table as `EZ2AC.ini`:
 *
 *     [General]            Level, MeasureScale
 *     [JudgmentDelta]      Kool, Cool, Good, Miss   - milliseconds
 *     [GaugeUpDownRate]    Cool, Good, Miss, Fail   - gauge units
 *
 * That is the single most important fact about porting the scoring: a clone
 * that hardcodes one global set of windows is not playing the same game, and
 * the values differ per chart. 12,520 of these ship.
 *
 * Defaults, for a MISSING file, come from the keys loader @0x423790's
 * missing-file branch (prior RE, read from Final EX): windows 72/36/24/6 ms in
 * Miss/Good/Cool/Kool order and Level 99; gauge COOL +0.2 (@0x487bf0),
 * GOOD +0.1 (@0x487be8), MISS -1.8 (@0x48f96c), FAIL -4.8 (@0x48f968).
 *
 * A subtlety recorded by the same RE: the original does NOT pre-initialise
 * these fields, so a file that exists but omits a section would read
 * uninitialised memory. Every shipped `.ini` has both sections, so that path
 * never fires on real data - and this parser defines it as "use the defaults",
 * which is what the reference implementations settled on.
 */
#ifndef EZ2_SONGINI_H
#define EZ2_SONGINI_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ez2_song_ini {
    int   level;              /* [General] Level; 99 when the file is missing */
    float measure_scale;      /* [General] MeasureScale */

    /* [JudgmentDelta], milliseconds. `miss` is the OUTER bound: a press
     * further out than this consumes no note at all. */
    int   kool_ms;
    int   cool_ms;
    int   good_ms;
    int   miss_ms;

    /* [GaugeUpDownRate]. KOOL has no entry of its own - the original's section
     * parser @0x4206e0 mirrors COOL into the KOOL slot at +0x31c. */
    float gauge_kool;
    float gauge_cool;
    float gauge_good;
    float gauge_miss;
    float gauge_fail;

    int   had_general;        /* which sections were actually present */
    int   had_judgment;
    int   had_gauge;
} ez2_song_ini;

/* Fill `out` with the documented defaults. Always call this first; the parser
 * does it for you. */
void ez2_song_ini_defaults(ez2_song_ini *out);

/* Parse decrypted `.ini` text. Returns 0 on success. Missing keys keep their
 * default, so a partial file is never worse than no file. */
int  ez2_song_ini_parse(const char *text, size_t n, ez2_song_ini *out);

/* The two 14-key modes add a gauge bonus after the section parse (@0x4206e0):
 * SpaceMix (mode 5) and 14RadioMix (mode 9) get COOL +0.05 and GOOD +0.02.
 * Applied separately because it depends on the mode, not the file. */
void ez2_song_ini_apply_mode_bonus(ez2_song_ini *ini, int mode);

/* The in-select hard-gauge option doubles the MISS and FAIL drains (@0x487f68);
 * default off. */
void ez2_song_ini_apply_hard_gauge(ez2_song_ini *ini);

enum ez2_song_ini_err {
    EZ2_SONG_INI_OK     =  0,
    EZ2_SONG_INI_ERR_ARG = -1
};

#ifdef __cplusplus
}
#endif

#endif /* EZ2_SONGINI_H */

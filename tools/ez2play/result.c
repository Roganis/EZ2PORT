/* ez2play/result.c - the stage result, the total result, game over and the ending.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 */
#include "ez2play.h"

#include "../../ez2/screenspec.h"

/* THE ART BY ROLE (screens/result.ini, ez2/screenspec.h): every themeable path
 * this file opens goes through SR(), which answers the manifest's path for
 * the role keyed by that literal, or the literal itself. The roles are
 * GENERATED from these literals (tools/screenroles.py), so the manifest is
 * the complete table of what the screen draws; the rules stay here. */
static ez2_screen_spec *g_spec;
#define SR(lit) screen_role_ref(g_spec, (lit))
#include "../../ez2/keytable.h"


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
/* `family` carries its FOLDER as well as its prefix, because the two-player
 * result has a font set of its own: the ctor @0x451f10 loads `Font\SmlFnt_`
 * and `Font\BigFnt_` for one player and `Battle\SmlFnt_`, `Battle\BigFnt_`
 * (and `Battle\ntf_`) for two. */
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
        snprintf(rel, sizeof rel, SR("system\\Result\\%s%c.abm"), family,
                 digits[i]);
        if (ez2_vfs_resolve(root, rel, full, sizeof full))
            ez2_bga_clip_set_texture(clip, cell, 0, full);
    }
}

/* The result screen - the game's own panel and readout clip with the port's
 * numbers set into their cells; the ranking table below them is the port's
 * addition. Returns 0 if the window closed. */
#define SIDES_AT 60

int run_result(const PlayResult *r, const char *player,
                      const char *root_for_result,
                      int frame_limit, const char *shot,
                      int stage, int rounds)
{
    g_spec = screen_spec_reload(g_spec, "result.ini");
    g_screen = "result"; trace_screen();
    /* A theme's scene behind the result (SCENE-RENDERER.md step 4), in
     * place of the movie, the gradient and the backdrop clip; it is told
     * the stage's outcome once, as values and words. */
    menu_scene *msc = menu_skin_open(g_spec);
    EzTexture *slot_songname = 0, *slot_disc = 0;
    /* THE SONG'S OWN NAME, for its title and disc. A course stage is named
     * `delight-ga` - the song and the course's tag - and its art is
     * `delight`'s: m450c00 @0x450c00 takes the tag off. Asked for with it,
     * neither file is there, and the clip kept its placeholders: every
     * course song came up as "Look Out" on the 2ND jewel disc (the owner,
     * cabinet 2026-12-23). */
    const int course = r->id.mode >= EZ2_MODE_5RADIO && r->id.mode <= EZ2_MODE_14RADIO;
    char art[sizeof r->id.stem];

    snprintf(art, sizeof art, "%s", r->id.stem);
    if (course)
        strip_variant(art);
    if (msc) {
        int pl;

        scene_song_words(menu_scene_raw(msc), art, r->level,
                         r->id.mode_name, ez2_songdb_tier_name(r->rank_tier));
        menu_scene_text(msc, EZS_TEXT_PLAYER, player);
        for (pl = 0; pl < (r->duo ? 2 : 1); pl++) {
            const ez2_score *sc = pl ? &r->sc2 : &r->sc;
            long notes = pl ? r->t2 : (r->duo ? r->t1 : r->total_notes);
            unsigned vo = pl ? EZS_SIG_P2 : 0u;
            int grade = ez2_score_grade(sc, notes);

            menu_scene_signal(msc, vo + EZS_SIG_GRADE, (float)grade);
            menu_scene_signal(msc, vo + EZS_SIG_SCORE, (float)sc->score);
            menu_scene_signal(msc, vo + EZS_SIG_MAX_COMBO, (float)sc->max_combo);
            menu_scene_signal(msc, vo + EZS_SIG_COMBO_COUNT, (float)sc->combo);
            menu_scene_signal(msc, vo + EZS_SIG_RATE, (float)(ez2_score_rate(sc, notes) / 100.0));
            menu_scene_signal(msc, vo + EZS_SIG_GAUGE,
                              sc->gauge_max > 0 ? sc->gauge / sc->gauge_max : 0.0f);
            menu_scene_signal(msc, vo + EZS_SIG_CLEARED,
                              !sc->failed && !r->stage_failed ? 1.0f : 0.0f);
            menu_scene_text(msc, pl ? EZS_TEXT_P2_GRADE : EZS_TEXT_GRADE,
                            ez2_score_grade_name(sc, grade));
            /* the readout's numbers (SKIN-EDITOR-ROADMAP.md A2) */
            menu_scene_signal(msc, vo + EZS_SIG_KOOLS, (float)sc->counts[EZ2_J_KOOL]);
            menu_scene_signal(msc, vo + EZS_SIG_COOLS, (float)sc->counts[EZ2_J_COOL]);
            menu_scene_signal(msc, vo + EZS_SIG_GOODS, (float)sc->counts[EZ2_J_GOOD]);
            menu_scene_signal(msc, vo + EZS_SIG_MISSES, (float)sc->counts[EZ2_J_MISS]);
            menu_scene_signal(msc, vo + EZS_SIG_FAILS, (float)sc->counts[EZ2_J_FAIL]);
            menu_scene_signal(msc, vo + EZS_SIG_NOTES, (float)notes);
            menu_scene_signal(msc, vo + EZS_SIG_FULL_COMBO,
                              ez2_score_all_combo(sc, notes, r->id.mode >= EZ2_MODE_5RADIO &&
                                                             r->id.mode <= EZ2_MODE_14RADIO)
                                  ? 1.0f : 0.0f);
            menu_scene_signal(msc, vo + EZS_SIG_SEATED, 1.0f);
        }
        {
            long s1 = r->sc.score, s2 = r->sc2.score;
            char rel2[256], pth[2048];

            menu_scene_signal(msc, EZS_SIG_WINNER, !r->duo ? 0.0f : s1 > s2 ? 1.0f
                                                    : s2 > s1 ? 2.0f : 0.0f);
            menu_scene_signal(msc, EZS_SIG_PLACE,
                              r->place >= 0 && r->place < 5 && !r->auto_assist && !r->sc.failed
                                  ? (float)(r->place + 1) : 0.0f);
            menu_scene_signal(msc, EZS_SIG_AUTO, (float)r->auto_assist);
            menu_scene_signal(msc, EZS_SIG_NOTE_ORDER, (float)r->order);
            menu_scene_signal(msc, EZS_SIG_TIER, (float)r->id.tier);
            menu_scene_signal(msc, EZS_SIG_LEVEL, (float)r->level);
            menu_scene_signal(msc, EZS_SIG_STAGE, (float)stage);
            menu_scene_signal(msc, EZS_SIG_ROUNDS, (float)rounds);
            menu_scene_signal(msc, EZS_SIG_MODE, (float)r->id.mode);
            menu_scene_signal(msc, EZS_SIG_VERSION, (float)g_game_version);
            menu_scene_signal(msc, EZS_SIG_CREDIT_SHOWN, 1.0f);
            /* the song's plate and disc as pictures */
            snprintf(rel2, sizeof rel2, SR("system\\SongName\\%s.abm"), art);
            if (user_title_art(art, pth, sizeof pth) ||
                ez2_vfs_resolve(root_for_result, rel2, pth, sizeof pth))
                slot_songname = ezTextureLoad(pth);
            snprintf(rel2, sizeof rel2, SR("system\\resultdisc\\%s.abm"), art);
            if (ez2_usersongs_asset(art, "Disc", pth, sizeof pth) ||
                ez2_vfs_resolve(root_for_result, rel2, pth, sizeof pth))
                slot_disc = ezTextureLoad(pth);
            if (ez2_scene_wants_image(menu_scene_raw(msc), "songname"))
                ez2_scene_image(menu_scene_raw(msc), "songname", slot_songname);
            if (ez2_scene_wants_image(menu_scene_raw(msc), "resultdisc"))
                ez2_scene_image(menu_scene_raw(msc), "resultdisc", slot_disc);
        }
    }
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
     * Rank_Fail voice fires at `f2c48 == f3100` = 155. TWO players go
     * 0 -> 1 -> 4 -> 7 instead: case 1 hands over to case 4 at 0x258 (or on
     * a press past 158) and case 4 - the winner banner - runs its own 0x1e0
     * (480), which is what the port used to wait for the whole screen.
     * Phase 7 then stops the music, plays NextStage (fNextStage on a fail)
     * at once, fades -10 a tick from 255 (26 ticks), and hands over when the
     * fade has bottomed AND that sample is done (SCREEN-AUDIT.md 6.1, 6.2,
     * 6.4). */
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
    /* THE TWO-PLAYER RESULT IS ITS OWN SCREEN, and the ctor @0x451f10 spells
     * it out: `Battle\Battle_Panel.str` (`_PanelR` in the radio family) for
     * the panel, a readout per seated side (`Battle\Battle_%dp.str`), the
     * Battle font set, `Result_Eff_B.str` for the option strip, an all-combo
     * stamp per side, and a WINNER banner - battle_result_1p / _2p / _draw,
     * picked by m451200 @0x451200 comparing the two players' stage column.
     * The PLACE plate is one player's alone (drawResult @0x451b80 calls
     * m450b50 only under `countListA() == 1`), which the recording agrees
     * with. */
    const int duo = r->duo;
    double rate2 = duo ? ez2_score_rate(&r->sc2, r->t2) : 0.0;
    ez2_bga_clip *readout2 = 0, *allcombo2 = 0, *banner = 0;
    /* TWO DIFFICULTIES, the port's: the panel's centre has 1P's figures on the
     * left and 2P's on the right, so each side's level and tag go over their
     * own, in the place of the one pair the screen was made for. */
    const int apart = duo && r->tier2 != r->id.tier;
    EzTexture *side_lv[2] = { 0, 0 }, *side_tag[2] = { 0, 0 }, *side_none = 0;
    EzSound *snd_battle = 0;
    int played_battle = 0;
    /* Which tick the winner banner came up on, or -1 while the page is still
     * the ordinary result. update2 @0x451550's case 1 leaves for case 4 once
     * `f2c48 >= 0x9e` and either a press or `f2c48 >= 0x258`; case 4 leaves
     * for the fade at `f2c48 >= 0x1e0`, or on a press past 0x3c. */
    int battle_from = -1;
    int held = 0;               /* ticks the ADVANCED page kept the screen from going on */
    int up_from = -1, go;       /* the port's own: a new rank colour has a banner after it */
    const char *fsml = duo ? "Battle\\SmlFnt_"
                     : r->id.mode == EZ2_MODE_CV2 ? "CV2\\Font\\CN_"
                                                  : "Font\\SmlFnt_";
    const char *fbig = duo ? "Battle\\BigFnt_"
                     : r->id.mode == EZ2_MODE_CV2 ? "CV2\\Font\\SCF_"
                                                  : "Font\\BigFnt_";
    /* RSongDraw.str carries the song's own plate - cell 1 the title
     * (system\SongName\<key>), 2 the LV plate (Result\Lvfont\LV%02d), 3
     * the disc (system\resultdisc\<key>), 4 the difficulty tag
     * (Result\Diff_Normal/Hard/SHard/Ex) - and Result_Stage.str the stage
     * plate (cell 1: Stage\TT_stage_N, 3 = "Final Stage") with the mode
     * icon (cell 2: ModeIcon\Icon_<mode>). @0x451f10's m_ef0 / m_197c. */
    ez2_bga_clip *songdraw = 0, *stageplate = 0;
    /* Allcombo.str - the "ALL COMBO" stamp at (563,267), which the ctor
     * attaches for every result and drawResult shows on f10 (f24 / f28 per
     * side with two players). The flag is the stage record's MAX COMBO
     * against its note total - GOOD + COOL + KOOL in the radio four - and
     * never CV2's (ez2_score_all_combo). The port tested "no MISS and no
     * FAIL", which is not the same thing once a hold's instalments are in
     * the combo. */
    ez2_bga_clip *allcombo = 0;
    const int radio_fam = r->id.mode >= EZ2_MODE_5RADIO &&
                          r->id.mode <= EZ2_MODE_14RADIO;
    int full_combo = r->id.mode != EZ2_MODE_CV2 &&
                     ez2_score_all_combo(&r->sc, duo ? r->t1 : r->total_notes,
                                         radio_fam);
    int full_combo2 = duo && ez2_score_all_combo(&r->sc2, r->t2, radio_fam);
    EzSound *bgm = 0, *sting = 0;
    /* THE CV2 ALL-COMBO BONUS (GAMEPLAY-AUDIT.md finding 14). The ctor
     * @0x451f10 grades a CV2 stage from the record's KOOL / COOL / GOOD
     * counts against its note total (../../src/resultctor.cpp:1084-1093):
     *
     *     KOOL == notes                 3
     *     KOOL + COOL == notes          2
     *     KOOL + COOL + GOOD == notes   1   (an all-combo of any grade)
     *     otherwise                     0
     *
     * and the bonus is g_gradeCell[grade] - four ints at 0x495880 in the
     * executable's .rdata (resultctor.cpp:160), read from the user's own
     * copy through ez2_exe_read because the repository must not carry them.
     * The same ladder raises f18 / f14 / f10 (:1233-1237), and update2
     * @0x451550 pays at tick 0xaa = 170 when any of the three is up: it sets
     * m_2c3c, and m451180 @0x451180 restarts bonus.wav (stop through slot 5,
     * play through slot 4) and adds the bonus to the PUBLISHED score word
     * m_2c64 that drawPlayers prints - so the score on screen jumps by the
     * bonus at tick 170 and the sound fires with it. The grade also picks the
     * stamp drawResult @0x451b80 stores into the readout's cells 0x2c / 0x2d
     * (resultdraw.cpp:95-120): bonus_%02d_mask.bmp and bonus_%02d.bmp for
     * the grade, cell 0x2c the mask. CV2 has no two-player arm, so this is
     * one player's alone. */
    const int cv2 = r->id.mode == EZ2_MODE_CV2 && !duo;
    int cv2_grade = 0, paid_bonus = 0;
    long cv2_bonus = 0;
    EzTexture *cv2_digit[10] = { 0 };   /* the level's, on the name plate */
    EzSound *snd_bonus = 0;
    /* THE LAYERS update @0x451b80 draws that the port did not (SCREEN-AUDIT
     * .md 6.5): the panel's header in cell 6 (TT_Result_Top_c, _f on a fail,
     * _course in the radio modes), result_grad.bmp at (-5,-1) 645 wide
     * with blend (9,6), ver.str with the game version, the PLACE plate
     * (1psongrank.str, cell 1 = PLACE_1..5 / PLACE_c / PLACE_f, built by
     * m450690 @0x450690 and shown by m450b50 @0x450b50 for one player
     * outside the radio family and CV2) and the option strip Result_Eff.str
     * whose three cells m4512b0 @0x4512b0 refreshes every tick. */
    EzTexture *grad = 0;
    ez2_bga_clip *ver = 0, *songrank = 0, *effstrip = 0;

    {
        char pp[2048];
        char rel[300];
        /* The grade by the chart's own ladder (m42e190 @0x42e190): CV2 is
         * seven steps on (KOOL+COOL)/notes, not the keys' eleven on score. */
        const char *rn = ez2_score_grade_name(
            &r->sc, ez2_score_grade(&r->sc, r->duo ? r->t1 : r->total_notes));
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
                /* TWO PLAYERS TAKE THE BATTLE PANEL, and it is a two-way
                 * ladder of its own (:818) - the radio family's own file,
                 * else the plain one. Neither Catch nor CV2 has a two-player
                 * arm there, because neither is a two-player mode. */
                duo
                    ? ((rm >= EZ2_MODE_5RADIO && rm <= EZ2_MODE_14RADIO)
                           ? SR("system\\Result\\Battle\\Battle_PanelR.str")
                           : SR("system\\Result\\Battle\\Battle_Panel.str"))
                : (rm >= EZ2_MODE_5RADIO && rm <= EZ2_MODE_14RADIO)
                    ? SR("system\\Result\\Result_PanelR.str")
                : (rm == EZ2_MODE_CATCH)
                    ? SR("system\\Result\\CatchResult_Panel.str")
                : (rm == EZ2_MODE_CV2)
                    ? SR("system\\Result\\CV2\\resultUI.str")
                    : SR("system\\Result\\Result_Panel.str");

            if (ez2_vfs_resolve(root_for_result, pn, pp, sizeof pp))
                panel = screen_clip_load(g_spec, pp);
            /* update @0x451b80's first act: `m_ab8.setCell(6, 0, plate)` -
             * texTopF on `g_1b2ea28 == 1`, else texTopC, which the ctor
             * loads as TT_Result_Top_course for modes 6..9 and _c otherwise
             * (resultctor.cpp:580-597). */
            if (panel && r->id.mode != EZ2_MODE_CV2)
                ez2_bga_clip_set_texture(panel, 6, 0,
                    r->sc.failed ? SR("system\\Result\\TT_Result_Top_f.bmp")
                    : course     ? SR("system\\Result\\TT_Result_Top_course.bmp")
                                 : SR("system\\Result\\TT_Result_Top_c.bmp"));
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
                duo                    ? SR("system\\Result\\Battle\\Battle_1p.str")
              : (rm == EZ2_MODE_CATCH) ? SR("system\\Result\\CatchResult_1p.str")
              : (rm == EZ2_MODE_CV2)   ? SR("system\\Result\\CV2\\font\\result_1p.str")
                                       : SR("system\\Result\\result_1p.str");

            if (ez2_vfs_resolve(root_for_result, rd, pp, sizeof pp))
                readout = screen_clip_load(g_spec, pp);
            /* AND ONE PER SEATED SIDE. The ctor's per-player loop attaches
             * `Battle\Battle_%dp.str` for `cur->f8 + 1`, and drawResult
             * @0x451b80 walks the same list drawing every `m_2c[id]` - so
             * the second field's row is a clip of its own, not the first
             * one drawn twice. */
            if (duo &&
                ez2_vfs_resolve(root_for_result,
                                SR("system\\Result\\Battle\\Battle_2p.str"),
                                pp, sizeof pp))
                readout2 = screen_clip_load(g_spec, pp);
        }

        /* The readouts, in the order and at the cells the ctor's 1P keys arm
         * draws them (0x42f2d0's counts, the sink's grade block, the stage
         * record's max combo, rate x10, score). MISS is the global tally
         * @0x1b2e704 in the original, which for one stage is the count. */
        {
            /* The cell bases are the ctor's readout table @0x495770 and they
             * are the SAME for the battle clips - seven four-digit rows from
             * 1, the rate at 31 and the score at 35 - which the original's
             * own two-player result draws exactly (seven SmlFnt rows per
             * side, BigFnt rate and score, the rank at 42/43). Only the art
             * and the positions differ, so one filler serves both. */
            const long notes1 = duo ? r->t1 : r->total_notes;
            /* CV2's four families (0x4532b9..): CN_ the judgements, TF the
             * note count, CO_ the best combo, SCF_ the rate and the score -
             * the very names its readout clip's cells are built with. */
            const char *fnotes = cv2 ? "CV2\\Font\\TF" : fsml;
            const char *fcombo = cv2 ? "CV2\\Font\\CO_" : fsml;

            result_set_number(readout, root_for_result, 1, notes1, fnotes);
            result_set_number(readout, root_for_result, 5, r->sc.counts[EZ2_J_KOOL], fsml);
            result_set_number(readout, root_for_result, 9, r->sc.counts[EZ2_J_COOL], fsml);
            result_set_number(readout, root_for_result, 13, r->sc.counts[EZ2_J_GOOD], fsml);
            result_set_number(readout, root_for_result, 17, r->sc.counts[EZ2_J_FAIL], fsml);
            result_set_number(readout, root_for_result, 21, r->sc.counts[EZ2_J_MISS], fsml);
            result_set_number(readout, root_for_result, 25, r->sc.max_combo, fcombo);
            result_set_number(readout, root_for_result, 31, (long)(rate * 10.0), fbig);
            result_set_number(readout, root_for_result, 35, r->sc.score, fbig);
        }
        if (readout2) {
            result_set_number(readout2, root_for_result, 1, r->t2, fsml);
            result_set_number(readout2, root_for_result, 5, r->sc2.counts[EZ2_J_KOOL], fsml);
            result_set_number(readout2, root_for_result, 9, r->sc2.counts[EZ2_J_COOL], fsml);
            result_set_number(readout2, root_for_result, 13, r->sc2.counts[EZ2_J_GOOD], fsml);
            result_set_number(readout2, root_for_result, 17, r->sc2.counts[EZ2_J_FAIL], fsml);
            result_set_number(readout2, root_for_result, 21, r->sc2.counts[EZ2_J_MISS], fsml);
            result_set_number(readout2, root_for_result, 25, r->sc2.max_combo, fsml);
            result_set_number(readout2, root_for_result, 31, (long)(rate2 * 10.0), fbig);
            result_set_number(readout2, root_for_result, 35, r->sc2.score, fbig);
        }

        /* The all-combo stamp is per SIDE with two players - drawResult's
         * `if (f24 == 1) m_1db4; if (f28 == 1) m_1fd0` over the pair the
         * ctor loads as Battle\1p_Allcombo.str and 2p_Allcombo.str. */
        if (full_combo &&
            ez2_vfs_resolve(root_for_result,
                            duo ? SR("system\\Result\\Battle\\1p_Allcombo.str")
                                : SR("system\\Result\\Allcombo.str"),
                            pp, sizeof pp))
            allcombo = screen_clip_load(g_spec, pp);
        if (full_combo2 &&
            ez2_vfs_resolve(root_for_result,
                            SR("system\\Result\\Battle\\2p_Allcombo.str"),
                            pp, sizeof pp))
            allcombo2 = screen_clip_load(g_spec, pp);
        if (cv2) {
            const long notes = r->total_notes;
            const long kool = r->sc.counts[EZ2_J_KOOL];
            const long cool = r->sc.counts[EZ2_J_COOL];
            const long good = r->sc.counts[EZ2_J_GOOD];
            unsigned char tbl[16];

            if (notes > 0 && kool == notes)
                cv2_grade = 3;
            else if (notes > 0 && kool + cool == notes)
                cv2_grade = 2;
            else
                cv2_grade = notes > 0 && kool + cool + good == notes;
            snprintf(rel, sizeof rel, SR("system\\result\\cv2\\bonus_%02d_mask.bmp"),
                     cv2_grade);
            ez2_bga_clip_set_texture(readout, 0x2c, 0, rel);
            snprintf(rel, sizeof rel, SR("system\\result\\cv2\\bonus_%02d.bmp"),
                     cv2_grade);
            ez2_bga_clip_set_texture(readout, 0x2d, 0, rel);
            if (cv2_grade > 0 && g_game_exe &&
                ez2_exe_read(g_game_exe, 0x495880ul, tbl, sizeof tbl) == 0) {
                const unsigned char *b = tbl + cv2_grade * 4;

                cv2_bonus = (long)((unsigned long)b[0] | ((unsigned long)b[1] << 8) |
                                   ((unsigned long)b[2] << 16) |
                                   ((unsigned long)b[3] << 24));
                /* The ctor asks for bonus.wav; the tree ships bonus.ssf,
                 * the same spelling gap result_bgm has below. */
                if (ez2_vfs_resolve(root_for_result, SR("system\\Result\\bonus.wav"),
                                    pp, sizeof pp) ||
                    ez2_vfs_resolve(root_for_result, SR("system\\Result\\bonus.ssf"),
                                    pp, sizeof pp))
                    snd_bonus = ezSoundLoad(pp);
            }
        }
        /* THE WINNER BANNER. m451200 @0x451200 compares the two players'
         * stage column and records the winner's id, or -1 on a tie; the ctor
         * attaches battle_result_1p / _2p / _draw accordingly, drawResult
         * shows it only from phase 4 (`if (f2c40 >= 4 && g_modeIndex != 1)`),
         * and case 4 fires BattleMessage when the clip reaches frame 0x19. */
        if (duo) {
            const char *bn = r->sc.score > r->sc2.score
                                 ? SR("system\\Result\\battle_result_1p.str")
                           : r->sc2.score > r->sc.score
                                 ? SR("system\\Result\\battle_result_2p.str")
                                 : SR("system\\Result\\battle_result_draw.str");

            if (ez2_vfs_resolve(root_for_result, bn, pp, sizeof pp))
                banner = screen_clip_load(g_spec, pp);
            if (ez2_vfs_resolve(root_for_result,
                                SR("system\\Result\\BattleMessage.ssf"),
                                pp, sizeof pp))
                snd_battle = ezSoundLoad(pp);
        }
        grad = screen_texture_load(g_spec, SR("system\\result\\result_grad.bmp"));
        /* ver.str, as the title builds it (ctor @0x451f10:340-365): the
         * ten common\ver_%d glyphs into cells 2, 4, 5 (and 1 over 999). */
        /* CV2 has none: update draws it under `g_1b2eb6c == 0`. */
        if (!cv2 &&
            ez2_vfs_resolve(root_for_result,
                            g_game_version > 999
                                ? SR("system\\title\\common\\ver_over.str")
                                : SR("system\\title\\common\\ver.str"),
                            pp, sizeof pp))
            ver = screen_clip_load(g_spec, pp);
        if (ver) {
            static const int cell[4] = { 1, 2, 4, 5 };
            int digit[4], q;

            digit[0] = g_game_version / 1000 % 10;
            digit[1] = g_game_version / 100 % 10;
            digit[2] = g_game_version / 10 % 10;
            digit[3] = g_game_version % 10;
            for (q = (g_game_version > 999) ? 0 : 1; q < 4; q++) {
                snprintf(rel, sizeof rel,
                         SR("system\\title\\common\\ver_%d.bmp"), digit[q]);
                ez2_bga_clip_set_texture(ver, cell[q], 0, rel);
            }
        }
        /* The PLACE plate. m450690: with `g_1b2ea28 == 1` PLACE_f; else
         * PLACE_<place+1> when the score placed and no auto-assist
         * (`g_1b5f178 < 1`), PLACE_c otherwise. EZ2Catch reads its own
         * 1psongrank_c.str. Names and the other four scores are never
         * shown - the port's TOP FIVE table was its own. */
        /* AND IT IS ONE PLAYER'S ALONE: drawResult @0x451b80 reaches
         * m450b50 inside `if (countListA() == 1)`, and the original's own
         * two-player result draws no PLACE plate at all. */
        if (!duo && !course && r->id.mode != EZ2_MODE_CV2 &&
            ez2_vfs_resolve(root_for_result,
                            r->id.mode == EZ2_MODE_CATCH
                                ? SR("system\\Result\\1psongrank_c.str")
                                : SR("system\\Result\\1psongrank.str"),
                            pp, sizeof pp))
            songrank = screen_clip_load(g_spec, pp);
        if (songrank) {
            if (r->sc.failed)
                snprintf(rel, sizeof rel, SR("system\\result\\PLACE_f.bmp"));
            else if (r->place >= 0 && r->place < 5 && !r->auto_assist)
                snprintf(rel, sizeof rel, SR("system\\result\\PLACE_%u.bmp"),
                         (unsigned)r->place + 1);
            else
                snprintf(rel, sizeof rel, SR("system\\result\\PLACE_c.bmp"));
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
            ez2_vfs_resolve(root_for_result,
                            duo ? SR("system\\Result\\Result_Eff_B.str")
                                : SR("system\\Result\\Result_Eff.str"),
                            pp, sizeof pp))
            effstrip = screen_clip_load(g_spec, pp);
        if (effstrip) {
            static const char *const kOrderIcon[11] = {
                "RANDOM_OFF", "RANDOM", "SRANDOM", "PS", "FR", "MRANDOM",
                "HRANDOM", "MIRROR", "MIRROR_A", "KEY", "SP"
            };
            int oi = (r->order >= 0 && r->order < 11) ? r->order : 0;

            snprintf(rel, sizeof rel,
                     SR("System\\Result\\Effector\\EFFECTOR_%s.bmp"), kOrderIcon[oi]);
            ez2_bga_clip_set_texture(effstrip, 1, 0, rel);
            ez2_bga_clip_set_texture(effstrip, 2, 0,
                SR("System\\Result\\Effector\\EFFECTOR_FADEOUT_OFF.bmp"));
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
                         SR("System\\Result\\Effector\\EFFECTOR_%s.bmp"), nm);
                ez2_bga_clip_set_texture(effstrip, 3, 0, rel);
            }
        }
        /* count.wav (the tree's count.ssf and result_count.ssf) is created
         * by the ctor and never played - only stopped in the dtor @0x450ce0;
         * the port used to play it at frame 76 and result_rank at 120,
         * neither of which the game does. The one voice is Rank / Rank_Fail
         * at tick 155, then NextStage / fNextStage on the way out. */
        if (ez2_vfs_resolve(root_for_result,
                            cv2 ? SR("system\\CV2Mix\\common\\decide.ssf")
                            : r->sc.failed ? SR("system\\Result\\fNextStage.ssf")
                                         : SR("system\\Result\\NextStage.ssf"),
                            pp, sizeof pp))
            snd_next = ezSoundLoad(pp);
        /* AND THE SONG PLATE HAS A TWO-PLAYER FILE OF ITS OWN - the ctor's
         * ladder at :425 is CV2\nametag.str, RSongDraw.str for one player,
         * RSongDraw_b.str for two. Same cells, twelve pixels left and eight
         * up, which is exactly what the recording showed the port drawing
         * late. */
        /* A COURSE HAS A PAIR OF ITS OWN (0x452531): the title sits thirty
         * pixels right, the level plate is parked off the screen, and cell 4
         * is the course's name under the title instead of the difficulty.
         * The port drew the keys clip, so a course song wore "NM MIX" and a
         * level. */
        if (ez2_vfs_resolve(root_for_result,
                            cv2 ? SR("system\\Result\\CV2\\nametag.str")
                            : course ? (duo ? SR("system\\RSname\\RSongDraw_B_R.str")
                                          : SR("system\\RSname\\RSongDraw_R.str"))
                            : duo ? SR("system\\RSname\\RSongDraw_b.str")
                                  : SR("system\\RSname\\RSongDraw.str"),
                            pp, sizeof pp))
            songdraw = screen_clip_load(g_spec, pp);
        if (songdraw && cv2) {
            /* Its one cell is the name, by CV2's own key (select.c,
             * strip_variant); the level is drawStageNumber's, below. */
            char key[sizeof r->id.song];

            snprintf(key, sizeof key, "%s", r->id.song);
            strip_variant(key);
            snprintf(rel, sizeof rel, SR("system\\CV2Mix\\SongName\\%s.bmp"), key);
            ez2_bga_clip_set_texture(songdraw, 1, 0, rel);
            for (k = 0; k < 10; k++) {
                snprintf(rel, sizeof rel,
                         SR("system\\CV2Mix\\modeselect\\Lvfont\\lv_%02d.bmp"), (int)k);
                cv2_digit[k] = ezTextureLoad(rel);
            }
        } else if (songdraw) {
            static const char *const kDiff[] = { "Normal", "Hard", "SHard", "Ex" };
            int d = (int)r->id.tier;

            snprintf(rel, sizeof rel, SR("system\\SongName\\%s.abm"), art);
            if (user_title_art(art, pp, sizeof pp) ||
                ez2_vfs_resolve(root_for_result, rel, pp, sizeof pp))
                ez2_bga_clip_set_texture(songdraw, 1, 0, pp);
            for (k = 0; apart && k < 2; k++) {
                const int lv = k ? r->level2 : r->level, t = k ? (int)r->tier2 : d;

                snprintf(rel, sizeof rel, SR("system\\Result\\Lvfont\\LV%02d.abm"),
                         lv >= 0 && lv < 100 ? lv : 0);
                side_lv[k] = screen_texture_load(g_spec, rel);
                if (t >= 0 && t < 4) {
                    snprintf(rel, sizeof rel, SR("system\\Result\\Diff_%s.abm"), kDiff[t]);
                    side_tag[k] = screen_texture_load(g_spec, rel);
                }
            }
            snprintf(rel, sizeof rel, SR("system\\Result\\Lvfont\\LV%02d.abm"),
                     r->level >= 0 && r->level < 100 ? r->level : 0);
            if (apart) {                    /* the clip has pictures of its own there */
                static const unsigned char none[4] = { 0, 0, 0, 0 };

                side_none = ezTextureFromPixels(none, 1, 1);
                ez2_bga_clip_set_texture_ref(songdraw, 2, 0, side_none);
                ez2_bga_clip_set_texture_ref(songdraw, 4, 0, side_none);
            } else if (ez2_vfs_resolve(root_for_result, rel, pp, sizeof pp))
                ez2_bga_clip_set_texture(songdraw, 2, 0, pp);
            snprintf(rel, sizeof rel, SR("system\\resultdisc\\%s.abm"), art);
            if (ez2_usersongs_asset(art, "Disc", pp, sizeof pp) ||
                ez2_vfs_resolve(root_for_result, rel, pp, sizeof pp))
                ez2_bga_clip_set_texture(songdraw, 3, 0, pp);
            /* Cell 4: the course's tag, Channel_Tag\<family>\<channel>
             * (0x452827, mode 6 from `5Radio`), else the difficulty. */
            if (course) {
                snprintf(rel, sizeof rel, SR("System\\Channel_Tag\\%s\\%s.bmp"),
                         radio_family(r->id.mode), r->channel);
                if (r->channel[0])
                    ez2_bga_clip_set_texture(songdraw, 4, 0, rel);
            } else
            if (d >= 0 && d < 4 && !apart) {
                snprintf(rel, sizeof rel, SR("system\\Result\\Diff_%s.abm"), kDiff[d]);
                if (ez2_vfs_resolve(root_for_result, rel, pp, sizeof pp))
                    ez2_bga_clip_set_texture(songdraw, 4, 0, pp);
            }
        }
        if (ez2_vfs_resolve(root_for_result,
                            cv2 ? SR("system\\Result\\CV2\\Stage\\stage.str")
                                : SR("system\\Result\\Stage\\Result_Stage.str"),
                            pp, sizeof pp))
            stageplate = screen_clip_load(g_spec, pp);
        if (stageplate && cv2) {
            int idx = stage < 1 ? 0 : stage > 3 ? 2 : stage - 1;

            snprintf(rel, sizeof rel,
                     SR("system\\Result\\CV2\\Stage\\stage_%02d_mask.bmp"), idx);
            ez2_bga_clip_set_texture(stageplate, 1, 0, rel);
            snprintf(rel, sizeof rel,
                     SR("system\\Result\\CV2\\Stage\\stage_%02d.bmp"), idx);
            ez2_bga_clip_set_texture(stageplate, 2, 0, rel);
        } else if (stageplate) {
            /* The ctor picks plate 3 ("Final Stage") for the session's last
             * stage and the stage index otherwise. */
            int idx = (rounds > 0 && stage >= rounds) ? 3 : stage - 1;

            if (idx < 0) idx = 0;
            if (idx > 3) idx = 3;
            snprintf(rel, sizeof rel, SR("system\\Result\\Stage\\TT_stage_%d.abm"), idx);
            if (ez2_vfs_resolve(root_for_result, rel, pp, sizeof pp))
                ez2_bga_clip_set_texture(stageplate, 1, 0, pp);
            /* Cell 2 IS the mode icon. The ctor @0x451f10 seeds it with
             * ttStage[0] (`if (g_1b2eb6c == 0) m_197c.setCell(2, 0, ...)`)
             * and the reconstructed code never showed the icon at +0x2ad8
             * being set - but the running original draws
             * System\Result\ModeIcon\Icon_<mode> at 499.5..627.5 x
             * 23.5..55.5 on every keys result (tools/oracle, 2026-09-08:
             * "5K ONLY" on a 5KeyMix result, icon_rubymix on Ruby's), where
             * this drew a second "1st Stage". CV2 has its own clip, above. */
            {
                snprintf(rel, sizeof rel, SR("system\\Result\\ModeIcon\\Icon_%s.abm"),
                         ez2_mode_name(r->id.mode));
                if (ez2_vfs_resolve(root_for_result, rel, pp, sizeof pp))
                    ez2_bga_clip_set_texture(stageplate, 2, 0, pp);
            }
        }

        /* The grade stamp is the game's own art: the ctor's path table
         * @0x4ae1f8 names `Rank\rank_<grade>.bmp` (f, e, d, c, b, a, s,
         * s1..s4) and its `_m` twin, set into the clip's cells 43 and 42
         * (the ctor's g_songCellA/B @0x495870/0x495878). */
        for (k = 0; rn[k] && k < sizeof low - 1; k++)
            low[k] = (char)((rn[k] >= 'A' && rn[k] <= 'Z') ? rn[k] + 32 : rn[k]);
        low[k] = 0;
        if (rn[0] != '?' && readout) {
            snprintf(rel, sizeof rel,
                     cv2 ? SR("system\\Result\\CV2\\Font\\rank_%s.abm")
                         : SR("system\\Result\\Rank\\rank_%s.abm"), low);
            if (ez2_vfs_resolve(root_for_result, rel, pp, sizeof pp))
                ez2_bga_clip_set_texture(readout, 43, 0, pp);
            snprintf(rel, sizeof rel,
                     cv2 ? SR("system\\Result\\CV2\\Font\\rank_%s_mask.abm")
                         : SR("system\\Result\\Rank\\rank_%s_m.abm"), low);
            if (ez2_vfs_resolve(root_for_result, rel, pp, sizeof pp))
                ez2_bga_clip_set_texture(readout, 42, 0, pp);
        }
        /* And the second side's own grade into its own clip's pair. */
        if (readout2) {
            const char *rn2 = ez2_score_grade_name(
                &r->sc2, ez2_score_grade(&r->sc2, r->t2));
            char low2[8];
            size_t k2;

            for (k2 = 0; rn2[k2] && k2 < sizeof low2 - 1; k2++)
                low2[k2] = (char)((rn2[k2] >= 'A' && rn2[k2] <= 'Z')
                                      ? rn2[k2] + 32 : rn2[k2]);
            low2[k2] = 0;
            if (rn2[0] != '?') {
                snprintf(rel, sizeof rel,
                         SR("system\\Result\\Rank\\rank_%s.abm"), low2);
                if (ez2_vfs_resolve(root_for_result, rel, pp, sizeof pp))
                    ez2_bga_clip_set_texture(readout2, 43, 0, pp);
                snprintf(rel, sizeof rel,
                         SR("system\\Result\\Rank\\rank_%s_m.abm"), low2);
                if (ez2_vfs_resolve(root_for_result, rel, pp, sizeof pp))
                    ez2_bga_clip_set_texture(readout2, 42, 0, pp);
            }
        }

        /* AND CV2 BRINGS ITS OWN BACKDROP, WITH NO MOVIE. The ctor's 1P
         * clear arm (../../src/resultctor.cpp:684): the radio modes take
         * coursebg.str, CV2 takes CV2\bg\resultbg.str and loads NO .spv,
         * and everything else takes BG.str. Both of the other two play
         * bg\Result_bg.spv behind their clip; CV2's arm simply does not,
         * which is why the movie is conditional here. EZ2Catch is not
         * special-cased for the background - only for the panel. */
        if (r->id.mode != EZ2_MODE_CV2 &&
            ez2_vfs_resolve(root_for_result, SR("system\\Result\\bg\\Result_bg.spv"),
                            pp, sizeof pp))
            bgvid = ez2_bga_video_open(pp);
        if (ez2_vfs_resolve(root_for_result,
                            r->sc.failed
                                ? SR("system\\Result\\bg_GameOver.str")
                            : (r->id.mode == EZ2_MODE_CV2)
                                ? SR("system\\Result\\CV2\\bg\\resultbg.str")
                            : ((r->id.mode >= EZ2_MODE_5RADIO && r->id.mode <= EZ2_MODE_14RADIO)
                                   ? SR("system\\Result\\coursebg.str")
                                   : SR("system\\Result\\BG.str")),
                            pp, sizeof pp))
            bgclip = screen_clip_load(g_spec, pp);
        if (ez2_vfs_resolve(root_for_result, SR("system\\Result\\result_bgm.wav"),
                            pp, sizeof pp) ||
            ez2_vfs_resolve(root_for_result, SR("system\\Result\\result_bgm.ssf"),
                            pp, sizeof pp))
            bgm = ezSoundLoad(pp);
        if (ez2_vfs_resolve(root_for_result,
                            cv2 ? (r->sc.failed ? SR("system\\Result\\Rank.ssf")
                                                : SR("system\\Result\\CV2\\Rank.ssf"))
                            : r->sc.failed ? SR("system\\Result\\Rank_Fail.ssf")
                                         : SR("system\\Result\\Rank.ssf"),
                            pp, sizeof pp))
            sting = ezSoundLoad(pp);
        /* result_bgm plays from the ctor (`t4(0)`) only when the stage was
         * not failed (`g_1b2ea28 == 0`), and never under CV2; the sting waits
         * for tick 155. */
        if (bgm && !r->sc.failed && !cv2)
            ezSoundPlay(bgm, 1);
    }

    /* EVERY CELL BEFORE THE FIRST PICTURE. A clip fills in one a frame as it
     * plays, and the version number's forty lasted until the next select's
     * pictures had taken the place of its own (frame 40, below): the last came
     * from the disk, a stop of three refreshes just before the first numbers. */
    {
        ez2_bga_clip *all[] = { bgclip, panel, songdraw, ver, readout, readout2, songrank,
                                effstrip, allcombo, allcombo2, stageplate, banner };
        size_t q;

        for (q = 0; q < sizeof all / sizeof all[0]; q++)
            if (all[q])
                ez2_bga_clip_load_all(all[q]);
    }

    rankbar_open(g_spec, duo);
    advanced_open(g_spec, msc && menu_scene_is_skin(msc) ? 0 : r);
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

        if (frames == 40)               /* settled: the next stage's select, meanwhile */
            warm_song_select(root_for_result, r->id.mode_name);
        /* Phase 7's hand-over: the fade bottomed AND NextStage done - or
         * handed on, to sound over what comes next (mode_lead_carry). */
        if (snd_next && fd.leave_at >= 0 && !next_pending && fade_gone(&fd, frames) &&
            mode_lead_carry(snd_next))
            snd_next = 0;
        if ((fade_gone(&fd, frames) && !next_pending &&
             !(snd_next && ezSoundPlaying(snd_next))) ||
            (frame_limit >= 0 && frames >= frame_limit)) {
            menu_scene_close(msc);
            if (slot_songname) ezTextureFree(slot_songname);
            if (slot_disc) ezTextureFree(slot_disc);
            ez2_bga_video_free(bgvid);
            ez2_bga_clip_free(bgclip);
            ez2_bga_clip_free(panel);
            ez2_bga_clip_free(readout);
            for (int q = 0; q < 2; q++) {
                ezTextureFree(side_lv[q]);
                ezTextureFree(side_tag[q]);
            }
            ez2_bga_clip_free(readout2);
            ez2_bga_clip_free(allcombo2);
            ez2_bga_clip_free(banner);
            if (snd_battle) { ezSoundStop(snd_battle); ezSoundFree(snd_battle); }
            ez2_bga_clip_free(songdraw);
            ezTextureFree(side_none);
            for (int q = 0; q < 10; q++)
                if (cv2_digit[q]) ezTextureFree(cv2_digit[q]);
            ez2_bga_clip_free(stageplate);
            ez2_bga_clip_free(allcombo);
            ez2_bga_clip_free(ver);
            ez2_bga_clip_free(songrank);
            ez2_bga_clip_free(effstrip);
            if (grad) ezTextureFree(grad);
            if (bgm) { ezSoundStop(bgm); ezSoundFree(bgm); }
            if (sting) ezSoundFree(sting);
            if (snd_bonus) { ezSoundStop(snd_bonus); ezSoundFree(snd_bonus); }
            if (snd_next) { ezSoundStop(snd_next); ezSoundFree(snd_next); }
            rankbar_close();
            advanced_close();
            return 1;
        }

        if (msc) {
            menu_scene_signal(msc, EZS_SIG_LEAVING, fd.leave_at >= 0 ? 1.0f : 0.0f);
            menu_scene_signal(msc, EZS_SIG_BANNER, battle_from >= 0 ? 1.0f : 0.0f);
            menu_scene_signal(msc, EZS_SIG_BONUS_GRADE, (float)cv2_grade);
            menu_scene_signal(msc, EZS_SIG_BONUS, paid_bonus ? (float)cv2_bonus : 0.0f);
            if (frames == 155)
                menu_scene_event(msc, EZS_HIT_RANK_STING);
            if (paid_bonus == 1 && frames == 171)
                menu_scene_event(msc, EZS_HIT_BONUS_PAID);
            if (menu_scene_is_skin(msc))
                menu_scene_movie(msc, "movie.system/result/bg/result_bg.spv", bgvid, frames / 60.0);
            {
                /* THE DECK (the arm below): a white key of either panel goes
                 * on - two players through the banner first - from tick
                 * 0x9e until the screen leaves */
                DeckHints dh;
                int side, on = frames >= 0x9e && fd.leave_at < 0 &&
                               (up_from >= 0 ? frames - up_from >= RANKUP_PRESS
                                             : !duo || battle_from < 0 || frames - battle_from >= 0x3c);

                deck_hints_clear(&dh);
                for (side = 0; on && side < 2; side++)
                    dh.side[side][DECK_KEY1] = dh.side[side][DECK_KEY1 + 2] =
                        dh.side[side][DECK_KEY1 + 4] = EZS_ACT_NEXT;
                menu_scene_deck(msc, &dh);
            }
        }
        /* THE SCREEN'S TICKS, before either face draws: a skinned frame
         * jumps past the classic drawing, and it once jumped past these too -
         * no Rank voice, and NextStage never played, so `next_pending` held
         * the hand-over above shut and a themed result sat in its way out
         * for ever (the owner, 2026-10-03). */
        if (sting && !played_sting && frames >= 155) {
            ezSoundPlay(sting, 0);
            played_sting = 1;
        }
        /* Tick 0xaa: the bonus is paid into the score on screen, once. */
        if (cv2 && cv2_grade > 0 && cv2_bonus > 0 && !paid_bonus &&
            frames >= 170) {
            paid_bonus = 1;
            result_set_number(readout, root_for_result, 35,
                              r->sc.score + cv2_bonus, fbig);
            if (snd_bonus) {
                ezSoundStop(snd_bonus);
                ezSoundPlay(snd_bonus, 0);
            }
            printf("result: cv2 grade %d, bonus paid at tick %d\n",
                   cv2_grade, frames);
        }
        /* Phase 7's first tick: the music stops (m_28e0) and NextStage starts,
         * over the Rank voice if that still sounds - case 7 asks only the two
         * NextStage voices whether they are busy. The port waited for Rank
         * first, which on an early key was two more seconds of black. */
        if (next_pending) {
            if (bgm)
                ezSoundStop(bgm);
            if (snd_next)
                ezSoundPlay(snd_next, 0);
            next_pending = 0;
        }
        /* BattleMessage, when the winner banner reaches its frame 0x19 (case
         * 4's `if (m_110c.f8 == 0x19)`; the banner is drawn below). */
        if (banner && battle_from >= 0 && !played_battle &&
            frames - battle_from >= 0x19) {
            played_battle = 1;
            if (snd_battle)
                ezSoundPlay(snd_battle, 0);
        }
        ezBeginFrame();
        fill_screen(0xff101018);
        if (menu_skin_draw(msc))
            goto result_skinned;
        /* update @0x451b80's order: the movie, result_grad, BG.str, the
         * panel, RSongDraw, ver.str, the numbers (drawPlayers), the stage
         * number (drawStageNumber - CV2 only: m_digits is loaded in the CV2
         * arm alone, resultctor.cpp:449-455, so outside CV2 it draws
         * nothing), the readout, the PLACE plate, the option strip,
         * AllCombo, the stage plate, then the fade. */
        if (!menu_scene_draw(msc)) {
            ezPushAnchor(g_bg_anchor);
            if (bgvid)
                ez2_bga_video_draw(bgvid, frames / 60.0);
            ezPopAnchor();
            if (grad) {
                int gw = 0, gh = 0;

                ezTextureSize(grad, &gw, &gh);
                ezSetCombiner(0);
                ezSetBlend(9, 6);
                draw_texture_wide(grad, -5.0f, -1.0f, 645.0f, (float)gh, 0xffffffff, 0);
                ezSetBlend(5, 6);
            }
            ezPushAnchor(g_bg_anchor);
            if (bgclip && ez2_bga_clip_frames(bgclip) > 0)
                ez2_bga_clip_draw(bgclip, frames % ez2_bga_clip_period(bgclip));
            ezPopAnchor();
        }   /* the backdrop, unless the theme's scene drew */
        if (advanced_on())
            goto result_turned;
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
            /* CV2's clip parks a second plate (tag01) left of the 640 it was
             * made for, and the battle's parks the disc there: a wide canvas
             * would show them. */
            if (cv2 || duo) {
                int cw, ch;

                ezGetCanvas(&cw, &ch);
                ezSetClipRect((cw - SCREEN_W) / 2, 0, SCREEN_W, ch);
            }
            ez2_bga_clip_draw(songdraw, fr);
            if (cv2 || duo)
                ezClearClip();
        }
        if (apart && frames >= SIDES_AT) {
            const unsigned a = frames - SIDES_AT >= 15 ? 255u
                             : (unsigned)(frames - SIDES_AT) * 17u;
            const unsigned lit = 0xff000000u | a << 16 | a << 8 | a;

            ezFillRect(386, 157, 20, 16, (a << 24) | 0x131214u);   /* the panel's own "LV" */
            ezSetBlend(2, 2);               /* added: the colour is the fade */
            for (int q = 0; q < 2; q++) {
                if (side_lv[q])
                    draw_texture(side_lv[q], q ? 379.0f : 229.0f, 148.0f, 32.0f, 32.0f,
                                 lit);
                if (side_tag[q])
                    draw_texture(side_tag[q], q ? 324.0f : 242.0f, 156.0f, 64.0f, 16.0f,
                                 lit);
            }
            ezSetBlend(5, 6);
        }
        if (ver && ez2_bga_clip_frames(ver) > 0)
            ez2_bga_clip_draw(ver, frames % ez2_bga_clip_period(ver));
        /* drawStageNumber @0x450ef0: the LEVEL, additive, in the name plate. */
        if (cv2 && r->level >= 0) {
            int lv = r->level % 100;

            ezSetBlend(2, 2);
            if (lv < 10)
                draw_texture(cv2_digit[lv], 372.0f, 373.0f, 0.0f, 0.0f, 0xffffffff);
            else {
                draw_texture(cv2_digit[lv / 10], 367.0f, 373.0f, 0.0f, 0.0f, 0xffffffff);
                draw_texture(cv2_digit[lv % 10], 377.0f, 373.0f, 0.0f, 0.0f, 0xffffffff);
            }
            ezSetBlend(5, 6);
        }
        if (readout && ez2_bga_clip_frames(readout) > 0) {
            int n = ez2_bga_clip_frames(readout);
            ez2_bga_clip_draw(readout, frames < n ? frames : n - 1);
        }
        /* The second side's row, straight after the first - drawResult
         * @0x451b80 walks the seated list and draws each `m_2c[id]`. */
        if (readout2 && ez2_bga_clip_frames(readout2) > 0) {
            int n = ez2_bga_clip_frames(readout2);
            ez2_bga_clip_draw(readout2, frames < n ? frames : n - 1);
        }
        if (songrank && ez2_bga_clip_frames(songrank) > 0)
            ez2_bga_clip_draw(songrank, frames % ez2_bga_clip_period(songrank));
        rankbar_draw(frames, duo);
        if (effstrip && ez2_bga_clip_frames(effstrip) > 0) {
            int n = ez2_bga_clip_frames(effstrip);
            int fr = frames;

            /* Case 4 loops it: `if (m_89c.isDone()) m_89c.seek(0x78)`. */
            if (fr >= n)
                fr = (battle_from >= 0 && n > 0x78)
                         ? 0x78 + (fr - n) % (n - 0x78) : n - 1;
            ez2_bga_clip_draw(effstrip, fr);
        }
        if (allcombo && ez2_bga_clip_frames(allcombo) > 0) {
            /* AllCombo.str is attached with loop = 1 (ctor @0x451f10). */
            int n = ez2_bga_clip_frames(allcombo);
            ez2_bga_clip_draw(allcombo, frames % n);
        }
        if (allcombo2 && ez2_bga_clip_frames(allcombo2) > 0) {
            int n = ez2_bga_clip_frames(allcombo2);
            ez2_bga_clip_draw(allcombo2, frames % n);
        }
result_turned:
        advanced_draw(battle_from >= 0 || up_from >= 0 || fd.leave_at >= 0 ? 0 : frames - 0x9e);
        /* THE WINNER BANNER, from phase 4 on and over everything but the
         * option strip and the stage plate (its voice is above). */
        if (banner && battle_from >= 0 && ez2_bga_clip_frames(banner) > 0) {
            int n = ez2_bga_clip_frames(banner);
            int bf = frames - battle_from;

            /* IT ENDS RATHER THAN HOLDING, and its last frame is held one
             * tick longer than the clip is long: measured, the original
             * draws battle_rback1 over the result's frames 600..1099 - five
             * hundred of them against the clip's 499 - and then nothing at
             * all, where a clamped last frame kept the port drawing it to
             * the end of the screen. */
            /* the rank's banner takes the light over while the winner's word leaves */
            if (up_from >= 0)
                bf = frames - up_from < 20 ? 0x1df + frames - up_from : n + 1;
            if (bf <= n)
                draw_clip_wide(banner, bf < n ? bf : n - 1);
        }
        if (up_from >= 0) {
            rankbar_draw_up(frames - up_from, duo, banner != 0);
            if (frames - up_from == 25 && sting)
                ezSoundPlay(sting, 0);
        }
        if (stageplate && ez2_bga_clip_frames(stageplate) > 0) {
            int n = ez2_bga_clip_frames(stageplate);
            ez2_bga_clip_draw(stageplate, frames < n ? frames : n - 1);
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
                     ez2_score_grade_name(&r->sc, ez2_score_grade(
                         &r->sc, r->duo ? r->t1 : r->total_notes)));
            ezDrawText(24, y + 40, line, 0xffffffff);
        }
        /* No 2P text stand-in: the battle result is its own set of clips
         * (Battle_Panel, Battle_1p/2p, battle_result_1p/2p/draw) and it is
         * drawn above. */
        /* No "STAGE FAILED", no TOP FIVE table, no footer: the original
         * draws no free text on this screen (SCREEN-AUDIT.md 6.6) - the
         * fail is the header plate and PLACE_f, the place is one plate. */
        credit_plate_draw(root_for_result);
result_skinned:
        draw_fade(fade_level(&fd, frames));
        ezEndFrame();
        take_shot(shot);          /* --screen result --shot FILE --shot-skip N: any frame */
        if (frame_limit > 0 && frames == frame_limit - 1)
            take_shot(shot);
        ezPresent();
        frames++;

        go = 0;
        nev = menu_events(ev, 32, TT_NONE);
        for (i = 0; i < nev; i++) {
            /* m419780 @0x419780: a seated side's keys 1/3/5 (0x0a/0x0c/0x0e,
             * P2 0x12/0x14/0x16) or cabinet slot 0, and case 1 reads it
             * only from tick 158 (`f2c48 >= 0x9e`). */
            int ch = ev[i].channel;
            int confirm = ch == EZ_IN_KEY1 || ch == EZ_IN_KEY3 ||
                          ch == EZ_IN_KEY5 || ch == EZ_IN_P2_KEY1 ||
                          ch == EZ_IN_P2_KEY3 || ch == EZ_IN_P2_KEY5;

            /* THE PORT'S OWN: a black key, which had no use here, turns the
             * panel over (advanced.c) and back. */
            if (ev[i].down && (ch == EZ_IN_KEY2 || ch == EZ_IN_KEY4 || ch == EZ_IN_P2_KEY2 || ch == EZ_IN_P2_KEY4) &&
                frames >= 0x9e && battle_from < 0 && up_from < 0 && fd.leave_at < 0)
                advanced_turn(!advanced_on());
            if (!ev[i].down || !confirm)
                continue;
            /* TWO PLAYERS GO THROUGH THE BANNER, not straight to the fade.
             * Case 1's 2P arm leaves for case 4 - it does not end the
             * screen - and case 4 is what ends it: `if (m419780() == 0 ||
             * f2c48 < 0x3c) { if (f2c48 >= 0x1e0) f2c40 = 7; } else f2c40 =
             * 7`, so a press past sixty ticks ends it and otherwise it runs
             * its 480. */
            if (up_from >= 0) {
                if (frames - up_from >= RANKUP_PRESS)
                    go = 1;
            } else if (duo && battle_from < 0) {
                if (frames >= 0x9e)
                    battle_from = frames;
            } else if (frames >= 0x9e && (!duo || frames - battle_from >= 0x3c))
                go = 1;
        }
        if (advanced_on() && held < ADVANCED_HOLD)
            held++;
        if (up_from >= 0) {
            if (frames - up_from >= RANKUP_TICKS)
                go = 1;
        } else if (duo) {
            if (battle_from < 0) {
                if (frames - held >= 0x258)
                    battle_from = frames;
            } else if (frames - battle_from >= 0x1e0)
                go = 1;
        } else if (frames - held >= result_ticks)
            go = 1;
        if (battle_from >= 0 || up_from >= 0)
            advanced_turn(0);
        if (go && fd.leave_at < 0) {
            if (up_from < 0 && rankbar_up() && !(msc && menu_scene_is_skin(msc))) {
                up_from = frames;
                advanced_turn(0);
            }
            else {
                fade_leave(&fd, frames);
                next_pending = 1;
            }
        }
        frame_pace();
    }
    menu_scene_close(msc);
    ez2_bga_video_free(bgvid);
    ez2_bga_clip_free(bgclip);
    ez2_bga_clip_free(panel);
    ez2_bga_clip_free(readout);
    ezTextureFree(side_lv[0]);
    ezTextureFree(side_lv[1]);
    ezTextureFree(side_tag[0]);
    ezTextureFree(side_tag[1]);
    ez2_bga_clip_free(readout2);
    ez2_bga_clip_free(allcombo2);
    ez2_bga_clip_free(banner);
    if (snd_battle) { ezSoundStop(snd_battle); ezSoundFree(snd_battle); }
    ez2_bga_clip_free(songdraw);
    ezTextureFree(side_none);
    for (int q = 0; q < 10; q++)
        if (cv2_digit[q]) ezTextureFree(cv2_digit[q]);
    ez2_bga_clip_free(stageplate);
    ez2_bga_clip_free(allcombo);
    ez2_bga_clip_free(ver);
    ez2_bga_clip_free(songrank);
    ez2_bga_clip_free(effstrip);
    rankbar_close();
    advanced_close();
    if (grad) ezTextureFree(grad);
    if (bgm) { ezSoundStop(bgm); ezSoundFree(bgm); }
    if (sting) ezSoundFree(sting);
    if (snd_next) { ezSoundStop(snd_next); ezSoundFree(snd_next); }
    return 0;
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
        snprintf(rel, sizeof rel, SR("system\\TotalResult\\font\\%s%c.abm"),
                 family, digits[i]);
        if (ez2_vfs_resolve(root, rel, full, sizeof full))
            ez2_bga_clip_set_texture(clip, c, 0, full);
    }
}

/* THE TOTAL RESULT AS A SKIN: totalresult.ini's [scene.skin], told the
 * course's outcome once - the total score, rate and grade, the channel's
 * level, its disc and tag, and the stages as the list Stages (score, rate,
 * grade, failed; words title, key; picture the song's disc). The textures it
 * is handed are returned in `owned` for the caller to free. */
static void total_scene_feed(menu_scene *m, const char *mode_name, const char *fam,
                             const char *channel, int channel_level,
                             const StageRec *st, int n, long total, float pct,
                             int grade, EzTexture **owned, int *nowned)
{
    ez2_scene *s = menu_scene_raw(m);
    char rel[300], word[32];
    int i, failed = 0;
    EzTexture *t;

    if (!s)
        return;
    scene_mode_words(s, (int)ez2_mode_from_name(mode_name));
    for (i = 0; i < n && i < 4; i++)
        failed |= st[i].failed;
    menu_scene_signal(m, EZS_SIG_SCORE, (float)total);
    menu_scene_signal(m, EZS_SIG_RATE, pct / 100.0f);
    menu_scene_signal(m, EZS_SIG_GRADE, (float)grade);
    menu_scene_signal(m, EZS_SIG_MAX_COMBO, n > 0 ? (float)st[n - 1].max_combo : 0.0f);
    menu_scene_signal(m, EZS_SIG_CLEARED, failed ? 0.0f : 1.0f);
    menu_scene_signal(m, EZS_SIG_LEVEL, (float)channel_level);
    menu_scene_signal(m, EZS_SIG_MODE, (float)ez2_mode_from_name(mode_name));
    menu_scene_signal(m, EZS_SIG_STAGE, (float)n);
    menu_scene_signal(m, EZS_SIG_ROUNDS, 4.0f);
    menu_scene_signal(m, EZS_SIG_SEATED, 1.0f);
    menu_scene_text(m, EZS_TEXT_GRADE, ez2_rank_name(grade));
    snprintf(word, sizeof word, "%.2f%%", pct);
    menu_scene_word(m, "rate", word);
    snprintf(rel, sizeof rel, "system\\Channel_Tag\\%s\\%s.bmp", fam, channel);
    if (ez2_scene_wants_image(s, "tag") && (t = ezTextureLoad(rel)) != 0) {
        ez2_scene_image(s, "tag", t);
        owned[(*nowned)++] = t;
    }
    snprintf(rel, sizeof rel, "system\\Channel_Disc\\%s\\%s.bmp", fam, channel);
    if (ez2_scene_wants_image(s, "disc") && (t = ezTextureLoad(rel)) != 0) {
        ez2_scene_image(s, "disc", t);
        owned[(*nowned)++] = t;
    }
    if (ez2_scene_wants_list(s, "Stages")) {
        EzsItem items[4];
        int k = n < 4 ? n : 4;

        for (i = 0; i < k; i++) {
            memset(&items[i], 0, sizeof items[i]);
            items[i].offset = (float)i;
            items[i].index = i;
            items[i].value[0] = (float)st[i].score;
            items[i].value[1] = (float)st[i].rate10 / 10.0f;
            items[i].value[2] = (float)(st[i].grade >= 0 && st[i].grade < 11 ? st[i].grade : 0);
            items[i].value[3] = st[i].failed ? 1.0f : 0.0f;
        }
        ez2_scene_list(s, "Stages", items, k);
        for (i = 0; i < k; i++) {
            char trimmed[EZ2_STAGE_NAME], slotname[32];
            const char *title;

            snprintf(trimmed, sizeof trimmed, "%s", st[i].stem);
            strip_variant(trimmed);
            snprintf(rel, sizeof rel, "system/songname/%s.abm", trimmed);
            title = ez2_textspec_words(rel);
            ez2_scene_item_word(s, "Stages", i, "title", title ? title : trimmed);
            ez2_scene_item_word(s, "Stages", i, "key", trimmed);
            snprintf(word, sizeof word, "%d", i + 1);
            ez2_scene_item_word(s, "Stages", i, "stage", word);
            ez2_scene_item_word(s, "Stages", i, "grade", ez2_rank_name((int)items[i].value[2]));
            snprintf(slotname, sizeof slotname, "Stages.%d", i);
            snprintf(rel, sizeof rel, "system\\disc\\%s.bmp", trimmed);
            if (ez2_scene_wants_image(s, slotname) && (t = ezTextureLoad(rel)) != 0) {
                ez2_scene_image(s, slotname, t);
                owned[(*nowned)++] = t;
            }
        }
    }
}

int run_total_result(const char *root, const char *mode_name,
                            const char *channel, int channel_level,
                            const StageRec *st, int n, long total,
                            int frame_limit, const char *shot)
{
    g_spec = screen_spec_reload(g_spec, "totalresult.ini");
    g_screen = "totalresult"; trace_screen();
    /* a theme's skin draws the whole screen (total_scene_feed) */
    menu_scene *msc = menu_skin_open(g_spec);
    EzTexture *owned[8];
    int nowned = 0, skinned;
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
    int frames = 0, phase = 0, level = 0, hold = 0, held = 0, i, sum = 0, grade;
    float pct;

    if (!fam) {
        menu_scene_close(msc);
        return 1;
    }
    if (ez2_vfs_resolve(root, SR("system\\TotalResult\\BG\\TRCourse_bg.spv"), pp, sizeof pp))
        bgvid = ez2_bga_video_open(pp);
    if (ez2_vfs_resolve(root, SR("system\\TotalResult\\BG_R.str"), pp, sizeof pp))
        bg = screen_clip_load(g_spec, pp);
    if (ez2_vfs_resolve(root, SR("system\\TotalResult\\totalresult_R.str"), pp, sizeof pp))
        main_clip = screen_clip_load(g_spec, pp);
    if (ez2_vfs_resolve(root, SR("system\\TotalResult\\TotalR_csName_R.str"), pp, sizeof pp))
        csname = screen_clip_load(g_spec, pp);
    if (ez2_vfs_resolve(root, SR("system\\TotalResult\\totalresult_scR.str"), pp, sizeof pp))
        sc = screen_clip_load(g_spec, pp);
    if (ez2_vfs_resolve(root, SR("system\\TotalResult\\TotalR_SongName_R.str"), pp, sizeof pp))
        songs = screen_clip_load(g_spec, pp);
    if (ez2_vfs_resolve(root, SR("system\\TotalResult\\TotalR_Allcombo_R.str"), pp, sizeof pp))
        allc = screen_clip_load(g_spec, pp);
    if (!main_clip && !sc && !msc) {
        puts("(total result: clips missing - skipped)");
        ez2_bga_video_free(bgvid);
        ez2_bga_clip_free(bg);
        ez2_bga_clip_free(csname);
        ez2_bga_clip_free(songs);
        ez2_bga_clip_free(allc);
        return 1;
    }
    grad = screen_texture_load(g_spec, SR("system\\result\\result_grad.bmp"));

    snprintf(rel, sizeof rel, SR("System\\result\\ModeIcon\\Icon_%s.bmp"), mode_name);
    if (main_clip) ez2_bga_clip_set_texture(main_clip, 7, 0, rel);
    if (csname) {
        snprintf(rel, sizeof rel, SR("System\\Channel_Tag\\%s\\%s.bmp"), fam, channel);
        ez2_bga_clip_set_texture(csname, 1, 0, rel);
        snprintf(rel, sizeof rel, SR("System\\TotalResult\\LvFont\\lv%02d.bmp"),
                 channel_level >= 0 && channel_level < 48 ? channel_level : 0);
        ez2_bga_clip_set_texture(csname, 2, 0, rel);
    }
    for (i = 0; i < n && i < 4; i++)
        sum += st[i].rate10;
    pct = (float)sum * 0.025f;
    grade = ez2_score_rank(pct);     /* 0x4553c0: the stages' own ladder */
    if (sc) {
        static const int kRateCell[4]  = { 9, 0xd, 0x11, 0x3b };
        static const int kScoreCell[4] = { 0x15, 0x1c, 0x23, 0x3f };
        static const int kArtCell[4]   = { 0x35, 0x36, 0x37, 0x46 };

        for (i = 0; i < n && i < 4; i++)
            tres_number(sc, root, kRateCell[i], st[i].rate10, 4, "SmlFnt_");
        for (i = 0; i < n && i < 4; i++)
            tres_number(sc, root, kScoreCell[i], st[i].score, 7, "SmlFnt_");
        tres_number(sc, root, 0x2a, (long)(pct * 10.0f), 4, "BigFnt_");
        tres_number(sc, root, 0x2e, total, 7, "BigFnt_");
        if (n > 0) {
            long mc = st[n - 1].max_combo;

            tres_number(sc, root, 0x47, mc >= 9999 ? 9999 : mc, 4, "SmlFnt_");
        }
        snprintf(rel, sizeof rel, SR("system\\TotalResult\\rank_%s.bmp"), kGrade[grade]);
        ez2_bga_clip_set_texture(sc, 0x38, 0, rel);
        /* Each stage's letter: two tables by its grade, SmallRank_ @0x4ae318
         * for a cleared stage and srank_f_ @0x4ae344 for a failed one. */
        for (i = 0; i < n && i < 4; i++) {
            int g = st[i].grade >= 0 && st[i].grade < 11 ? st[i].grade : 0;

            snprintf(rel, sizeof rel,
                     st[i].failed ? SR("system\\TotalResult\\srank_f_%s.bmp")
                                  : SR("system\\TotalResult\\SmallRank_%s.bmp"),
                     kGrade[g]);
            ez2_bga_clip_set_texture(sc, kArtCell[i], 0, rel);
        }
    }
    if (songs) {
        for (i = 0; i < n && i < 4; i++) {
            char trimmed[EZ2_STAGE_NAME];

            snprintf(trimmed, sizeof trimmed, "%s", st[i].stem);
            strip_variant(trimmed);      /* m4544f0 @0x4544f0 */
            snprintf(rel, sizeof rel, SR("system\\SongName\\%s.bmp"), trimmed);
            ez2_bga_clip_set_texture(songs, 1 + i, 0, rel);
            snprintf(rel, sizeof rel, SR("system\\disc\\%s.bmp"), trimmed);
            ez2_bga_clip_set_texture(songs, 5 + i, 0, rel);
        }
    }
    if (allc) {
        for (i = 0; i < n && i < 4; i++)
            if (!st[i].allcombo) {
                ez2_bga_clip_set_texture(allc, 3 * i + 1, 0,
                    SR("System\\TotalResult\\AllCombo_not_m.bmp"));
                ez2_bga_clip_set_texture(allc, 3 * i + 2, 0,
                    SR("System\\TotalResult\\AllCombo_not.bmp"));
                ez2_bga_clip_set_texture(allc, 3 * i + 3, 0,
                    SR("System\\TotalResult\\AllCombo_not.bmp"));
            }
    }
    if (msc)
        total_scene_feed(msc, mode_name, fam, channel, channel_level, st, n, total, pct,
                         grade, owned, &nowned);
    if (ez2_vfs_resolve(root, SR("system\\TotalResult\\TotalResult_bgm.ssf"), pp, sizeof pp))
        bgm = ezSoundLoad(pp);
    if (ez2_vfs_resolve(root, SR("system\\modeselect\\decide.ssf"), pp, sizeof pp))
        decide = ezSoundLoad(pp);
    if (bgm)
        ezSoundPlay(bgm, 1);

    while (ezPlatformPump()) {
        EzInputEvent ev[32];
        int nev, k, key = 0;

        if (frame_limit >= 0 && frames >= frame_limit)
            break;
        if (msc) {
            /* THE DECK: any play key or START leaves once it holds */
            DeckHints dh;
            int sd;

            deck_hints_clear(&dh);
            for (sd = 0; phase == 1 && sd < 2; sd++) {
                deck_hints_keys(&dh, sd, DECK_KEY1, DECK_KEY1 + 4, EZS_ACT_SKIP);
                dh.side[sd][DECK_START] = EZS_ACT_SKIP;
            }
            menu_scene_deck(msc, &dh);
            menu_scene_signal(msc, EZS_SIG_LEAVING, phase >= 3 ? 1.0f : 0.0f);
        }
        if (menu_scene_is_skin(msc))
            menu_scene_movie(msc, "movie.system/totalresult/bg/trcourse_bg.spv", bgvid,
                             frames / 60.0);
        ezBeginFrame();
        fill_screen(0xff000000);
        skinned = menu_skin_draw(msc);
        if (skinned)
            goto total_skinned;
        ezPushAnchor(g_bg_anchor);
        if (bgvid)
            ez2_bga_video_draw(bgvid, frames / 60.0);
        ezPopAnchor();
        menu_scene_draw(msc);       /* a theme's [scene.background], a recorder */
        if (grad) {
            int gw = 0, gh = 0;

            ezTextureSize(grad, &gw, &gh);
            ezSetCombiner(0);
            ezSetBlend(9, 6);
            draw_texture_wide(grad, -5.0f, -1.0f, 645.0f, (float)gh, 0xffffffff, 0);
            ezSetBlend(5, 6);
        }
        if (bg && ez2_bga_clip_frames(bg) > 0)
            ez2_bga_clip_draw(bg, frames % ez2_bga_clip_period(bg));
        if (main_clip && ez2_bga_clip_frames(main_clip) > 0) {
            int m = ez2_bga_clip_frames(main_clip);
            ez2_bga_clip_draw(main_clip, frames < m ? frames : m - 1);
        }
        if (sc && ez2_bga_clip_frames(sc) > 0) {
            int m = ez2_bga_clip_frames(sc);
            ez2_bga_clip_draw_at(sc, frames < m ? frames : m - 1, -18.0f, 0.0f);
        }
        if (songs && ez2_bga_clip_frames(songs) > 0) {
            int m = ez2_bga_clip_frames(songs), cw = SCREEN_W, ch = SCREEN_H;

            /* the clip parks the stages' discs just off the 4:3 page's left
             * edge for good; a wide canvas must not bring them back */
            ezGetCanvas(&cw, &ch);
            ezSetClipRect((cw - SCREEN_W) / 2, 0, SCREEN_W, ch);
            ez2_bga_clip_draw_at(songs, frames < m ? frames : m - 1, -18.0f, 0.0f);
            ezClearClip();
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
total_skinned:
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
            level += transition_step(0, 10);   /* a theme's pace, with one */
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
                menu_scene_event(msc, EZS_HIT_MENU_DECIDE);
            }
        } else {
            level -= transition_step(1, 10);
            if (transition_gone(level < 1 ? 0 : level, &held)) {
                take_shot(shot);
                break;
            }
        }
        frame_pace();
    }
    menu_scene_close(msc);
    while (nowned > 0)
        ezTextureFree(owned[--nowned]);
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
int run_game_over(const char *root, const char *mode_name,
                         int frame_limit, const char *shot)
{
    int mrc = run_screen_spec(root, mode_name, "gameover.ini", frame_limit, shot);
    if (mrc >= 0)
        return mrc;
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
    int frames = 0, total, level = 255, fading = 0, held = 0;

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
        credit_plate_draw(root);          /* measured: on every game-over frame */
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
            level -= transition_step(1, 7);
            if (transition_gone(level, &held))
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
int run_ending(const char *root, const char *mode_name,
                      int frame_limit, const char *shot)
{
    int mrc = run_screen_spec(root, mode_name, "ending.ini", frame_limit, shot);
    if (mrc >= 0)
        return mrc;
    g_screen = "ending"; trace_screen();
    char path[2048];
    ez2_bga_clip *first = 0, *second = 0;
    EzSound *sample = 0;
    const char *dir = ez2_mode_from_name(mode_name) == EZ2_MODE_CV2
                          ? "System\\cv2mix\\ending" : "System\\Ending";
    int frames = 0, phase = 1, age = 0, level = 255, held = 0;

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
        /* THE CREDIT PLATE IS ON THIS SCREEN TOO. Measured 2026-09-10 on
         * the first ending anyone had recorded: the original draws
         * credits_mask + freeplay at (191,439) on all 396 of its frames
         * and the port drew neither. */
        credit_plate_draw(root);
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
            level -= transition_step(1, 10);
            if (level < 0 && transition_gone(0, &held))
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
int run_warning_short(const char *root, int frame_limit,
                             const char *shot)
{
    int mrc = run_screen_spec(root, 0, "warningshort.ini", frame_limit, shot);
    if (mrc >= 0)
        return mrc;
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

        if ((frame_limit >= 0 && frames >= frame_limit) ||
            (total > 0 && frames >= total) || g_credit.have != 0)
            break;
        ezBeginFrame();
        fill_screen(0xff000000);
        ez2_bga_clip_draw(clip, frames);
        credit_plate_draw(root);
        ezEndFrame();
        if (frame_limit > 0 && frames == frame_limit - 1)
            take_shot(shot);
        ezPresent();
        frames++;
        (void)menu_events(ev, 16, TT_NONE);     /* a coin still counts */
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
int run_warning(const char *root, int frame_limit, const char *shot)
{
    int mrc = run_screen_spec(root, 0, "warning.ini", frame_limit, shot);
    if (mrc >= 0)
        return mrc;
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
        int rc = run_clip_screen(clip, 0, 0, 0, frame_limit, shot, 0);

        ez2_bga_clip_free(clip);
        return rc;
    }
}

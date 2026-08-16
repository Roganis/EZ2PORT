/* The .pvi skin reader - a synthetic file in the shipped shape, plus every
 * mode's own STYLE_<mode>1_0.pvi when the game is available through EZ2_ROOT.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "../ez2/pvi.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

/* The shipped shape - CRLF, tab-padded, CP949 comments after `'` (here just
 * bytes), a `{` block, quoted paths, a `;` list. */
static const char kSample[] =
    "[General]                ' 5K ONLY - FNEX 1P Normal\r\n"
    "NumberOfTrack=7\t\t\t\t        ' \xc6\xae\xb7\xba\r\n"
    "\r\n"
    "[Track1]                 ' SKRATCH\r\n"
    "Enable = 0\r\n"
    "Coord = 40,0\r\n"
    "Size= 28, 375\r\n"
    "BKAlphaFunc = 5,6\r\n"
    "BkColor1 = 255,0,200,150\r\n"
    "LeftBoader = {\r\n"
    "    LineWidth = 3\r\n"
    "    LineColor = 255,133,190,255\r\n"
    "}\r\n"
    "RightBoader = {\r\n"
    "    LineWidth = 0\r\n"
    "    LineColor = 1,2,3,4\r\n"
    "}\r\n"
    "PressKeyCoord = 0,369\r\n"
    "PressKeyDownTexture=\"PUSH_SCRATCH_wide.bmp\"\r\n"
    "PressKeyAlphaFunc = 5,6\r\n"
    "PressBarTexture = \"system\\backline\\BACK_LINE_SCRATCH.bmp\"       ' \xc7\xc1\r\n"
    "NoteAniTexture=\"Note_Scratch_\"\r\n"
    "[Track2]\r\n"
    "Enable = 1\r\n"
    "Coord = 40,0\r\n"
    "NoteAniTexture=\"note\\bar_default\\note_bar_white_;note\\bar_2nd\\note_bar_white_\"\r\n"
    "[Judgment]\r\n"
    "Enable = 1\r\n"
    "HotSpot= -10,-14\r\n"
    "KoolStr=\"fnex\\Judgment_Kool.str\"\r\n"
    "GoolStr=\"fnex\\Judgment_Good.str\"\r\n"
    "[Score]\r\n"
    "Enable=1\r\n"
    "Coord=59,413\r\n"
    "FontTexture=\"fnex\\SCORE_\"\r\n"
    "FontSize= 32,32\r\n"
    "FONTPITCH = 12\r\n"
    "Format=\"%07d\"\r\n"
    "AlphaFunc = 2,2\r\n"
    "[GrooveGauge]\r\n"
    "Enable=1\r\n"
    "BackCoord=180,0\r\n"
    "BackBitmap=\"fnex\\1p_right.bmp\"\r\n"
    "GaugeCoord=190,53\r\n"
    "GaugeBitmap=\"fnex\\1p_gauge.bmp\"\r\n"
    "[TargetBar]\r\n"
    "Enable=1\r\n"
    "Coord= 40,363\r\n"
    "Size=140,6\r\n"
    "AniTexture=\"system\\target\\target_bar_\"\r\n"
    "Coord= 41,341\r\n"
    "Size=140,32\r\n"
    "AniTexture=\"system\\target\\target_circle_\"\r\n"
    "[RubyGauge]\r\n"
    "Enable=1\r\n"
    "Whatever=3\r\n";

static void test_sample(void)
{
    ez2_pvi p;

    check(ez2_pvi_parse(kSample, sizeof kSample - 1, &p) == 1, "the sample parses");
    check(p.track_count == 7, "NumberOfTrack survives the comment after it");
    check(p.tracks[0].present && !p.tracks[0].enable && p.tracks[1].enable,
          "Track1 is present and disabled, Track2 enabled");
    check(p.tracks[0].x == 40 && p.tracks[0].w == 28 && p.tracks[0].h == 375,
          "Coord and Size, with a space after the comma");
    check(p.tracks[0].bk_src == 5 && p.tracks[0].bk_dst == 6, "the blend pair");
    check(p.tracks[0].bk1.r == 255 && p.tracks[0].bk1.g == 0 &&
          p.tracks[0].bk1.b == 200 && p.tracks[0].bk1.a == 150, "a colour");
    check(p.tracks[0].left_line_w == 3 && p.tracks[0].left_line.g == 133 &&
          p.tracks[0].right_line_w == 0 && p.tracks[0].right_line.a == 4,
          "the two border blocks are told apart");
    check(strcmp(p.tracks[0].press_tex, "PUSH_SCRATCH_wide.bmp") == 0,
          "a quoted path");
    check(strcmp(p.tracks[0].bar_tex, "system\\backline\\BACK_LINE_SCRATCH.bmp") == 0,
          "a quoted path with a comment after it");
    check(p.tracks[0].note_style_count == 1 &&
          strcmp(p.tracks[0].note_tex[0], "Note_Scratch_") == 0,
          "one note prefix");
    check(p.tracks[1].note_style_count == 2 &&
          strcmp(p.tracks[1].note_tex[1], "note\\bar_2nd\\note_bar_white_") == 0,
          "a ;-list of note prefixes");
    check(p.judgment.present && p.judgment.hot_x == -10 && p.judgment.hot_y == -14 &&
          strcmp(p.judgment.good, "fnex\\Judgment_Good.str") == 0,
          "[Judgment], including the file's own 'GoolStr' spelling");
    check(p.score.present && p.score.x == 59 && p.score.y == 413 &&
          p.score.pitch == 12 && strcmp(p.score.format, "%07d") == 0 &&
          p.score.src == 2 && p.score.dst == 2,
          "[Score], with FONTPITCH in upper case");
    check(p.gauge.gauge_x == 190 && strcmp(p.gauge.gauge, "fnex\\1p_gauge.bmp") == 0,
          "[GrooveGauge]");
    check(p.target.count == 2 && p.target.bars[1].x == 41 && p.target.bars[1].h == 32 &&
          strcmp(p.target.bars[1].tex, "system\\target\\target_circle_") == 0,
          "[TargetBar]: one entry per Coord");
    check(p.unknown_sections == 1, "an unmodelled section is counted, not rejected");
    check(ez2_pvi_parse("Enable=1\n", 8, &p) == 0, "no [General] is not a .pvi");
}

static void test_shipped(void)
{
    const char *root = getenv("EZ2_ROOT");
    static const char *const modes[] = {
        "5KeyMix", "RubyMix", "StreetMix", "7StreetMix", "ClubMix", "SpaceMix",
        "5RadioMix", "RadioMix", "10RadioMix", "14RadioMix", "ScratchMix"
    };
    size_t i;
    int found = 0;

    if (!root) {
        printf("skip: EZ2_ROOT unset - the shipped skins are not checked\n");
        return;
    }
    for (i = 0; i < sizeof modes / sizeof modes[0]; i++) {
        ez2_pvi p;
        char dir[1024];
        char what[256];
        int enabled = 0, t;

        if (!ez2_pvi_load(root, modes[i], 1, 0, &p, dir, sizeof dir)) {
            printf("skip: %s has no STYLE_%s1_0.pvi\n", modes[i], modes[i]);
            continue;
        }
        found++;
        for (t = 0; t < EZ2_PVI_TRACKS; t++)
            enabled += p.tracks[t].present && p.tracks[t].enable;
        snprintf(what, sizeof what,
                 "%s: %d tracks declared, %d enabled, key panel %s, gauge %s, "
                 "score font %s, judgment %s (%d unmodelled sections)",
                 modes[i], p.track_count, enabled,
                 p.key_panel.present ? "yes" : "no", p.gauge.present ? "yes" : "no",
                 p.score.present ? "yes" : "no", p.judgment.present ? "yes" : "no",
                 p.unknown_sections);
        check(p.track_count > 0 && enabled > 0 && p.tracks[0].present, what);
        check(dir[0] != 0 && (strstr(dir, "panel") || strstr(dir, "Panel") ||
                              strstr(dir, "PANEL")),
              "the panel directory comes back (in whatever case the tree spells it)");
    }
    check(found > 0, "at least one shipped skin was found");
}

int main(void)
{
    test_sample();
    test_shipped();
    printf(failures ? "FAILED\n" : "PASSED\n");
    return failures ? 1 : 0;
}

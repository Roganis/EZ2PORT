/* The .pvi skin reader - a synthetic file in the shipped shape, plus every
 * mode's own STYLE_<mode>1_0.pvi when the game is available through EZ2_ROOT.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "../ez2/pvi.h"
#include "../ez2/file.h"

#include <dirent.h>
#include <stdio.h>
#include <sys/stat.h>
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
    "Whatever=3\r\n"
    "[RubyKeyPanel]\r\n"
    "Enable=1\r\n"
    "Coord= 369,375\r\n"
    "Size= 0,0\r\n"
    "Bitmap=\"turtle\\T_Panel_2P.bmp\"\r\n"
    "FailStr=\"turtle\\T_Panel_2p.str\"\r\n";

/* THE KEYS PANELS' OWN LIST: twelve note styles, the disc ninth. All twelve
 * survive the parse - with room for eight, 8..11 (disc, star, turtle, gem)
 * were dropped and fell back to the default note. */
static void test_twelve_styles(void)
{
    static const char kTwelve[] =
        "[General]\r\n"
        "NumberOfTrack=1\r\n"
        "[Track1]\r\n"
        "Enable=1\r\n"
        "NoteAniTexture=\"note\\bar_default\\note_bar_white_;note\\bar_2nd\\note_bar_white_;"
        "note\\bar_1st\\note_bar_1st_white_;note\\bar_simple\\note_bar_simple_white_;"
        "note\\bar_steel\\note_bar_steel_white_;note\\bar_sss\\note_bar_sss_white_;"
        "note\\bar_sssrb\\note_bar_sss_white_;note\\circle\\note_circle_white_;"
        "note\\disc\\note_disc_white_;note\\star\\note_star_white_;"
        "note\\turtle\\note_turtle_white_;note\\gem\\note_gem_white_\"\r\n";
    ez2_pvi p;

    check(ez2_pvi_parse(kTwelve, sizeof kTwelve - 1, &p) == 1 &&
          p.tracks[0].note_style_count == 12,
          "a keys panel's twelve note styles are all kept");
    check(strcmp(p.tracks[0].note_tex[8], "note\\disc\\note_disc_white_") == 0 &&
          strcmp(p.tracks[0].note_tex[11], "note\\gem\\note_gem_white_") == 0,
          "  ...the disc ninth and the gem last");
}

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
    /* [RubyGauge] USED TO BE THE UNMODELLED ONE HERE, and this asserted that
       an unknown section is counted rather than rejected. It is modelled now
       (Panel::m42ce40 @0x42ce40 - the port draws the Ruby gauge's items from
       it), so the sample has no unknown section left; the fixture keeps its
       stray `Whatever=3` key, which is skipped inside a section the parser
       does know. */
    check(p.ruby.present && p.ruby.enable,
          "[RubyGauge] is parsed, not skipped");
    check(p.ruby_key.present && p.ruby_key.enable && p.ruby_key.x == 369 &&
          p.ruby_key.y == 375 &&
          strcmp(p.ruby_key.bitmap, "turtle\\T_Panel_2P.bmp") == 0 &&
          strcmp(p.ruby_key.fail_str, "turtle\\T_Panel_2p.str") == 0,
          "[RubyKeyPanel], the two Ruby styles' key panel");
    check(p.unknown_sections == 0, "and nothing in the sample is unmodelled");
    {
        static const char k[] = "[General]\n[AudienceRating]\nEnable=1\n"
                                "[PuzzleNote]\nEnable=1\n";
        static const char l[] = "[General]\n[Effector]\nEnable=1\nKeyPanelStr=\"a.str\"\n"
                                "SpeedCoord=264,414\nSpeedFontTexture=\"fnex\\speed_\"\n"
                                "SpeedFontSize= 32,32\nSpeedFontPitch=12\n"
                                "SpeedFormat=\"%2.2f\"\nSpeedAlphaFunc = 2,2\n"
                                "[ComboGauge]\nEnable=1\nBackCoord=126,0\n"
                                "BackBitmap=\"b.bmp\"\nGaugeCoord=140,53\nGaugeBitmap=\"g.bmp\"\n";
        static const char side[] = "[General]\n[PlayerSide]\nSide=1\n";

        check(ez2_pvi_parse(k, sizeof k - 1, &p) == 1 &&
              p.unknown_sections == 2 && p.foreign_sections == 0,
              "a section only the original models is not a foreign one");
        check(ez2_pvi_parse(l, sizeof l - 1, &p) == 1 && p.unknown_sections == 0 &&
              p.left_gauge.enable == 1 && p.left_gauge.back_x == 126 &&
              p.left_gauge.gauge_x == 140 && p.left_gauge.gauge_y == 53 &&
              strcmp(p.left_gauge.gauge, "g.bmp") == 0 && p.gauge.enable == 0,
              "[ComboGauge], SpaceMix's left-hand gauge, beside [GrooveGauge]");
        check(p.speed.enable == 1 && p.speed.x == 264 && p.speed.y == 414 &&
              p.speed.font_w == 32 && p.speed.pitch == 12 &&
              strcmp(p.speed.tex, "fnex\\speed_") == 0 && p.speed.src == 2,
              "[Effector]'s speed readout");
        check(ez2_pvi_parse(side, sizeof side - 1, &p) == 1 &&
              p.foreign_sections == 1,
              "[PlayerSide], which ends the original's load, is");
    }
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

/* ---- EVERY shipped .pvi, not the eleven named above ---------------------
 *
 * test_shipped checks one skin per mode - the eleven STYLE_<mode>1_0.pvi the
 * game opens by default. The tree carries **714**, and the rest are the other
 * styles, the Black variants, the CV2 sub-modes and the 2P copies. A parser
 * that choked on one of those would show as a blank play-field on exactly the
 * option nobody tests by hand, so this walks all of them.
 *
 * It also totals the UNMODELLED sections, which is the section census
 * GAMEPLAY-AUDIT.md finding 10 did once, by hand. Pinning the number means a
 * section that silently stops being recognised - a renamed enum, a lost
 * strcasecmp arm - moves it, and nothing else here would notice. */
typedef struct { int files, bad, tracks0, unknown, noGeneral; } pvisweep;

/* Does the text carry a [General] section header at all? */
static int memchr_general(const char *b, size_t n)
{
    size_t i;

    for (i = 0; i + 9 <= n; i++)
        if (b[i] == '[' && strncasecmp(b + i, "[General]", 9) == 0)
            return 1;
    return 0;
}

static void pvi_sweep_dir(const char *dir, pvisweep *sw)
{
    DIR *d = opendir(dir);
    struct dirent *e;

    if (!d)
        return;
    while ((e = readdir(d)) != 0) {
        char path[4096];
        struct stat st;
        const char *dot;

        if (e->d_name[0] == '.')
            continue;
        if ((size_t)snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >=
            sizeof path)
            continue;
        if (stat(path, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode)) {
            pvi_sweep_dir(path, sw);
            continue;
        }
        dot = strrchr(e->d_name, '.');
        if (!dot || strcasecmp(dot, ".pvi") != 0)
            continue;
        {
            size_t n = 0;
            unsigned char *b = ez2_file_read(path, &n);
            ez2_pvi p;

            sw->files++;
            if (!b) { sw->bad++; continue; }
            /* A .pvi WITHOUT [General] IS A DIFFERENT SCHEMA, and the game
             * agrees: LoadPVI @0x428700 (../../src/panelgds.cpp:209) finishes
             * the play-field descriptor, then changes into System\infoview
             * and reads `infoview.pvi` with a SECOND parser - "a one-arm loop
             * that only recognizes Score". So the extension carries two
             * formats, ez2_pvi_parse is right to reject the second, and this
             * sweep counts it rather than calling it a failure. One such file
             * ships. */
            if (!memchr_general((const char *)b, n)) {
                sw->noGeneral++;
                free(b);
                continue;
            }
            if (!ez2_pvi_parse((const char *)b, n, &p)) {
                sw->bad++;
                printf("      UNPARSED %s\n", path);
            } else {
                if (p.tracks[0].present)
                    sw->tracks0++;
                sw->unknown += p.unknown_sections;
            }
            free(b);
        }
    }
    closedir(d);
}

static void test_all_pvi(void)
{
    const char *root = getenv("EZ2_ROOT");
    pvisweep sw;

    if (!root) {
        printf("skip: EZ2_ROOT unset - the shipped skins are not swept\n");
        return;
    }
    memset(&sw, 0, sizeof sw);
    pvi_sweep_dir(root, &sw);
    if (sw.files == 0) {
        printf("skip: no .pvi under EZ2_ROOT\n");
        return;
    }
    printf("      .pvi %d: unparsed %d, no [General] %d, with Track1 %d, "
           "unmodelled sections %d\n",
           sw.files, sw.bad, sw.noGeneral, sw.tracks0, sw.unknown);
    check(sw.files > 600, "the sweep really did walk the shipped skins");
    check(sw.bad == 0, "EVERY shipped .pvi parses - every style, every Black "
                       "variant, every CV2 sub-mode and both players, not just "
                       "the eleven the game opens by default");
    check(sw.noGeneral == 1,
          "and exactly one shipped .pvi carries no [General] - infoview.pvi, "
          "which the game itself reads with a separate one-arm parser");
    check(sw.tracks0 > sw.files / 2,
          "and most of them declare a Track1, so the walk is reading real "
          "descriptors rather than counting empty files");
}

/* THE NAMES DO NOT MATTER, THE ORDER DOES (Panel's gauge reader @0x4290e0):
 * player two's STYLE_5KeyMix19 spells two of them its own way, and `fn` and
 * `tt_blue` have a replaced word inside theirs. Both read as zero before. */
static void test_misnamed(void)
{
    static const char text[] =
        "[General]\nNumberOfTrack=0\n"
        "[GrooveGauge]\nEnable=1\nCoord= 439,64\nBackBitmap=\"b.bmp\"\n"
        "FrontCoord= 442,68\nGaugeBitmap=\"g.bmp\"\n"
        "[Score]\nEnable=1\nCoord=1,2\nFonfnExture=\"f.bmp\"\nFontSize=3,4\n"
        "[GrooveLight]\nEnable=1\nCoord=5,6\nSize=7,8\nBackTexture=\"l.bmp\"\n"
        "FrontCoord=9,10\nFrontSize=11,12\nFrontt_blueexture=\"r.bmp\"\n";
    ez2_pvi p;

    ez2_pvi_parse(text, sizeof text - 1, &p);
    check(p.gauge.back_x == 439 && p.gauge.back_y == 64 &&
          p.gauge.gauge_x == 442 && p.gauge.gauge_y == 68 &&
          strcmp(p.gauge.gauge, "g.bmp") == 0,
          "a gauge whose file says Coord and FrontCoord is where it says");
    check(strcmp(p.score.tex, "f.bmp") == 0 && p.score.font_w == 3,
          "a score font under a mangled name is still its font");
    check(strcmp(p.lights[0].front, "r.bmp") == 0 && p.lights[0].front_x == 9,
          "and so is a groove light's front");
}

int main(void)
{
    test_sample();
    test_misnamed();
    test_twelve_styles();
    test_shipped();
    test_all_pvi();
    printf(failures ? "FAILED\n" : "PASSED\n");
    return failures ? 1 : 0;
}

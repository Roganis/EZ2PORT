/* The flow file (ez2/flowspec.h): inserts parse, conditions and once rules
 * gate them, and a second file appends.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "../ez2/flowspec.h"

#include <stdio.h>
#include <string.h>

static int failures;
static void check(int c, const char *w) { printf("%s %s\n", c ? "ok:  " : "FAIL:", w); if (!c) failures++; }

int main(void)
{
    static const char kA[] =
        "; the port's\n[insert.tutorial]\nscreen = tutorial\nafter = title\n"
        "when = solo, credited\nonce = process\n";
    static const char kB[] =
        "[overlay.hint]\nscreen = lane_hint\non = play\nwhen = first_stage\n"
        "[insert.bye]\nscreen = bye\nbefore = ending\nonce = credit\n";
    ez2_flow flow;
    ez2_flow_ctx ctx = { 1, 1, 0, 1, "5KeyMix" };

    memset(&flow, 0, sizeof flow);
    check(ez2_flow_parse(kA, sizeof kA - 1, &flow) == 1 && flow.n == 1, "one insert");
    check(strcmp(flow.insert[0].screen, "tutorial") == 0 && flow.insert[0].where == EZ2_FLOW_AFTER &&
          strcmp(flow.insert[0].point, "title") == 0 && flow.insert[0].nwhen == 2 &&
          flow.insert[0].once == EZ2_FLOW_ONCE_PROCESS, "its fields");
    check(ez2_flow_parse(kB, sizeof kB - 1, &flow) == 2 && flow.n == 3, "a second file appends");
    check(flow.insert[1].where == EZ2_FLOW_OVERLAY && strcmp(flow.insert[1].point, "play") == 0,
          "an overlay on play");
    check(ez2_flow_applies(&flow.insert[0], EZ2_FLOW_AFTER, "title", &ctx), "applies after the title");
    check(!ez2_flow_applies(&flow.insert[0], EZ2_FLOW_BEFORE, "title", &ctx), "not before it");
    ctx.solo = 0;
    check(!ez2_flow_applies(&flow.insert[0], EZ2_FLOW_AFTER, "title", &ctx), "duo: solo fails");
    ctx.solo = 1;
    flow.insert[0].fired_process = 1;
    check(!ez2_flow_applies(&flow.insert[0], EZ2_FLOW_AFTER, "title", &ctx), "once = process holds");
    check(ez2_flow_applies(&flow.insert[1], EZ2_FLOW_OVERLAY, "play", &ctx), "the overlay on stage 1");
    ctx.stage = 2;
    check(!ez2_flow_applies(&flow.insert[1], EZ2_FLOW_OVERLAY, "play", &ctx), "not on stage 2");
    flow.insert[2].fired_credit = 1;
    check(!ez2_flow_applies(&flow.insert[2], EZ2_FLOW_BEFORE, "ending", &ctx), "once = credit holds");
    ez2_flow_new_credit(&flow);
    check(ez2_flow_applies(&flow.insert[2], EZ2_FLOW_BEFORE, "ending", &ctx), "and a new credit clears it");

    /* SKIPS AND VARIANTS (MODDING.md 5.2 R1-R3) */
    {
        static const char kC[] =
            "[skip.mode]\nscreen = mode\nmode = 5KeyMix\nwhen = solo\n"
            "[skip.nomode]\nscreen = mode\n"
            "[skip.badmode]\nscreen = mode\nmode = Andromeda\n"
            "[skip.select]\nscreen = select\n"
            "[skip.name]\nscreen = name\nname = none\nonce = credit\n"
            "[select]\ndifficulty = none\n[screen]\nfoo = bar\n";
        static const char kD[] = "[select]\ndifficulty = page\n";
        static const char kE[] = "[select]\ndifficulty = sideways\n";
        ez2_flow f2;
        ez2_flow_ctx c2 = { 1, 1, 0, 1, "5KeyMix" };

        memset(&f2, 0, sizeof f2);
        check(ez2_flow_parse(kC, sizeof kC - 1, &f2) == 7 && f2.n == 5 && f2.nvariant == 2,
              "five skips and two variant lines");
        check(f2.insert[0].where == EZ2_FLOW_SKIP && strcmp(f2.insert[0].point, "mode") == 0 &&
              strcmp(f2.insert[0].mode, "5KeyMix") == 0 && f2.insert[0].screen[0] == 0,
              "a skip's screen is its point");
        check(ez2_flow_check(&f2.insert[0]) == 0, "the mode skip with a mode is usable");
        check(ez2_flow_check(&f2.insert[1]) != 0, "a mode skip without a mode is refused");
        check(ez2_flow_check(&f2.insert[2]) != 0, "a mode the mode select never offers is refused");
        check(ez2_flow_check(&f2.insert[3]) != 0, "the song select is never skipped");
        check(ez2_flow_applies(&f2.insert[0], EZ2_FLOW_SKIP, "mode", &c2), "the skip applies");
        check(!ez2_flow_applies(&f2.insert[0], EZ2_FLOW_AFTER, "mode", &c2),
              "a skip is not an insert");
        check(!ez2_flow_applies(&f2.insert[1], EZ2_FLOW_SKIP, "mode", &c2),
              "a refused skip never applies");
        check(!ez2_flow_applies(&f2.insert[3], EZ2_FLOW_SKIP, "select", &c2),
              "nor does the select's");
        c2.solo = 0;
        check(!ez2_flow_applies(&f2.insert[0], EZ2_FLOW_SKIP, "mode", &c2), "when = solo on a skip");
        c2.solo = 1;
        check(f2.insert[4].name_rule == EZ2_FLOW_NAME_NONE && f2.insert[4].once == EZ2_FLOW_ONCE_CREDIT,
              "the name skip's rule and once");
        check(ez2_flow_skippable("ranking") && ez2_flow_skippable("WARNING") &&
              !ez2_flow_skippable("title") && !ez2_flow_skippable("play") &&
              !ez2_flow_skippable("test"), "the skippable table");
        check(ez2_flow_variant_get(&f2, "select.difficulty") != 0 &&
              strcmp(ez2_flow_variant_get(&f2, "select.difficulty"), "none") == 0, "the variant");
        check(ez2_flow_variant_get(&f2, "screen.foo") == 0 &&
              ez2_flow_variant_check(&f2.variant[1]) != 0, "an unknown variant is ignored");
        check(ez2_flow_variant_get(&f2, "select.speed") == 0, "an unset variant is the original");
        check(ez2_flow_parse(kD, sizeof kD - 1, &f2) == 1 && f2.nvariant == 2 &&
              strcmp(ez2_flow_variant_get(&f2, "SELECT.Difficulty"), "page") == 0,
              "a later file replaces the variant");
        ez2_flow_parse(kE, sizeof kE - 1, &f2);
        check(ez2_flow_variant_get(&f2, "select.difficulty") == 0, "an unknown value is the original");
    }
    {
        /* THE POINTS TABLE (SKIN-TREE-ROADMAP.md C2): the inserts are held
         * to it, and its print is what EZ2SKIN's spine is checked against. */
        static const char kF[] =
            "[insert.r]\nscreen = s\nafter = ranking\n"     /* no hook there */
            "[insert.e]\nscreen = s\nafter = ending\n"      /* before only */
            "[insert.g]\nscreen = s\nbefore = gameover\n"
            "[overlay.o]\nscreen = s\non = select\n"        /* play only */
            "[insert.x]\nscreen = s\nbefore = nowhere\n";
        ez2_flow f3;
        char buf[4096];
        size_t len;
        int np;
        const ez2_flow_point *pts = ez2_flow_points(&np);

        memset(&f3, 0, sizeof f3);
        ez2_flow_parse(kF, sizeof kF - 1, &f3);
        check(f3.n == 5 && ez2_flow_check(&f3.insert[0]) != 0,
              "an insert where nothing runs (after the ranking) is refused");
        check(ez2_flow_check(&f3.insert[1]) != 0 && ez2_flow_check(&f3.insert[2]) == 0,
              "the ending takes a before, not an after; game over a before");
        check(ez2_flow_check(&f3.insert[3]) != 0, "only the play is overlaid");
        check(ez2_flow_check(&f3.insert[4]) != 0, "an unknown point is refused");
        check(np >= 17 && strcmp(pts[0].name, "warning") == 0 &&
              ez2_flow_point_find("SELECT") && !ez2_flow_point_find("nowhere"),
              "the table, in a credit's order");
        len = ez2_flow_points_print(buf, sizeof buf);
        check(len > 0 && len < sizeof buf &&
              strstr(buf, "select hooks=before,after needs=- variants=difficulty:page|none\n") &&
              strstr(buf, "mode hooks=before,after,skip needs=mode variants=-\n") &&
              strstr(buf, "test hooks=- needs=- variants=-\n"),
              "its print, the line format EZ2SKIN reads");
    }
    printf("%s\n", failures ? "flowspec: FAIL" : "flowspec: ok");
    return failures ? 1 : 0;
}

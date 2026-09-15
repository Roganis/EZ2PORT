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
    printf("%s\n", failures ? "flowspec: FAIL" : "flowspec: ok");
    return failures ? 1 : 0;
}

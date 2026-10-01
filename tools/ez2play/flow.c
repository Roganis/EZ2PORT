/* ez2play/flow.c - the flow file's inserts, run at the session's points.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * ez2/flowspec.h says what a flow file is and is not. This reads the port's
 * screens/flow.ini and then every theme's (additive), and main.c asks it at
 * each named point - after the title, before the select, before and after
 * the play, ... - whether a custom screen is due there; the play loop asks it
 * for an overlay. Every custom screen is a manifest of the runner's own
 * vocabulary (screens.c), so nothing here draws. */
#include "ez2play.h"

#include "../../ez2/flowspec.h"

static ez2_flow g_flow;
static int      g_loaded;

static void flow_load(void)
{
    char path[2048];
    int i;

    if (g_loaded)
        return;
    g_loaded = 1;
    memset(&g_flow, 0, sizeof g_flow);
    snprintf(path, sizeof path, "%s/screens/flow.ini", g_exe_dir[0] ? g_exe_dir : ".");
    ez2_flow_load(path, &g_flow);
    for (i = 0; i < ez2_theme_count(); i++)
        if (ez2_theme_find_in(i, "screens/flow.ini", path, sizeof path)) {
            int k = ez2_flow_load(path, &g_flow);
            if (k)
                printf("flow: %d insert%s from %s\n", k, k == 1 ? "" : "s", path);
        }
}

void flow_reload(void)
{
    g_loaded = 0;
}

void flow_new_credit(void)
{
    flow_load();
    ez2_flow_new_credit(&g_flow);
}

static void flow_ctx(ez2_flow_ctx *ctx, const char *mode_name, int stage)
{
    ctx->solo = !g_p2_join;
    ctx->credited = g_credit.have != 0 || g_credit.need == 0;
    ctx->freeplay = g_credit.need == 0;
    ctx->stage = stage;
    ctx->mode = mode_name;
}

int flow_run(const char *root, const char *mode_name, int stage, int after,
             const char *point, int frame_limit, const char *shot)
{
    ez2_flow_ctx ctx;
    int i;

    flow_load();
    flow_ctx(&ctx, mode_name, stage);
    for (i = 0; i < g_flow.n; i++) {
        ez2_flow_insert *ins = &g_flow.insert[i];
        char file[96];

        if (!ez2_flow_applies(ins, after ? EZ2_FLOW_AFTER : EZ2_FLOW_BEFORE, point, &ctx))
            continue;
        ins->fired_process++;
        ins->fired_credit++;
        snprintf(file, sizeof file, "%s.ini", ins->screen);
        printf("flow: %s %s %s -> %s\n", ins->name, after ? "after" : "before", point, file);
        if (run_screen_spec(root, mode_name, file, frame_limit, shot) == 0)
            return 0;                       /* the window closed */
    }
    return 1;
}

int flow_overlay_begin(const char *root, const char *mode_name, int stage,
                       const char *point)
{
    ez2_flow_ctx ctx;
    int i;

    flow_load();
    flow_ctx(&ctx, mode_name, stage);
    for (i = 0; i < g_flow.n; i++) {
        ez2_flow_insert *ins = &g_flow.insert[i];
        char file[96];

        if (!ez2_flow_applies(ins, EZ2_FLOW_OVERLAY, point, &ctx))
            continue;
        snprintf(file, sizeof file, "%s.ini", ins->screen);
        if (screen_overlay_begin(root, mode_name, file)) {
            ins->fired_process++;
            ins->fired_credit++;
            printf("flow: overlay %s on %s -> %s\n", ins->name, point, file);
            return 1;                       /* one overlay at a time */
        }
    }
    return 0;
}

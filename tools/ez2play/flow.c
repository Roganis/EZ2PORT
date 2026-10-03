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
#include "../../ez2/util.h"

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
    /* THE LOWEST THEME FIRST, so the highest-priority one is read last and
     * its variant is the one kept (ez2_theme_find_in: index 0 wins). */
    for (i = ez2_theme_count() - 1; i >= 0; i--)
        if (ez2_theme_find_in(i, "screens/flow.ini", path, sizeof path)) {
            int k = ez2_flow_load(path, &g_flow);
            if (k)
                printf("flow: %d entr%s from %s\n", k, k == 1 ? "y" : "ies", path);
        }
    /* What cannot be honoured is said once, here, and then ignored. */
    for (i = 0; i < g_flow.n; i++) {
        const char *why = ez2_flow_check(&g_flow.insert[i]);
        if (why)
            printf("flow: [%s] ignored - %s\n", g_flow.insert[i].name, why);
    }
    for (i = 0; i < g_flow.nvariant; i++) {
        const char *why = ez2_flow_variant_check(&g_flow.variant[i]);
        if (why)
            printf("flow: %s = %s ignored - %s\n", g_flow.variant[i].key,
                   g_flow.variant[i].value, why);
        else
            printf("flow: %s = %s\n", g_flow.variant[i].key, g_flow.variant[i].value);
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

/* A CALL SITE NAMES A POINT OF THE TABLE (ez2_flow_points), or the table
 * and main.c have drifted - said once per name, and the point still runs. */
static void flow_point_known(const char *point)
{
    static char said[8][16];
    static int nsaid;
    int i;

    if (ez2_flow_point_find(point))
        return;
    for (i = 0; i < nsaid; i++)
        if (ez2_ci_equal(said[i], point))
            return;
    if (nsaid < 8)
        snprintf(said[nsaid++], sizeof said[0], "%s", point);
    printf("flow: point '%s' is not in ez2_flow_points - add it there\n", point);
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

    flow_point_known(point);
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

    flow_point_known(point);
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

/* A SKIP (MODDING.md 5.2 R1): the theme's skip of `point` that applies now,
 * counted as fired, or 0 - and always 0 in faithful mode, which plays every
 * screen the original does. */
const ez2_flow_insert *flow_skip(const char *mode_name, int stage, const char *point)
{
    ez2_flow_ctx ctx;
    int i;

    flow_point_known(point);
    if (ez2_faithful())
        return 0;
    flow_load();
    flow_ctx(&ctx, mode_name, stage);
    for (i = 0; i < g_flow.n; i++) {
        ez2_flow_insert *ins = &g_flow.insert[i];

        if (!ez2_flow_applies(ins, EZ2_FLOW_SKIP, point, &ctx))
            continue;
        ins->fired_process++;
        ins->fired_credit++;
        printf("flow: %s skips %s\n", ins->name, point);
        return ins;
    }
    return 0;
}

/* A VARIANT (MODDING.md 5.2 R2): its value ("none"), or 0 for the
 * original's way - which faithful mode always plays. */
const char *flow_variant(const char *key)
{
    if (ez2_faithful())
        return 0;
    flow_load();
    return ez2_flow_variant_get(&g_flow, key);
}

int flow_variant_is(const char *key, const char *value)
{
    const char *v = flow_variant(key);

    return v && ez2_ci_equal(v, value);
}

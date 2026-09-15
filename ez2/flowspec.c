/* The flow file reader. See flowspec.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "flowspec.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int ez2_flow_parse(const char *text, size_t n, ez2_flow *flow)
{
    char *buf = (char *)malloc(n + 1), *line, *save = 0;
    ez2_flow_insert *cur = 0;
    int added = 0;

    if (buf == 0 || flow == 0)
        { free(buf); return 0; }
    memcpy(buf, text, n);
    buf[n] = 0;
    for (line = strtok_r(buf, "\n", &save); line; line = strtok_r(0, "\n", &save)) {
        char *c = strchr(line, ';'), *eq;

        if (c) *c = 0;
        ez2_trim(line);
        if (line[0] == 0)
            continue;
        if (line[0] == '[') {
            char *end = strchr(line, ']'), *dot;
            int overlay;
            cur = 0;
            if (!end) continue;
            *end = 0;
            dot = strchr(line + 1, '.');
            if (!dot) continue;
            *dot = 0;
            overlay = ez2_ci_equal(line + 1, "overlay");
            if (!overlay && !ez2_ci_equal(line + 1, "insert"))
                continue;
            if (flow->n >= EZ2_FLOW_MAX)
                continue;
            cur = &flow->insert[flow->n++];
            memset(cur, 0, sizeof *cur);
            snprintf(cur->name, sizeof cur->name, "%s", ez2_trim(dot + 1));
            cur->where = overlay ? EZ2_FLOW_OVERLAY : EZ2_FLOW_AFTER;
            added++;
            continue;
        }
        if (!cur || (eq = strchr(line, '=')) == 0)
            continue;
        *eq = 0;
        ez2_trim(line);
        ez2_trim(eq + 1);
        if (ez2_ci_equal(line, "screen")) {
            snprintf(cur->screen, sizeof cur->screen, "%s", eq + 1);
        } else if (ez2_ci_equal(line, "before") || ez2_ci_equal(line, "after") ||
                   ez2_ci_equal(line, "on")) {
            if (cur->where != EZ2_FLOW_OVERLAY)
                cur->where = ez2_ci_equal(line, "before") ? EZ2_FLOW_BEFORE : EZ2_FLOW_AFTER;
            snprintf(cur->point, sizeof cur->point, "%s", eq + 1);
        } else if (ez2_ci_equal(line, "when")) {
            char *tok, *s2 = 0;
            cur->nwhen = 0;
            for (tok = strtok_r(eq + 1, ",", &s2); tok && cur->nwhen < EZ2_FLOW_WHENS;
                 tok = strtok_r(0, ",", &s2))
                snprintf(cur->when[cur->nwhen++], sizeof cur->when[0], "%s", ez2_trim(tok));
        } else if (ez2_ci_equal(line, "once")) {
            cur->once = ez2_ci_equal(eq + 1, "process") ? EZ2_FLOW_ONCE_PROCESS
                      : ez2_ci_equal(eq + 1, "credit") ? EZ2_FLOW_ONCE_CREDIT
                      : EZ2_FLOW_ONCE_NEVER;
        }
    }
    free(buf);
    return added;
}

int ez2_flow_load(const char *path, ez2_flow *flow)
{
    FILE *f = fopen(path, "rb");
    long sz;
    char *d;
    size_t n;
    int rc;

    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0) { fclose(f); return 0; }
    d = (char *)malloc((size_t)sz + 1);
    if (!d) { fclose(f); return 0; }
    n = fread(d, 1, (size_t)sz, f);
    fclose(f);
    rc = ez2_flow_parse(d, n, flow);
    free(d);
    return rc;
}

static int when_holds(const char *w, const ez2_flow_ctx *ctx)
{
    if (ez2_ci_equal(w, "solo"))        return ctx->solo;
    if (ez2_ci_equal(w, "duo"))         return !ctx->solo;
    if (ez2_ci_equal(w, "credited"))    return ctx->credited;
    if (ez2_ci_equal(w, "freeplay"))    return ctx->freeplay;
    if (ez2_ci_equal(w, "first_stage")) return ctx->stage == 1;
    if (ez2_ci_equal(w, "later_stage")) return ctx->stage > 1;
    if (strncmp(w, "mode:", 5) == 0)    return ctx->mode && ez2_ci_equal(w + 5, ctx->mode);
    return 0;                           /* an unknown condition never holds */
}

int ez2_flow_applies(const ez2_flow_insert *ins, int where, const char *point,
                     const ez2_flow_ctx *ctx)
{
    int i;

    if (!ins || !ins->screen[0] || ins->where != where || !ez2_ci_equal(ins->point, point))
        return 0;
    if (ins->once == EZ2_FLOW_ONCE_PROCESS && ins->fired_process > 0)
        return 0;
    if (ins->once == EZ2_FLOW_ONCE_CREDIT && ins->fired_credit > 0)
        return 0;
    for (i = 0; i < ins->nwhen; i++)
        if (!when_holds(ins->when[i], ctx))
            return 0;
    return 1;
}

void ez2_flow_new_credit(ez2_flow *flow)
{
    int i;
    if (flow)
        for (i = 0; i < flow->n; i++)
            flow->insert[i].fired_credit = 0;
}

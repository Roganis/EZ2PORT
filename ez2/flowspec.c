/* The flow file reader. See flowspec.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "flowspec.h"
#include "mode.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A variant line: the later file's value replaces the earlier one's. */
static int set_variant(ez2_flow *flow, const char *sec, const char *key, const char *value)
{
    char full[sizeof flow->variant[0].key];
    int i;

    snprintf(full, sizeof full, "%s.%s", sec, key);
    for (i = 0; i < flow->nvariant; i++)
        if (ez2_ci_equal(flow->variant[i].key, full))
            break;
    if (i == flow->nvariant) {
        if (flow->nvariant >= EZ2_FLOW_VARIANTS)
            return 0;
        flow->nvariant++;
    }
    snprintf(flow->variant[i].key, sizeof flow->variant[i].key, "%s", full);
    snprintf(flow->variant[i].value, sizeof flow->variant[i].value, "%s", value);
    return 1;
}

int ez2_flow_parse(const char *text, size_t n, ez2_flow *flow)
{
    char *buf = (char *)malloc(n + 1), *line, *save = 0;
    ez2_flow_insert *cur = 0;
    char vsec[24] = "";                 /* a `[screen]` variant section */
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
            int where;
            cur = 0;
            vsec[0] = 0;
            if (!end) continue;
            *end = 0;
            dot = strchr(line + 1, '.');
            if (!dot) {
                snprintf(vsec, sizeof vsec, "%s", ez2_trim(line + 1));
                continue;
            }
            *dot = 0;
            if (ez2_ci_equal(line + 1, "overlay"))
                where = EZ2_FLOW_OVERLAY;
            else if (ez2_ci_equal(line + 1, "skip"))
                where = EZ2_FLOW_SKIP;
            else if (ez2_ci_equal(line + 1, "insert"))
                where = EZ2_FLOW_AFTER;
            else
                continue;
            if (flow->n >= EZ2_FLOW_MAX)
                continue;
            cur = &flow->insert[flow->n++];
            memset(cur, 0, sizeof *cur);
            snprintf(cur->name, sizeof cur->name, "%s", ez2_trim(dot + 1));
            cur->where = where;
            added++;
            continue;
        }
        if ((eq = strchr(line, '=')) == 0)
            continue;
        *eq = 0;
        ez2_trim(line);
        ez2_trim(eq + 1);
        if (!cur) {
            if (vsec[0] && set_variant(flow, vsec, line, eq + 1))
                added++;
            continue;
        }
        if (ez2_ci_equal(line, "screen")) {
            /* a skip names the screen it removes: its point */
            if (cur->where == EZ2_FLOW_SKIP)
                snprintf(cur->point, sizeof cur->point, "%s", eq + 1);
            else
                snprintf(cur->screen, sizeof cur->screen, "%s", eq + 1);
        } else if (cur->where != EZ2_FLOW_SKIP &&
                   (ez2_ci_equal(line, "before") || ez2_ci_equal(line, "after") ||
                    ez2_ci_equal(line, "on"))) {
            if (cur->where != EZ2_FLOW_OVERLAY)
                cur->where = ez2_ci_equal(line, "before") ? EZ2_FLOW_BEFORE : EZ2_FLOW_AFTER;
            snprintf(cur->point, sizeof cur->point, "%s", eq + 1);
        } else if (ez2_ci_equal(line, "mode")) {
            snprintf(cur->mode, sizeof cur->mode, "%s", eq + 1);
        } else if (ez2_ci_equal(line, "name")) {
            cur->name_rule = ez2_ci_equal(eq + 1, "none") ? EZ2_FLOW_NAME_NONE : EZ2_FLOW_NAME_LAST;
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

    if (!ins || ins->where != where || !ez2_ci_equal(ins->point, point))
        return 0;
    if (where == EZ2_FLOW_SKIP ? ez2_flow_check(ins) != 0 : !ins->screen[0])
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

/* THE POINTS, in a credit's order (tools/ez2play/main.c): the warning (or
 * its short form on a later credit), the title, the mode select and the
 * mode intro; the Radio modes' channel select and eyecatch; then per stage
 * the song select, the play, the result, the Radio total, the ranking and
 * name entry, the interlude (one player) or mode intro (two) between
 * stages; game over on a death; the ending; and the test menu off the
 * title. Skippable ones per MODDING.md 5.2 R1. */
#define B EZ2_FLOW_HOOK_BEFORE
#define A EZ2_FLOW_HOOK_AFTER
#define O EZ2_FLOW_HOOK_OVERLAY
#define S EZ2_FLOW_HOOK_SKIP
static const ez2_flow_point k_points[] = {
    { "warning",      S,         0      },
    { "warningshort", S,         0      },
    { "title",        A,         0      },
    { "mode",         B | A | S, "mode" },
    { "channel",      0,         0      },
    { "eyecatch",     S,         0      },
    { "select",       B | A,     0      },
    { "play",         B | A | O, 0      },
    { "result",       A | S,     0      },
    { "totalresult",  S,         0      },
    { "ranking",      S,         0      },
    { "name",         S,         "name" },
    { "interlude",    S,         0      },
    { "modeintro",    S,         0      },
    { "gameover",     B | S,     0      },
    { "ending",       B | S,     0      },
    { "test",         0,         0      },
};
#undef B
#undef A
#undef O
#undef S

const ez2_flow_point *ez2_flow_points(int *n)
{
    if (n)
        *n = (int)(sizeof k_points / sizeof k_points[0]);
    return k_points;
}

const ez2_flow_point *ez2_flow_point_find(const char *name)
{
    size_t i;

    for (i = 0; name && i < sizeof k_points / sizeof k_points[0]; i++)
        if (ez2_ci_equal(name, k_points[i].name))
            return &k_points[i];
    return 0;
}

int ez2_flow_skippable(const char *point)
{
    const ez2_flow_point *p = ez2_flow_point_find(point);

    return p && (p->hooks & EZ2_FLOW_HOOK_SKIP);
}

const char *ez2_flow_check(const ez2_flow_insert *ins)
{
    if (!ins)
        return "nothing";
    if (ins->where != EZ2_FLOW_SKIP) {
        const ez2_flow_point *p = ez2_flow_point_find(ins->point);
        unsigned want = ins->where == EZ2_FLOW_OVERLAY ? EZ2_FLOW_HOOK_OVERLAY
                      : ins->where == EZ2_FLOW_BEFORE  ? EZ2_FLOW_HOOK_BEFORE
                                                       : EZ2_FLOW_HOOK_AFTER;

        if (!ins->screen[0])
            return "no screen =";
        if (!p)
            return "no such point";
        if (!(p->hooks & want))
            return ins->where == EZ2_FLOW_OVERLAY
                       ? "nothing is overlaid at that point (only the play)"
                       : "nothing runs on that side of that point";
        return 0;
    }
    if (!ins->point[0])
        return "no screen = to skip";
    if (!ez2_flow_skippable(ins->point))
        return "that screen is never skipped (the title, channel select, "
               "song select, play and test menu stay)";
    if (ez2_ci_equal(ins->point, "mode")) {
        ez2_mode m = ez2_mode_from_name(ins->mode);

        if (!ins->mode[0])
            return "skipping the mode select needs mode = (the mode to play)";
        if (m == EZ2_MODE_UNKNOWN || m == EZ2_MODE_ANDROMEDA)
            return "mode = is not a mode the mode select offers";
    }
    return 0;
}

/* The variants the port plays, and their values; the first is the
 * original's (SKIN-TREE-ROADMAP.md B). */
static const struct { const char *key; const char *values[4]; } k_variants[] = {
    { "select.difficulty", { "page", "none" } },
};

const char *ez2_flow_variant_check(const ez2_flow_variant *v)
{
    size_t i, k;

    for (i = 0; v && i < sizeof k_variants / sizeof k_variants[0]; i++)
        if (ez2_ci_equal(v->key, k_variants[i].key)) {
            for (k = 0; k < 4 && k_variants[i].values[k]; k++)
                if (ez2_ci_equal(v->value, k_variants[i].values[k]))
                    return 0;
            return "not one of this variant's values";
        }
    return "no such variant";
}

const char *ez2_flow_variant_get(const ez2_flow *flow, const char *key)
{
    int i;

    for (i = 0; flow && i < flow->nvariant; i++)
        if (ez2_ci_equal(flow->variant[i].key, key))
            return ez2_flow_variant_check(&flow->variant[i]) ? 0 : flow->variant[i].value;
    return 0;
}

size_t ez2_flow_points_print(char *out, size_t n)
{
    size_t len = 0, i, v, k;
    char line[256];

    if (out && n)
        out[0] = 0;
    for (i = 0; i < sizeof k_points / sizeof k_points[0]; i++) {
        const ez2_flow_point *p = &k_points[i];
        char hooks[48] = "", vars[160] = "";
        size_t w;

        if (p->hooks & EZ2_FLOW_HOOK_BEFORE)  strcat(hooks, ",before");
        if (p->hooks & EZ2_FLOW_HOOK_AFTER)   strcat(hooks, ",after");
        if (p->hooks & EZ2_FLOW_HOOK_OVERLAY) strcat(hooks, ",overlay");
        if (p->hooks & EZ2_FLOW_HOOK_SKIP)    strcat(hooks, ",skip");
        /* the point's variants: k_variants' keys `<point>.<key>` */
        for (v = 0; v < sizeof k_variants / sizeof k_variants[0]; v++) {
            const char *key = k_variants[v].key;
            size_t pl = strlen(p->name);

            if (strncmp(key, p->name, pl) != 0 || key[pl] != '.')
                continue;
            w = strlen(vars);
            snprintf(vars + w, sizeof vars - w, "%s%s:", w ? "," : "", key + pl + 1);
            for (k = 0; k < 4 && k_variants[v].values[k]; k++) {
                w = strlen(vars);
                snprintf(vars + w, sizeof vars - w, "%s%s", k ? "|" : "",
                         k_variants[v].values[k]);
            }
        }
        snprintf(line, sizeof line, "%s hooks=%s needs=%s variants=%s\n", p->name,
                 hooks[0] ? hooks + 1 : "-", p->needs ? p->needs : "-",
                 vars[0] ? vars : "-");
        w = strlen(line);
        if (out && len + w < n)
            memcpy(out + len, line, w + 1);
        len += w;
    }
    return len;
}

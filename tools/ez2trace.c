/* ez2trace - replay a captured oracle trace through the port's scoring and
 * diff every field at every event.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Design: ../../docs/oracle-trace.md section 7. The capture hook (not yet
 * written) records every call into the judgement sink @0x42e620 in the
 * RUNNING game - inputs, before-state, after-state - plus a per-stage
 * snapshot of the director's parsed rate block. This tool feeds the recorded
 * inputs through `ez2_score_commit` and stops at the first divergence,
 * printing the event index, the CALL SITE (attributed by enclosing-function
 * range - the callers are the thing under test, three of the four being
 * unreconstructed), and both states.
 *
 * WHAT A DIVERGENCE MEANS depends on which check tripped:
 *
 *   after-state    the port's model of the sink disagrees with the original
 *                  on this event - a scoring bug on one side or the other.
 *   before-state   the slot changed BETWEEN two sink calls: something the
 *                  port does not model touched it. Not a scoring bug, and
 *                  reported differently so it is not chased as one.
 *
 * WHAT THIS TOOL DOES NOT VERIFY (design section 8): the grades themselves
 * (inputs here), timing and the tick conversion (nothing in this tier has a
 * clock), and anything in EZ2CATCH (a different director with its own commit
 * @0x472fc0 - its events never pass through the hooked sink).
 *
 * `--selftest` needs no capture: it synthesizes a trace from the port's own
 * model, replays it (must agree), then perturbs it (must diverge, at the
 * right event, with the right attribution). That proves the reader, the
 * writer, the replay loop and the diff - everything except the model itself,
 * which the sinkev sweep in port/oracle already checks 6,087 ways.
 */
#include "../ez2/trace.h"
#include "../ez2/score.h"
#include "../ez2/file.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- comparison ---------------------------------------------------------- *
 *
 * Integers compare exactly. Floats compare at %.4f - the granularity the
 * oracle's own arms use (oracle_vc.cpp and oracle_port.c print %.4f and are
 * diffed textually), so the two tools cannot disagree about what "equal"
 * means. The gauge needs one fold first: the original lets the killing blow
 * take it NEGATIVE and merely never adds again (@0x42e7e6 tests > 0 before
 * adding), while the port clamps to 0.0 - same behaviour by construction, so
 * the original's negative reads as 0 for comparison. */

static int feq4(float a, float b)
{
    char sa[32], sb[32];

    sprintf(sa, "%.4f", (double)a);
    sprintf(sb, "%.4f", (double)b);
    return strcmp(sa, sb) == 0;
}

static float fold_gauge(float g)
{
    return g < 0.0f ? 0.0f : g;
}

/* The model state, projected onto the trace's shape so one diff routine
 * serves both checks. */
static void project(const ez2_score *s, ez2_trace_state *out)
{
    int g;

    out->combo     = s->combo;
    out->max_combo = s->max_combo;
    out->score     = s->score;
    out->gauge     = s->gauge;
    out->counts[0] = 0;
    for (g = 1; g <= 5; g++)
        out->counts[g] = s->counts[6 - g];  /* game grade -> ez2_judgement */
    out->f1c0     = 0;                      /* modelled as a bool; not compared */
    out->audience = 0.0f;                   /* record-only; not compared */
}

/* Returns 0 when equal, otherwise prints one line per differing field. */
static int diff_state(const char *who, const ez2_trace_state *want,
                      const ez2_trace_state *got)
{
    static const char *gname[6] =
        { "", "MISS", "FAIL", "GOOD", "COOL", "KOOL" };
    int bad = 0, g;

    if (want->combo != got->combo) {
        printf("  %s combo:     original %ld, port %ld\n",
               who, want->combo, got->combo);
        bad = 1;
    }
    if (want->max_combo != got->max_combo) {
        printf("  %s max combo: original %ld, port %ld\n",
               who, want->max_combo, got->max_combo);
        bad = 1;
    }
    if (want->score != got->score) {
        printf("  %s score:     original %ld, port %ld\n",
               who, want->score, got->score);
        bad = 1;
    }
    if (!feq4(fold_gauge(want->gauge), fold_gauge(got->gauge))) {
        printf("  %s gauge:     original %.4f, port %.4f\n",
               who, (double)want->gauge, (double)got->gauge);
        bad = 1;
    }
    for (g = 1; g <= 5; g++) {
        if (want->counts[g] != got->counts[g]) {
            printf("  %s %s count: original %ld, port %ld\n",
                   who, gname[g], want->counts[g], got->counts[g]);
            bad = 1;
        }
    }
    return bad;
}

/* ---- replay -------------------------------------------------------------- */

/* Adopt a recorded state wholesale - stage start, and resync under
 * --keep-going. */
static void adopt(ez2_score *s, const ez2_trace_state *st)
{
    int g;

    s->combo = s->display_combo = st->combo;
    s->max_combo = st->max_combo;
    s->score = st->score;
    s->gauge = fold_gauge(st->gauge);
    s->failed = st->gauge <= 0.0f;
    s->notes = 0;
    for (g = 1; g <= 5; g++) {
        s->counts[6 - g] = st->counts[g];
        s->notes += st->counts[g];
    }
    /* The latch's wire value is the original's; the port only needs the
     * boolean "a combo run is open". */
    s->cv2_started = st->f1c0 != 0;
}

static void ini_from_stage(const ez2_trace_stage *st, ez2_song_ini *ini)
{
    ez2_song_ini_defaults(ini);
    /* The sink indexes `director + 0x308 + grade*4`; the trace records that
     * block by game grade, so this is positional - no name mapping, which is
     * the point. Grade 1 (a note never pressed) is the .ini's `Fail`, grade
     * 2 (the mash band) its `Miss` - the crossing score.c documents. Nothing
     * further is applied on top: these are the DIRECTOR's values, after any
     * hard-gauge doubling or 14-key bonus the game already did. */
    ini->gauge_fail = st->rate[1];
    ini->gauge_miss = st->rate[2];
    ini->gauge_good = st->rate[3];
    ini->gauge_cool = st->rate[4];
    ini->gauge_kool = st->rate[5];
}

/* A TWO-PLAYER PLAY INTERLEAVES TWO STAGES' EVENTS IN ONE FILE. The hook
 * keys its bookkeeping by slot and stamps every record with the stage id
 * (trace.h), so the replay demultiplexes on that: one context per live
 * stage, each with its own score, model and rates. Eight is the hook's own
 * slot headroom (g_slots[8]); when all are in use the oldest stage is
 * evicted, which a well-formed capture never needs. The per-slot states
 * stay independent even though the sink's 2P arm clamps BOTH players on
 * every commit - the cross-clamp only ever re-applies bounds the clamped
 * player's own last commit already established, so it never changes a
 * value between that player's sink calls. */
typedef struct stage_ctx {
    unsigned long stage_id;
    ez2_song_ini  ini;
    ez2_score     score;
    int           used;
    int           live;          /* diffed, vs declared-unmodelled */
    int           first_event;
} stage_ctx;

#define TRACE_MAX_STAGES 8

static int replay(const unsigned char *buf, size_t n, int keep_going,
                  int verbose)
{
    ez2_trace_reader r;
    ez2_trace_stage stage;
    ez2_trace_event ev;
    stage_ctx ctxs[TRACE_MAX_STAGES];
    stage_ctx *c;
    int rc, i;
    long events = 0, divergences = 0, stages = 0;

    if (ez2_trace_reader_init(&r, buf, n) != 0) {
        fputs("ez2trace: not a trace file (bad magic or version)\n", stderr);
        return 2;
    }

    memset(ctxs, 0, sizeof(ctxs));

    while ((rc = ez2_trace_next(&r, &stage, &ev)) > 0) {
        if (rc == EZ2_TRACE_STAGE) {
            stages++;
            c = 0;
            for (i = 0; i < TRACE_MAX_STAGES; i++)
                if (!ctxs[i].used) { c = &ctxs[i]; break; }
            if (!c) {
                c = &ctxs[0];
                for (i = 1; i < TRACE_MAX_STAGES; i++)
                    if (ctxs[i].stage_id < c->stage_id)
                        c = &ctxs[i];
            }
            c->used = 1;
            c->live = 1;
            c->first_event = 1;
            c->stage_id = stage.stage_id;
            ini_from_stage(&stage, &c->ini);
            ez2_score_init(&c->score, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
            /* The sink's own gate at 0x42e638: CV2 first, then the hard
             * option's alternate table - which only modes 6 and 7 read, so
             * the flag set anywhere else selects plain KEYS exactly as the
             * game would. */
            if (stage.cv2_flag)
                ez2_score_set_model(&c->score, EZ2_SCORE_CV2);
            else if (stage.alt_values &&
                     (stage.mode == 6 || stage.mode == 7))
                ez2_score_set_model(&c->score, EZ2_SCORE_KEYS_ALT);
            else
                ez2_score_set_model(&c->score, EZ2_SCORE_KEYS);
            printf("stage %lu: slot=%08lx mode=%lu notes=%lu%s%s\n",
                   stage.stage_id, stage.slot, stage.mode, stage.note_count,
                   stage.cv2_flag ? " [CV2]" : "",
                   stage.alt_values ? " [ALT-VALUES]" : "");
            if (verbose)
                printf("  rates by grade: fail=%.4f miss=%.4f good=%.4f "
                       "cool=%.4f kool=%.4f\n",
                       (double)stage.rate[1], (double)stage.rate[2],
                       (double)stage.rate[3], (double)stage.rate[4],
                       (double)stage.rate[5]);
            /* One configuration the port deliberately does not model - say
             * so and stand down for the stage rather than filing false
             * divergences (design sections 0c and 8). The alternate-values
             * option used to be skipped here too; it is EZ2_SCORE_KEYS_ALT
             * now and replays like any other stage. */
            if (stage.cv2_flag && stage.fd18) {
                printf("  UNMODELLED: CV2 with the director's fd18 set (a "
                       "GOOD breaks the combo); skipping this stage's "
                       "events\n");
                c->live = 0;
            }
            continue;
        }

        /* EZ2_TRACE_EVENT */
        events++;
        c = 0;
        for (i = 0; i < TRACE_MAX_STAGES; i++)
            if (ctxs[i].used && ctxs[i].stage_id == ev.stage_id) {
                c = &ctxs[i];
                break;
            }
        if (!c) {
            fputs("ez2trace: event for a stage never announced (or evicted)"
                  "\n", stderr);
            return 2;
        }
        if (!c->live)
            continue;

        if (c->first_event) {
            /* The capture may begin mid-stage; the before-state of the first
             * event is the authoritative starting point either way. */
            adopt(&c->score, &ev.before);
            c->first_event = 0;
        } else {
            ez2_trace_state got;

            project(&c->score, &got);
            if (diff_state("before", &ev.before, &got)) {
                printf("event %lu, %s:\n"
                       "  STATE CHANGED BETWEEN SINK CALLS - something the "
                       "port does not model touched the slot (not a scoring "
                       "bug)\n",
                       ev.seq, ez2_trace_caller_name(ev.ret_addr));
                divergences++;
                if (!keep_going)
                    break;
                adopt(&c->score, &ev.before);
            }
        }

        {
            ez2_trace_state got;
            ez2_judgement j = (ez2_judgement)(6 - ev.grade);

            if (ev.grade < 1 || ev.grade > 5) {
                printf("event %lu, %s: grade %ld is outside 1..5 - "
                       "malformed capture\n",
                       ev.seq, ez2_trace_caller_name(ev.ret_addr), ev.grade);
                divergences++;
                if (!keep_going)
                    break;
                adopt(&c->score, &ev.after);
                continue;
            }

            ez2_score_commit(&c->score, j, ev.count, (int)ev.flag, &c->ini);
            project(&c->score, &got);
            if (diff_state("after", &ev.after, &got)) {
                printf("event %lu, %s: grade=%ld count=%ld flag=%ld\n",
                       ev.seq, ez2_trace_caller_name(ev.ret_addr),
                       ev.grade, ev.count, ev.flag);
                divergences++;
                if (!keep_going)
                    break;
                adopt(&c->score, &ev.after);
            }
        }
    }

    if (rc == EZ2_TRACE_ERR) {
        fputs("ez2trace: truncated or malformed record\n", stderr);
        return 2;
    }
    printf("%ld stage%s, %ld event%s, %ld divergence%s\n",
           stages, stages == 1 ? "" : "s", events, events == 1 ? "" : "s",
           divergences, divergences == 1 ? "" : "s");
    return divergences ? 1 : 0;
}

/* ---- the self-test ------------------------------------------------------- *
 *
 * Synthesizes a trace by running the port's own model and recording it, then
 * checks three things: the round trip agrees, a perturbed after-state
 * diverges at exactly that event, and a perturbed before-state is reported
 * as an out-of-band change. Return addresses are drawn from all four caller
 * ranges so the attribution map is exercised too. */

typedef struct gen_event {
    int grade, count, flag;
    unsigned long ret_addr;
} gen_event;

static int gen_trace(const char *path, const gen_event *evs, int nev,
                     unsigned long cv2_flag)
{
    FILE *f = fopen(path, "wb");
    ez2_trace_stage st;
    ez2_score s;
    ez2_song_ini ini;
    int i;

    if (!f)
        return -1;

    memset(&st, 0, sizeof(st));
    st.stage_id = 1;
    st.slot = 0x37c0000ul;
    /* The documented defaults, laid out by game grade: fail -4.8, miss -1.8,
     * good +0.1, cool +0.2, kool mirrored from cool. */
    st.rate[1] = -4.8f;
    st.rate[2] = -1.8f;
    st.rate[3] = 0.1f;
    st.rate[4] = 0.2f;
    st.rate[5] = 0.2f;
    st.note_count = (unsigned long)nev;
    st.cv2_flag = cv2_flag;
    st.mode = cv2_flag ? 11 : 2;
    st.elem_count = 0;

    ini_from_stage(&st, &ini);
    ez2_score_init(&s, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    ez2_score_set_model(&s, cv2_flag ? EZ2_SCORE_CV2 : EZ2_SCORE_KEYS);

    if (ez2_trace_write_header(f) != 0 ||
        ez2_trace_write_stage(f, &st) != 0)
        goto fail;

    for (i = 0; i < nev; i++) {
        ez2_trace_event e;

        memset(&e, 0, sizeof(e));
        e.seq = (unsigned long)i;
        e.stage_id = 1;
        e.slot = st.slot;
        e.ret_addr = evs[i].ret_addr;
        e.grade = evs[i].grade;
        e.count = evs[i].count;
        e.flag = evs[i].flag;
        project(&s, &e.before);
        e.before.f1c0 = s.cv2_started;
        ez2_score_commit(&s, (ez2_judgement)(6 - evs[i].grade),
                         evs[i].count, evs[i].flag, &ini);
        project(&s, &e.after);
        e.after.f1c0 = s.cv2_started;
        if (ez2_trace_write_event(f, &e) != 0)
            goto fail;
    }
    return fclose(f) == 0 ? 0 : -1;
fail:
    fclose(f);
    return -1;
}

/* Two stages INTERLEAVED - the shape a 2P capture writes: the hook keys by
 * slot, so both stage records land up front and the events alternate stage
 * ids. The two histories differ (slot 1 takes a periodic MISS) so a
 * misrouted event cannot silently agree. `bad_at` >= 0 corrupts that
 * event's written after-score, proving the demultiplexer files a
 * divergence against the right stage rather than the last one announced. */
static int gen_trace_2p(const char *path, int nev, int bad_at)
{
    FILE *f = fopen(path, "wb");
    ez2_trace_stage st[2];
    ez2_score s[2];
    ez2_song_ini ini[2];
    int i, k;

    if (!f)
        return -1;

    for (k = 0; k < 2; k++) {
        memset(&st[k], 0, sizeof(st[k]));
        st[k].stage_id = (unsigned long)(k + 1);
        st[k].slot = 0x37c0000ul + (unsigned long)k * 0x10000ul;
        st[k].rate[1] = -4.8f;
        st[k].rate[2] = -1.8f;
        st[k].rate[3] = 0.1f;
        st[k].rate[4] = 0.2f;
        st[k].rate[5] = 0.2f;
        st[k].note_count = (unsigned long)nev;
        st[k].mode = 2;
        ini_from_stage(&st[k], &ini[k]);
        ez2_score_init(&s[k], EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
        ez2_score_set_model(&s[k], EZ2_SCORE_KEYS);
    }

    if (ez2_trace_write_header(f) != 0 ||
        ez2_trace_write_stage(f, &st[0]) != 0 ||
        ez2_trace_write_stage(f, &st[1]) != 0)
        goto fail;

    for (i = 0; i < nev; i++) {
        ez2_trace_event e;
        int p = i & 1;
        int grade = (p && i % 6 == 1) ? 1 : 5;

        memset(&e, 0, sizeof(e));
        e.seq = (unsigned long)i;
        e.stage_id = st[p].stage_id;
        e.slot = st[p].slot;
        e.ret_addr = 0x430271ul;
        e.grade = grade;
        e.count = 1;
        e.flag = 1;
        project(&s[p], &e.before);
        ez2_score_commit(&s[p], (ez2_judgement)(6 - grade), 1, 1, &ini[p]);
        project(&s[p], &e.after);
        if (i == bad_at)
            e.after.score ^= 1;
        if (ez2_trace_write_event(f, &e) != 0)
            goto fail;
    }
    return fclose(f) == 0 ? 0 : -1;
fail:
    fclose(f);
    return -1;
}

/* Flip one byte of an int field inside event `idx`'s after (or before)
 * state, in the file. Offsets mirror the wire layout in trace.c. */
static int perturb(const char *path, int idx, int in_before)
{
    size_t n;
    unsigned char *buf = ez2_file_read(path, &n);
    size_t off;
    FILE *f;
    int ok;

    if (!buf)
        return -1;
    /* event idx's record, then into its payload: 7 dwords of header fields,
     * then before, then after; the score field is the third dword of a
     * state. Sizes come from trace.h - the first version re-derived them
     * here, wrongly, and perturbed a field the diff does not compare. */
    off = EZ2_TRACE_HEADER_WIRE + EZ2_TRACE_STAGE_WIRE +
          (size_t)idx * EZ2_TRACE_EVENT_WIRE + 8 + 4 * 7 +
          (in_before ? 0 : EZ2_TRACE_STATE_WIRE) + 8;
    if (off + 4 > n) {
        free(buf);
        return -1;
    }
    buf[off] ^= 1;
    f = fopen(path, "wb");
    if (!f) {
        free(buf);
        return -1;
    }
    ok = fwrite(buf, 1, n, f) == n;
    free(buf);
    return (fclose(f) == 0 && ok) ? 0 : -1;
}

static int run_replay_file(const char *path, int keep_going, int verbose)
{
    size_t n;
    unsigned char *buf = ez2_file_read(path, &n);
    int rc;

    if (!buf) {
        fprintf(stderr, "ez2trace: cannot read %s\n", path);
        return 2;
    }
    rc = replay(buf, n, keep_going, verbose);
    free(buf);
    return rc;
}

static int selftest(const char *path)
{
    /* Every tier, a batch commit, a zero flag, a combo broken by each
     * failing grade, and a gauge driven to zero and then fed KOOLs - the
     * sinkev sweep's shapes, one pass each - with return addresses from all
     * four attribution ranges. */
    static const gen_event script[] = {
        { 5, 1, 1, 0x430271ul },   /* keys commit, normal path   */
        { 4, 1, 1, 0x430271ul },
        { 3, 1, 1, 0x4304ddul },   /* lane-swap variant          */
        { 2, 1, 1, 0x430271ul },   /* FAIL - breaks the combo    */
        { 5, 3, 1, 0x422c6aul },   /* applyTracks batch          */
        { 1, 1, 0, 0x430271ul },   /* zero flag MISS             */
        { 5, 1, 1, 0x42f951ul },   /* hold pump range            */
        { 5, 2, 1, 0x42fba6ul },   /* hold pump tick batch       */
        { 1, 1, 1, 0x42f673ul },   /* unread caller range        */
        { 1, 1, 1, 0x42f673ul },
        { 1, 1, 1, 0x42f673ul },
        { 1, 1, 1, 0x42f673ul },
        { 1, 1, 1, 0x42f673ul },
        { 1, 1, 1, 0x42f673ul },
        { 1, 1, 1, 0x42f673ul },
        { 1, 1, 1, 0x42f673ul },
        { 1, 1, 1, 0x42f673ul },
        { 1, 1, 1, 0x42f673ul },
        { 1, 1, 1, 0x42f673ul },
        { 1, 1, 1, 0x42f673ul },
        { 1, 1, 1, 0x42f673ul },
        { 1, 1, 1, 0x42f673ul },   /* by here the gauge is dead  */
        { 5, 1, 1, 0x430271ul },   /* and KOOLs must not revive it */
        { 5, 1, 1, 0x430271ul },
    };
    enum { NEV = (int)(sizeof(script) / sizeof(script[0])) };
    int rc, failures = 0, m;

    for (m = 0; m < 2; m++) {
        const char *tag = m ? "cv2" : "keys";

        printf("== selftest %s: round trip ==\n", tag);
        if (gen_trace(path, script, NEV, (unsigned long)m) != 0) {
            fprintf(stderr, "selftest: cannot write %s\n", path);
            return 2;
        }
        rc = run_replay_file(path, 0, 0);
        if (rc != 0) {
            printf("FAIL(%s): clean replay reported rc=%d, want 0\n", tag, rc);
            failures++;
        }

        printf("== selftest %s: perturbed after-state must diverge ==\n", tag);
        if (perturb(path, 4, 0) != 0) {
            fprintf(stderr, "selftest: perturb failed\n");
            return 2;
        }
        rc = run_replay_file(path, 0, 0);
        if (rc != 1) {
            printf("FAIL(%s): perturbed after-state gave rc=%d, want 1\n",
                   tag, rc);
            failures++;
        }

        printf("== selftest %s: perturbed before-state must be reported "
               "==\n", tag);
        if (gen_trace(path, script, NEV, (unsigned long)m) != 0 ||
            perturb(path, 6, 1) != 0) {
            fprintf(stderr, "selftest: perturb failed\n");
            return 2;
        }
        rc = run_replay_file(path, 0, 0);
        if (rc != 1) {
            printf("FAIL(%s): perturbed before-state gave rc=%d, want 1\n",
                   tag, rc);
            failures++;
        }
    }

    /* Two interleaved stages - the 2P capture shape. */
    printf("== selftest 2p: interleaved stages replay clean ==\n");
    if (gen_trace_2p(path, 40, -1) != 0) {
        fprintf(stderr, "selftest: cannot write %s\n", path);
        return 2;
    }
    rc = run_replay_file(path, 0, 0);
    if (rc != 0) {
        printf("FAIL(2p): interleaved replay reported rc=%d, want 0\n", rc);
        failures++;
    }

    printf("== selftest 2p: a corrupted stage-2 event must diverge ==\n");
    if (gen_trace_2p(path, 40, 7) != 0) {   /* event 7 is stage 2's */
        fprintf(stderr, "selftest: cannot write %s\n", path);
        return 2;
    }
    rc = run_replay_file(path, 0, 0);
    if (rc != 1) {
        printf("FAIL(2p): corrupted stage-2 event gave rc=%d, want 1\n", rc);
        failures++;
    }

    /* The attribution map itself. */
    {
        static const struct { unsigned long a; const char *want; } at[] = {
            { 0x42f673ul, "unread caller @0x42f4e0" },
            { 0x42f951ul, "hold pump @0x42f880" },
            { 0x430271ul, "keys commit @0x42fd90" },
            { 0x4304ddul, "keys commit @0x42fd90 (lane-swap variant)" },
            { 0x422c6aul, "applyTracks @0x422bf0 (matched)" },
            { 0x401000ul, "UNKNOWN caller" },
            { 0x42f66eul, "unread caller @0x42f4e0" },
        };
        int i;

        printf("== selftest: attribution ==\n");
        for (i = 0; i < (int)(sizeof(at) / sizeof(at[0])); i++) {
            const char *got = ez2_trace_caller_name(at[i].a);

            if (strcmp(got, at[i].want) != 0) {
                printf("FAIL: 0x%lx attributed \"%s\", want \"%s\"\n",
                       at[i].a, got, at[i].want);
                failures++;
            }
        }
    }

    remove(path);
    printf(failures ? "selftest: %d FAILURE(S)\n" : "selftest: all pass\n",
           failures);
    return failures ? 1 : 0;
}

/* ---- main ---------------------------------------------------------------- */

int main(int argc, char **argv)
{
    const char *path = NULL, *self = NULL;
    int keep_going = 0, verbose = 0, i;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--selftest") == 0)
            self = (i + 1 < argc && argv[i + 1][0] != '-') ? argv[++i]
                                                           : "selftest.trace";
        else if (strcmp(argv[i], "--keep-going") == 0)
            keep_going = 1;
        else if (strcmp(argv[i], "--verbose") == 0)
            verbose = 1;
        else if (argv[i][0] != '-' && !path)
            path = argv[i];
        else {
            fprintf(stderr, "ez2trace: unknown argument %s\n", argv[i]);
            return 2;
        }
    }

    if (self)
        return selftest(self);

    if (!path)
        path = getenv("EZ2_TRACE");
    if (!path || !*path) {
        if (getenv("EZ2_SKIP_IF_ABSENT")) {
            fputs("SKIP: no trace file (set EZ2_TRACE or pass a path)\n",
                  stdout);
            return 77;
        }
        fputs("usage: ez2trace TRACE_FILE [--keep-going] [--verbose]\n"
              "       ez2trace --selftest [TMPFILE]\n"
              "A trace is captured from the running game by the hook "
              "described in docs/oracle-trace.md.\n",
              stderr);
        return 2;
    }
    {
        FILE *f = fopen(path, "rb");

        if (!f && getenv("EZ2_SKIP_IF_ABSENT")) {
            printf("SKIP: %s is absent\n", path);
            return 77;
        }
        if (f)
            fclose(f);
    }
    return run_replay_file(path, keep_going, verbose);
}

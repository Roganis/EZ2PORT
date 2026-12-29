/* The play field from the skin. See skin.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "skin.h"
#include <math.h>
#include "bga.h"
#include "../ez2/vfs.h"
#include "../ez2/scr.h"
#include "../platform/platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_LANES  EZ2_PVI_TRACKS
#define NOTE_FRAMES 8
#define BOMB_FRAMES 16
#define FONT_DIGITS 10
/* [JudgmentTex]'s plates, in ez2_skin.judge_plate */
enum { JPLATE_KOOL, JPLATE_COOL_FAST, JPLATE_COOL_SLOW, JPLATE_GOOD, JPLATE_MISS, JPLATE_FAIL };

typedef struct {
    EzTexture *press;                    /* PressKeyDownTexture */
    EzTexture *bar;                      /* PressBarTexture */
    EzTexture *note[NOTE_FRAMES];        /* NoteAniTexture prefix + 0..N */
    int        note_frames;
    /* THE PRESS BEAM - Panel::m42a450 @0x42a450 and TrackSink::m4299e0
     * @0x4299e0. `bar_h` is the original's ff4 (the level) and `bar_state`
     * its ff8: 0 idle and DRAWN NOT AT ALL, 1 growing, 2 shrinking. */
    float      bar_h;
    int        bar_state;
    int        bar_was_down;
    /* the bomb on this lane: which frame it is on, or -1 */
    int        bomb_frame;
    double     bomb_at;
} LaneTex;

struct ez2_skin {
    ez2_pvi   pvi;
    char      dir[1024];                 /* the panel directory */
    char      root[1024];
    LaneTex   lane[MAX_LANES];
    EzTexture *key_panel;
    EzTexture *light_back[EZ2_PVI_LIGHTS], *light_front[EZ2_PVI_LIGHTS];
    /* Where the paddle drawer last put the catcher (field x + paddle x):
     * the catch judgement plate rides it. */
    float      paddle_anchor;
    int        gf;                       /* the GF panel family: 5/6 panel and bar */
    /* [RubyGauge]: the BackStr chart and the item frames. */
    ez2_bga_clip *ruby_back;
    EzTexture *ruby_item[8];
    int        ruby_frames;
    /* [RubyKeyPanel]: the bitmap, and the FailStr chart that hides it while
     * it plays (Panel::m42d290 @0x42d290 draws the bitmap only when the
     * chart's refresh says it is idle). */
    EzTexture *ruby_key;
    ez2_bga_clip *ruby_fail;
    int        ruby_fail_active, ruby_fail_fresh;
    double     ruby_fail_at;
    EzTexture *gauge_back, *gauge_fill;
    EzTexture *left_back, *left_fill;           /* [ComboGauge] */
    EzTexture *speed_font[FONT_DIGITS + 1];     /* [Effector]: 0..9 and the point */
    int speed_pct;
    EzTexture *target;                   /* target bar frame 0 */
    EzTexture *target_frames[6];         /* target_bar_0..5, the cycling marker */
    int        target_style;             /* which [TargetBar] entry - the note skin's */
    float      lift;                     /* ez2_skin_set_lift */
    int        combo_fade, judge_fade;   /* ez2_skin_set_text_fade */
    int        omit_target;              /* the importer draws it on its own */
    int        target_count;
    /* The chart position and its beat, for the panel's counters keyed on
     * f28 % f2c: the bar's frame and the groove light's pulse. */
    int        chart_tick, chart_beat;
    /* EZ2CATCH's gauge as drawn (CatchPanel's f1b28, 0..100+), the frame it
     * was last stepped on, and the beat it last jolted on (f1b30). */
    float      gauge_disp;
    unsigned   gauge_frame;
    int        gauge_beat;
    int        gauge_seeded;
    EzTexture *measure[8];               /* the measure line's frames */
    int        measure_frames;
    double     beat_ms;                  /* the groove light's pulse period */
    EzTexture *score_font[FONT_DIGITS];
    /* [MaxCoolCombo] CARRIES ITS OWN FontTexture and it is not the score's.
     * The keys skins point both at the same prefix, so drawing the readout
     * in the score's font went unseen until CV2, whose panel asks for
     * `cv\mc_` at 11x13 beside a `cv\s_` score at 14x14. */
    EzTexture *mc_font[FONT_DIGITS];
    EzTexture *combo_font[FONT_DIGITS];
    EzTexture *bomb[BOMB_FRAMES];
    /* EZ2CATCH's LongNoteBomb (m4707c0): its frames, and which lanes have a
     * caught long fruit open (CatchPanel's ffc, ez2_skin_set_long_held). */
    /* EZ2CATCH's BLACK option: p_opaque.bmp, and whether it is up. */
    EzTexture *opaque;
    int        overlay;
    EzTexture *long_bomb[BOMB_FRAMES];
    int        long_bomb_frames;
    int        long_held[MAX_LANES];
    int        black;                    /* the Black panel loaded */
    int        long_tick[MAX_LANES];     /* the keys panel's own counter a lane:
                                          * it runs only while the lane is lit */
    EzTexture *auto_badge;               /* System\common\auto.bmp */
    int        auto_lane[MAX_LANES];     /* the auto assist's lanes */
    int        bomb_frames;
    ez2_bga_clip *judge_clip[6];         /* by ez2_judgement */
    /* [JudgmentTex]'s still plates, loaded with the skin and lent to the
     * judgement clips (JPLATE_*): a load per judgement read the disk on
     * every hit of the song. */
    EzTexture *judge_plate[6];
    ez2_bga_clip *combo_clip[4];         /* by digit count - 1 */
    /* EZ2CATCH's CHARACTER. The catch tree ships Catcher1..Catcher7, each a
     * two-frame 64x64 `bar####` with a `barm####` mask beside it - the same
     * mask-then-plate pair the disc and the bombs use. This is the thing the
     * player moves, and the port was drawing nothing at all. */
    EzTexture *catcher[2], *catcher_m[2];
    /* THE CATCHER IS A CLIP, not a pair of frames. See the load. */
    ez2_bga_clip *catcher_clip;
    int        judge_active;             /* which clip, or -1 */
    double     judge_at, combo_at, now, last;
    /* THE FIRST DRAW AFTER A JUDGEMENT IS THE CLIP'S FRAME 0. The original
     * resets the chart on the event and the next update draws it before
     * ticking it; the port stamps the event with the last tick's clock and
     * the tick that follows already puts the first draw on frame 1
     * (measured: its KOOL flash began at 23.2,277.4 171x45 where the
     * original's began at 12.5,277.5 192x48, then matched frame for
     * frame). So an event marks itself fresh and the next tick re-bases
     * it to the clock the draw will see. */
    int        judge_fresh, combo_fresh;
    int        combo_active;             /* which unit clip, or -1 */
    long       combo_shown;
    unsigned   frame;                    /* 60 Hz ticks elapsed - drives animations */
    int        tick_prev;                /* the tick the last ez2_skin_tick saw */
};

/* ---- resolution ----------------------------------------------------------- */

/* A skin path: relative to the panel directory, or - when it names a
 * `system\` tree the panel does not carry - to the asset root. `.bmp` is
 * tried as `.abm` first, which is what the tree ships. */
static int resolve(const ez2_skin *s, const char *ref, char *out, size_t n)
{
    char alt[EZ2_PVI_PATH + 8];
    int has_alt = ez2_scr_asset_name(ref, ".abm", alt, sizeof alt);

    if (!ref || !ref[0])
        return 0;
    if (has_alt && ez2_vfs_resolve(s->dir, alt, out, n)) return 1;
    if (ez2_vfs_resolve(s->dir, ref, out, n))            return 1;
    if (has_alt && ez2_vfs_resolve(s->root, alt, out, n)) return 1;
    if (ez2_vfs_resolve(s->root, ref, out, n))            return 1;
    return 0;
}

static EzTexture *tex(const ez2_skin *s, const char *ref)
{
    char full[2048];
    if (!resolve(s, ref, full, sizeof full))
        return 0;
    return ezTextureLoad(full);
}

/* `prefix` + N + ".bmp" for N = 0.., into out[], up to `max`. */
static int tex_series(const ez2_skin *s, const char *prefix, EzTexture **out, int max)
{
    int n = 0;
    char ref[EZ2_PVI_PATH + 16];

    if (!prefix || !prefix[0])
        return 0;
    for (n = 0; n < max; n++) {
        snprintf(ref, sizeof ref, "%s%d.bmp", prefix, n);
        out[n] = tex(s, ref);
        if (out[n] == 0)
            break;
    }
    return n;
}

/* The four corners ezDrawQuad wants, from an origin and a size: TL, TR, BR,
 * BL going round. */
static void quad_xywh(float *xy, float x, float y, float w, float h)
{
    xy[0] = x;     xy[1] = y;
    xy[2] = x + w; xy[3] = y;
    xy[4] = x + w; xy[5] = y + h;
    xy[6] = x;     xy[7] = y + h;
}

/* A skin clip with every picture loaded now: a clip opens lazy (O8) and
 * loads a frame's cells as it first draws them, which for the play field
 * meant the first GOOD, the first MISS, the first three-digit combo of every
 * stage reading the disk mid-song. */
static ez2_bga_clip *clip(const ez2_skin *s, const char *ref)
{
    char full[2048];
    ez2_bga_clip *c;

    if (!ref || !ref[0] || !ez2_vfs_resolve(s->dir, ref, full, sizeof full))
        return 0;
    c = ez2_bga_clip_open(full);
    ez2_bga_clip_load_all(c);
    return c;
}

/* The seven catchers' fallback frames do not share a spelling: Catcher1's
 * are bar0000/barm0000, 2..4 put the number in front, and the last three
 * are named for the character (smin_ counting from 1). */
void ez2_skin_set_catcher(ez2_skin *s, int n)
{
    static const struct { const char *plate, *mask; int first; } kFall[7] = {
        { "bar",      "barm",      0 }, { "2bar", "2barm", 0 },
        { "3bar",     "3barm",     0 }, { "4bar", "4barm", 0 },
        { "hero",     "herom",     0 }, { "princess", "princessm", 0 },
        { "smin_",    "smin_m",    1 },
    };
    char ref[64];
    ez2_bga_clip *c;
    int f;

    if (!s || n < 1 || n > 7)
        return;
    snprintf(ref, sizeof ref, "Catcher%d/Bar%d.str", n, n);
    c = clip(s, ref);
    if (!c)
        return;
    ez2_bga_clip_free(s->catcher_clip);
    s->catcher_clip = c;
    for (f = 0; f < 2; f++) {
        if (s->catcher[f])   ezTextureFree(s->catcher[f]);
        if (s->catcher_m[f]) ezTextureFree(s->catcher_m[f]);
        snprintf(ref, sizeof ref, "Catcher%d/%s%04d.bmp", n, kFall[n - 1].plate,
                 kFall[n - 1].first + f);
        s->catcher[f] = tex(s, ref);
        snprintf(ref, sizeof ref, "Catcher%d/%s%04d.bmp", n, kFall[n - 1].mask,
                 kFall[n - 1].first + f);
        s->catcher_m[f] = tex(s, ref);
    }
}

void ez2_skin_set_overlay(ez2_skin *s, int on)
{
    if (s)
        s->overlay = on ? 1 : 0;
}

int ez2_skin_is_black(const ez2_skin *s)
{
    return s && s->black;
}

void ez2_skin_set_auto(ez2_skin *s, int lane)
{
    if (!s || lane < 0 || lane >= MAX_LANES)
        return;
    s->auto_lane[lane] = 1;
    /* LoadPVI @0x42d700 loads it last, and a .pvi with a section the
     * original does not know never gets there (GAMEPLAY-AUDIT.md). */
    if (!s->auto_badge && s->pvi.foreign_sections == 0)
        s->auto_badge = tex(s, "system\\common\\auto.bmp");
}

/* m42d370 @0x42d370 on an assisted lane: the bomb, and back before the
 * judgement, the lamps and the combo. */
void ez2_skin_on_assist(ez2_skin *s, int lane)
{
    if (s && lane >= 0 && lane < MAX_LANES && s->bomb_frames > 0)
        s->lane[lane].bomb_at = s->now > 0.0 ? s->now : 1.0;
}

void ez2_skin_set_long_held(ez2_skin *s, int lane, int held)
{
    if (s && lane >= 0 && lane < MAX_LANES)
        s->long_held[lane] = held ? 1 : 0;
}

/* ---- load / free ----------------------------------------------------------- */

ez2_skin *ez2_skin_load(const char *root, const char *mode_name, int player)
{
    return ez2_skin_load_ex(root, mode_name, player, 0, 0, 1, 0);
}

ez2_skin *ez2_skin_load_ex(const char *root, const char *mode_name, int player,
                           int black, int note_style, int style, int cv2)
{
    ez2_skin *s = (ez2_skin *)calloc(1, sizeof *s);
    int i;

    if (s == 0)
        return 0;
    if (style < 1)
        style = 1;
    s->black = black != 0;
    if (!ez2_pvi_load_variant(root, mode_name, style, player, black, cv2, &s->pvi,
                              s->dir, sizeof s->dir)) {
        s->black = 0;
        /* The black spelling is not shipped for every mode - fall back to
         * the plain panel rather than to no field at all, and a style the
         * tree does not carry falls back to the first. */
        if ((!black || !ez2_pvi_load_variant(root, mode_name, style, player, 0, cv2,
                                             &s->pvi, s->dir, sizeof s->dir)) &&
            (style == 1 || !ez2_pvi_load_variant(root, mode_name, 1, player, 0, cv2,
                                                 &s->pvi, s->dir,
                                                 sizeof s->dir))) {
            free(s);
            return 0;
        }
    }
    if (note_style < 0)
        note_style = 0;
    snprintf(s->root, sizeof s->root, "%s", root);

    for (i = 0; i < MAX_LANES; i++) {
        const ez2_pvi_track *t = &s->pvi.tracks[i];
        LaneTex *L = &s->lane[i];

        L->bomb_frame = -1;
        if (!t->present || !t->enable)
            continue;
        L->press = tex(s, t->press_tex);
        L->bar   = tex(s, t->bar_tex);
        if (t->note_style_count > 0) {
            /* The note-style option: an out-of-range or unshipped style
             * falls back to the first, the way index 0 was hardcoded. */
            int st = (note_style < t->note_style_count) ? note_style : 0;

            L->note_frames = tex_series(s, t->note_tex[st], L->note,
                                        NOTE_FRAMES);
            if (L->note_frames == 0 && st != 0)
                L->note_frames = tex_series(s, t->note_tex[0], L->note,
                                            NOTE_FRAMES);
        }
    }
    if (s->pvi.key_panel.enable) s->key_panel   = tex(s, s->pvi.key_panel.bitmap);
    if (s->pvi.ruby_key.enable) {
        s->ruby_key = tex(s, s->pvi.ruby_key.bitmap);
        if (s->pvi.ruby_key.fail_str[0])
            s->ruby_fail = clip(s, s->pvi.ruby_key.fail_str);
    }
    s->ruby_fail_active = 0;
    {
        int li;
    
        for (li = 0; li < s->pvi.light_count; li++)
            if (s->pvi.lights[li].enable) {
                s->light_back[li]  = tex(s, s->pvi.lights[li].back);
                s->light_front[li] = s->pvi.lights[li].front[0]
                                   ? tex(s, s->pvi.lights[li].front) : 0;
            }
    }
    if (s->pvi.ruby.enable) {
        char full[EZ2_PVI_PATH + 64];

        /* Through the skin's own resolver: the Ruby style ships its chart
         * under its panel directory (rubymix\panel\system\gauge\). */
        if (s->pvi.ruby.back_str[0] &&
            resolve(s, s->pvi.ruby.back_str, full, sizeof full))
            s->ruby_back = ez2_bga_clip_open(full);
        if (s->pvi.ruby.item_tex[0]) {
            int want = s->pvi.ruby.max_frame > 0 ? s->pvi.ruby.max_frame : 4;

            if (want > (int)(sizeof s->ruby_item / sizeof s->ruby_item[0]))
                want = (int)(sizeof s->ruby_item / sizeof s->ruby_item[0]);
            s->ruby_frames = tex_series(s, s->pvi.ruby.item_tex, s->ruby_item, want);
        }
    }
    if (s->pvi.gauge.enable) {
        s->gauge_back = tex(s, s->pvi.gauge.back);
        s->gauge_fill = tex(s, s->pvi.gauge.gauge);
    }
    if (s->pvi.left_gauge.enable) {
        s->left_back = tex(s, s->pvi.left_gauge.back);
        s->left_fill = tex(s, s->pvi.left_gauge.gauge);
    }
    if (s->pvi.measure.enable && s->pvi.measure.style_count > 0)
        s->measure_frames = tex_series(s, s->pvi.measure.tex[0], s->measure,
                                       (int)(sizeof s->measure /
                                             sizeof s->measure[0]));
    if (s->pvi.target.enable && s->pvi.target.count > 0) {
        char ref[EZ2_PVI_PATH + 16];

        /* THE TARGET IS PER NOTE SKIN, AND THAT IS THE GHOST NOTE. The
         * section carries ONE ENTRY PER NoteAniTexture variant - twelve on
         * the keys styles - and they are not the same picture: the first
         * seven are the flat `target_bar_` at (460,363) 140x6, and the last
         * five are `target_circle_`, `target_disc_`, `target_star_`,
         * `target_turtle_` and `target_gem_`, 32 tall at y 341, which draw
         * the note's own shape sitting on the judgement line as the thing to
         * hit. Coord and Size differ per entry too. The port took bars[0]
         * always, so every skin past the sixth showed a flat bar where the
         * original shows the ghost of its note. */
        s->target_style = (note_style >= 0 && note_style < s->pvi.target.count)
                              ? note_style : 0;
        snprintf(ref, sizeof ref, "%s0.bmp",
                 s->pvi.target.bars[s->target_style].tex);
        s->target = tex(s, ref);
        /* THE MARKER CYCLES. Panel::m42bce0 @0x42bce0 draws f1854[frame]
         * with frame = cycleFrame(f28, f2c): the chart position modulo the
         * beat, scaled to six steps and stepped back one, floored at 0 -
         * so frame 0 shows for a third of the beat and 1..4 a sixth each
         * (measured: 0 for 166 ms, then 1, 2, 3, 4 for 83 ms each at 125
         * BPM). The port held frame 0. */
        s->target_count = tex_series(s, s->pvi.target.bars[s->target_style].tex,
                                     s->target_frames,
                                     (int)(sizeof s->target_frames / sizeof s->target_frames[0]));
    }
    if (s->pvi.score.enable)
        tex_series(s, s->pvi.score.tex, s->score_font, FONT_DIGITS);
    if (s->pvi.speed.enable)
        tex_series(s, s->pvi.speed.tex, s->speed_font, FONT_DIGITS + 1);
    if (s->pvi.max_combo.enable)
        tex_series(s, s->pvi.max_combo.tex, s->mc_font, FONT_DIGITS);
    if (s->pvi.combo.enable)
        tex_series(s, s->pvi.combo.font, s->combo_font, FONT_DIGITS);
    if (s->pvi.cool_bomb.enable && s->pvi.cool_bomb.style_count > 0)
        s->bomb_frames = tex_series(s, s->pvi.cool_bomb.tex[0], s->bomb, BOMB_FRAMES);
    if (s->pvi.long_bomb.enable && s->pvi.long_bomb.style_count > 0)
        s->long_bomb_frames = tex_series(s, s->pvi.long_bomb.tex[0],
                                         s->long_bomb, BOMB_FRAMES);
    /* THE CATCHER, when the tree has one. Catcher1 is the default set; the
     * song select's catcher option swaps it (ez2_skin_set_catcher). Its
     * absence is the ordinary case for every other mode, so a miss is
     * silent. */
    {
        int f;

        /* THE CATCHER IS A .str CLIP. `CatchPanel::LoadPVI`'s tail
         * (../../src/catchpanelgds.cpp:174) picks it AFTER the descriptor is
         * read, from the cabinet flag and the song, and attaches it to +0x28:
         *
         *     CV2       Catcher1\Bar1.str, or Catcher3\Bar3.str for the two
         *               songs 8ashtray-ca1 and therhythm-ca1
         *     otherwise Catcher%d\Bar%d.str with g_1b2efa0 + 1
         *
         * and `g_1b2efa0` is the catcher the song select's option stepper set
         * (`g_1b2efa0 = g_37dceb0`, ../../src/songselectupdate2.cpp:1322),
         * default 0 - so Catcher1, which is the one the owner confirmed is
         * right.
         *
         * Bar1.str is three layers over ELEVEN frames: layer 1 the two masks,
         * layer 2 the two plates, each keyed at blend 9/6 and 2/2 - the same
         * pair the port was blending by hand, but on the clip's own timing
         * rather than a flat alternation every twelve ticks. The textures stay
         * loaded as the fallback for a tree without the clip. */
        s->catcher_clip = clip(s, "Catcher1/Bar1.str");
        /* and CatchPanel's ctor's p_opaque.bmp (gamepanels.cpp:274), the
         * BLACK option's sheet */
        if (s->catcher_clip)
            s->opaque = tex(s, "p_opaque.bmp");
        for (f = 0; f < 2; f++) {
            char ref[64];

            snprintf(ref, sizeof ref, "Catcher1/bar%04d.bmp", f);
            s->catcher[f] = tex(s, ref);
            snprintf(ref, sizeof ref, "Catcher1/barm%04d.bmp", f);
            s->catcher_m[f] = tex(s, ref);
        }
    }
    if (s->pvi.judgment.enable) {
        s->judge_clip[EZ2_J_KOOL] = clip(s, s->pvi.judgment.kool);
        s->judge_clip[EZ2_J_COOL] = clip(s, s->pvi.judgment.cool);
        s->judge_clip[EZ2_J_GOOD] = clip(s, s->pvi.judgment.good);
        s->judge_clip[EZ2_J_FAIL] = clip(s, s->pvi.judgment.fail);
        s->judge_clip[EZ2_J_MISS] = clip(s, s->pvi.judgment.miss);
    }
    if (s->pvi.combo.enable)
        for (i = 0; i < 4; i++)
            s->combo_clip[i] = clip(s, s->pvi.combo.unit[i]);
    if (s->pvi.judgment.enable && s->pvi.judgment_tex.enable) {
        const char *plates[6];

        plates[JPLATE_KOOL]      = s->pvi.judgment_tex.kool;
        plates[JPLATE_COOL_FAST] = s->pvi.judgment_tex.cool_fast;
        plates[JPLATE_COOL_SLOW] = s->pvi.judgment_tex.cool_slow;
        plates[JPLATE_GOOD]      = s->pvi.judgment_tex.good;
        plates[JPLATE_MISS]      = s->pvi.judgment_tex.miss;
        plates[JPLATE_FAIL]      = s->pvi.judgment_tex.fail;
        for (i = 0; i < 6; i++)
            if (plates[i][0])
                s->judge_plate[i] = tex(s, plates[i]);
    }
    s->judge_active = -1;
    s->combo_active = -1;
    return s;
}

void ez2_skin_free(ez2_skin *s)
{
    int i, k;

    if (!s)
        return;
    for (i = 0; i < MAX_LANES; i++) {
        LaneTex *L = &s->lane[i];
        if (L->press) ezTextureFree(L->press);
        if (L->bar)   ezTextureFree(L->bar);
        for (k = 0; k < L->note_frames; k++)
            if (L->note[k]) ezTextureFree(L->note[k]);
    }
    if (s->key_panel)   ezTextureFree(s->key_panel);
    for (i = 0; i < EZ2_PVI_LIGHTS; i++) {
        if (s->light_back[i])  ezTextureFree(s->light_back[i]);
        if (s->light_front[i]) ezTextureFree(s->light_front[i]);
    }
    ez2_bga_clip_free(s->ruby_back);
    if (s->ruby_key) ezTextureFree(s->ruby_key);
    ez2_bga_clip_free(s->ruby_fail);
    for (i = 0; i < s->ruby_frames; i++)
        if (s->ruby_item[i]) ezTextureFree(s->ruby_item[i]);
    if (s->gauge_back)  ezTextureFree(s->gauge_back);
    if (s->auto_badge)  ezTextureFree(s->auto_badge);
    if (s->gauge_fill)  ezTextureFree(s->gauge_fill);
    if (s->left_back)   ezTextureFree(s->left_back);
    if (s->left_fill)   ezTextureFree(s->left_fill);
    for (k = 0; k <= FONT_DIGITS; k++)
        if (s->speed_font[k]) ezTextureFree(s->speed_font[k]);
    if (s->target)      ezTextureFree(s->target);
    for (i = 0; i < s->target_count; i++)
        if (s->target_frames[i]) ezTextureFree(s->target_frames[i]);
    for (i = 0; i < s->measure_frames; i++)
        if (s->measure[i]) ezTextureFree(s->measure[i]);
    for (k = 0; k < FONT_DIGITS; k++) {
        if (s->score_font[k]) ezTextureFree(s->score_font[k]);
        if (s->mc_font[k]) ezTextureFree(s->mc_font[k]);
        if (s->combo_font[k]) ezTextureFree(s->combo_font[k]);
    }
    {
        int cf;
        for (cf = 0; cf < 2; cf++) {
            if (s->catcher[cf])   ezTextureFree(s->catcher[cf]);
            if (s->catcher_m[cf]) ezTextureFree(s->catcher_m[cf]);
        }
    }
    if (s->opaque) ezTextureFree(s->opaque);
    for (k = 0; k < s->long_bomb_frames; k++)
        if (s->long_bomb[k]) ezTextureFree(s->long_bomb[k]);
    for (k = 0; k < s->bomb_frames; k++)
        if (s->bomb[k]) ezTextureFree(s->bomb[k]);
    for (k = 0; k < 6; k++)
        ez2_bga_clip_free(s->judge_clip[k]);
    for (k = 0; k < 6; k++)
        if (s->judge_plate[k]) ezTextureFree(s->judge_plate[k]);
    for (k = 0; k < 4; k++)
        ez2_bga_clip_free(s->combo_clip[k]);
    ez2_bga_clip_free(s->catcher_clip);
    free(s);
}

/* ---- geometry ------------------------------------------------------------- */

static float bar_y(const ez2_skin *s);   /* the target bar's row, see below */

static const ez2_pvi_track *track(const ez2_skin *s, int lane)
{
    if (!s || lane < 0 || lane >= MAX_LANES)
        return 0;
    return &s->pvi.tracks[lane];
}

int ez2_skin_lane_enabled(const ez2_skin *s, int lane)
{
    const ez2_pvi_track *t = track(s, lane);
    return t && t->present && t->enable;
}

float ez2_skin_lane_x(const ez2_skin *s, int lane)
{
    const ez2_pvi_track *t = track(s, lane);
    return t ? (float)t->x : 0.0f;
}

float ez2_skin_lane_w(const ez2_skin *s, int lane)
{
    const ez2_pvi_track *t = track(s, lane);
    return t ? (float)t->w : 0.0f;
}

/* THE FIELD'S HORIZONTAL EXTENT in design space - the min/max over the
 * enabled tracks, which is exactly the measurement ../WIDESCREEN.md part 2
 * took over all 712 shipped STYLE_*.pvi files. It is what decides which
 * screen edge this skin belongs to when the canvas is wider than 640.
 *
 * Tracks only, deliberately: the key panel, the gauge and the score plate sit
 * around the field and a couple of them poke past the screen edge already
 * (streetmix 2P's groove light is at x = 612 with the panel bitmap's width
 * unknown until it loads), so including them would blur the very margins the
 * rule reads. Returns 0 and leaves the outputs alone when there is no field. */
int ez2_skin_field_bounds(const ez2_skin *s, int *left, int *right)
{
    int i, lo = 0, hi = 0, seen = 0;

    if (!s)
        return 0;
    for (i = 0; i < MAX_LANES; i++) {
        const ez2_pvi_track *t = &s->pvi.tracks[i];
        int l, r;

        if (!t->present || !t->enable || t->w <= 0)
            continue;
        l = t->x;
        r = t->x + t->w;
        if (!seen || l < lo) lo = l;
        if (!seen || r > hi) hi = r;
        seen = 1;
    }
    if (!seen)
        return 0;
    if (left)  *left  = lo;
    if (right) *right = hi;
    return 1;
}

int ez2_skin_lane_width(const ez2_skin *s, int lane_count)
{
    int i;

    if (!s || lane_count <= 0)
        return lane_count > 0 ? 640 / lane_count : 44;
    /* m46d360 uses ONE width for the field; the .pvi's first enabled track
     * carries it. */
    for (i = 0; i < MAX_LANES; i++)
        if (s->pvi.tracks[i].present && s->pvi.tracks[i].enable &&
            s->pvi.tracks[i].w > 0)
            return s->pvi.tracks[i].w;
    return 640 / lane_count;
}

static void blit(EzTexture *t, float x, float y, float w, float h,
                 unsigned color, int src, int dst);

void ez2_skin_draw_paddle(ez2_skin *s, float x, float half, int lane_count,
                          const int *open)
{
    float w, jy, x0, left, right;
    int i, first = -1;

    if (!s || lane_count <= 0)
        return;
    w = (float)ez2_skin_lane_width(s, lane_count);
    jy = ez2_skin_judge_y(s);
    /* The paddle's own space starts at the FIELD's left edge - m46d360
     * measures lane i at `i * width` from zero - so the drawn box is offset
     * by wherever the skin actually puts the first track. */
    for (i = 0; i < MAX_LANES; i++)
        if (s->pvi.tracks[i].present && s->pvi.tracks[i].enable) {
            first = i;
            break;
        }
    x0 = (first >= 0) ? (float)s->pvi.tracks[first].x : 0.0f;

    left  = x0 + x - half;
    right = x0 + x + w;
    s->paddle_anchor = x0 + x;

    ezSetCombiner(0);
    /* NO LIT-LANE FILL. This used to additively paint a 150px translucent
     * rectangle over every lane the paddle covers, "so the box reads as
     * these are catching" - the port's own affordance, in nothing the
     * cabinet does. It is what the owner saw as a white box around the
     * character (2026-08-31), because the character stands exactly where
     * the covered lanes are. Removed rather than dimmed: the catcher's own
     * art is the indicator, and CatchPanel draws no such rectangle.
     *
     * `open` is still the parameter that says which lanes catch - the
     * judge uses it - so it stays in the signature. */
    (void)open;
    /* THE CHARACTER over the covered range's middle, mask then plate - the
     * pair idiom the disc and the bombs use. Two frames, alternating slowly,
     * which is what the tree ships. Without the art the box below says where
     * the paddle is rather than leaving the mode unplayable. */
    /* The clip first, on its own frames; the hand-blended pair is the
     * fallback for a tree that does not carry it. */
    if (s->catcher_clip) {
        int n = ez2_bga_clip_frames(s->catcher_clip);

        if (n > 0) {
            /* CatchPanel's update (src/gamepanels.cpp:4693): the bar chart
             * m_28 sits at (f18 + f14 - 10, f1950 - 10) - the field's x
             * plus the paddle's own x, ten to the left, and ten above the
             * target row. The port centred it on the paddle (+ w/2) at the
             * row itself: 28 right and 10 low, measured (SCREEN-AUDIT.md,
             * EZ2CATCH). */
            /* One ahead: the update ticks m_28 before its first draw, so
             * the original's first frame shows bar0001 (measured). */
            ez2_skin_lift_push(s);
            ez2_bga_clip_draw_at(s->catcher_clip, (int)((s->frame + 1u) % (unsigned)ez2_bga_clip_period(s->catcher_clip)),
                                 x0 + x - 10.0f, jy - 11.0f);   /* 366.5 measured: one below the row less the half */
            ez2_skin_lift_pop(s);
            return;
        }
    }
    {
        int f = (int)((s->frame / 12u) & 1u);
        /* ON THE PADDLE, not on the middle of what it covers. m46d360 keeps
         * `x` as the paddle's position and uses `half` only to widen the
         * CATCH window to its left (`x > lo - half`), so the character
         * belongs over the lane at x; centring her on the window would sit
         * her half a paddle to the left of what she is catching. The draw
         * itself is not in reconstructed code - CatchPanel owns it - so this
         * is the port's reading of the mover's own variable. */
        float cx = x0 + x + w * 0.5f;
        int tw = 64, th = 64;

        if (s->catcher[f]) {
            ezTextureSize(s->catcher[f], &tw, &th);
            if (s->catcher_m[f])
                blit(s->catcher_m[f], cx - (float)tw * 0.5f,
                     jy - (float)th + 8.0f, (float)tw, (float)th,
                     0xffffffff, 9, 6);
            blit(s->catcher[f], cx - (float)tw * 0.5f,
                 jy - (float)th + 8.0f, (float)tw, (float)th,
                 0xffffffff, 2, 2);
            return;
        }
    }
    ezSetBlend(5, 6);
    ezDrawRect(left, jy - 10.0f, right, jy + 6.0f, 0xc040ff80);
    ezDrawRect(left, jy - 12.0f, right, jy - 10.0f, 0xffffffff);
}

static float g_note_dy;

void ez2_skin_set_note_dy(float dy) { g_note_dy = dy; }

float ez2_skin_judge_y(const ez2_skin *s)
{
    int i;
    if (!s)
        return 0.0f;
    /* The target bar is the line the notes are judged on. Without one, the
     * press key's top edge is where the lane ends. */
    /* EZ2CATCH's line is the bar's BOTTOM edge, which is where an on-time
     * fruit's bottom sits: m46fe30 @0x46fe30 places it at
     * `f1950 - f08 + f1958` (bar y + h, 0x46ff67) and draws the quad from
     * y - vh. The note drawer below takes y as the fruit's bottom there. */
    if (s->pvi.target.count > 0 && s->catcher_clip)
        return (float)s->pvi.target.bars[0].y + (float)s->pvi.target.bars[0].h;
    if (s->pvi.target.count > 0)
        return (float)s->pvi.target.bars[0].y + (float)s->pvi.target.bars[0].h * 0.5f +
               g_note_dy;
    for (i = 0; i < MAX_LANES; i++)
        if (ez2_skin_lane_enabled(s, i))
            return (float)s->pvi.tracks[i].press_y;
    return 363.0f;
}

float ez2_skin_line_bottom(const ez2_skin *s)
{
    if (s && s->pvi.target.count > 0 && !s->catcher_clip)
        return (float)s->pvi.target.bars[0].y + (float)s->pvi.target.bars[0].h;
    return ez2_skin_judge_y(s);
}

void ez2_skin_set_lift(ez2_skin *s, float px) { if (s) s->lift = px > 0.0f ? px : 0.0f; }
static int percent(int v) { return v < 0 ? 0 : v > 100 ? 100 : v; }

void ez2_skin_set_text_fade(ez2_skin *s, int combo, int judge)
{
    if (!s)
        return;
    s->combo_fade = percent(combo);
    s->judge_fade = percent(judge);
}
void ez2_skin_lift_push(const ez2_skin *s) { if (s && s->lift > 0.0f) ezPushShiftY(-s->lift); }
void ez2_skin_lift_pop(const ez2_skin *s) { if (s && s->lift > 0.0f) ezPopAnchor(); }

float ez2_skin_field_top(const ez2_skin *s)
{
    int i;
    if (!s)
        return 0.0f;
    for (i = 0; i < MAX_LANES; i++)
        if (ez2_skin_lane_enabled(s, i))
            return (float)s->pvi.tracks[i].y;
    return 0.0f;
}

const ez2_pvi *ez2_skin_pvi(const ez2_skin *s)
{
    return s ? &s->pvi : 0;
}

/* ---- drawing helpers ------------------------------------------------------- */

static unsigned argb(ez2_pvi_color c)
{
    return ((unsigned)(c.a & 255) << 24) | ((unsigned)(c.r & 255) << 16) |
           ((unsigned)(c.g & 255) << 8) | (unsigned)(c.b & 255);
}

/* ONE / ZERO, the original's blend for a panel piece, copies the picture: its
 * edge is the colour key's, a texel in or out. A picture from the HD pack has a
 * soft edge, which that blend paints as a dark outline; it is laid over. */
static void opaque_blend(EzTexture *t, int *src, int *dst)
{
    int w = 0, h = 0, gw = 0, gh = 0;

    if (*src != 2 || *dst != 1)
        return;
    ezTextureSize(t, &w, &h);
    ezTextureGLSize(t, &gw, &gh);
    if (gw > w && gh > h) {
        *src = 5;
        *dst = 6;
    }
}

static void blit(EzTexture *t, float x, float y, float w, float h, unsigned color,
                 int src, int dst)
{
    if (!t)
        return;
    if (w <= 0.0f || h <= 0.0f) {
        int tw = 0, th = 0;
        ezTextureSize(t, &tw, &th);
        if (w <= 0.0f) w = (float)tw;
        if (h <= 0.0f) h = (float)th;
    }
    opaque_blend(t, &src, &dst);
    ezSetCombiner(0);
    ezSetBlend(src > 0 ? src : 5, dst > 0 ? dst : 6);
    ezBindTexture(0, t);
    ezDrawTex(t, x, y, w, h, color);
    ezBindTexture(0, 0);
}

/* A digit string in a font series, `pitch` apart, in the font's blend. */
static void digits(EzTexture *const *font, const char *str, float x, float y,
                   float w, float h, float pitch, int src, int dst)
{
    for (; *str; str++, x += pitch) {
        if (*str < '0' || *str > '9')
            continue;
        blit(font[*str - '0'], x, y, w, h, 0xffffffff, src, dst);
    }
}

/* ---- per frame ------------------------------------------------------------- */

void ez2_skin_set_beat(ez2_skin *s, double period_ms)
{
    if (s)
        s->beat_ms = period_ms;
}

void ez2_skin_set_speed(ez2_skin *s, int percent)
{
    if (s)
        s->speed_pct = percent;
}

int ez2_skin_lane_note_style(ez2_skin *s, int lane, int note_style)
{
    const ez2_pvi_track *t;
    LaneTex *L;
    int st, k;

    if (!s || lane < 0 || lane >= EZ2_PVI_TRACKS)
        return 0;
    t = &s->pvi.tracks[lane];
    L = &s->lane[lane];
    if (!t->present || !t->enable || t->note_style_count <= 0)
        return 0;

    /* The old series first, or the reload leaks every frame of it. */
    for (k = 0; k < NOTE_FRAMES; k++) {
        if (L->note[k]) {
            ezTextureFree(L->note[k]);
            L->note[k] = 0;
        }
    }
    L->note_frames = 0;

    if (note_style < 0)
        note_style = 0;
    st = (note_style < t->note_style_count) ? note_style : 0;
    L->note_frames = tex_series(s, t->note_tex[st], L->note, NOTE_FRAMES);
    if (L->note_frames == 0 && st != 0)
        L->note_frames = tex_series(s, t->note_tex[0], L->note, NOTE_FRAMES);
    return L->note_frames > 0;
}

void ez2_skin_draw_measure(ez2_skin *s, float y)
{
    if (!s)
        return;
    ez2_skin_draw_measure_span(s, y, (float)s->pvi.measure.left,
                               (float)s->pvi.measure.w);
}

void ez2_skin_draw_measure_span(ez2_skin *s, float y, float x, float w)
{
    int f, delay;

    if (!s || s->measure_frames <= 0 || w <= 0.0f)
        return;
    /* The line's animation runs on the panel clock like the bombs do;
     * placement is the caller's, one call per visible boundary. Drawn
     * additive - m42dab0's 2/2 blend. */
    delay = s->pvi.measure.frame_delay > 0 ? s->pvi.measure.frame_delay : 1;
    f = (int)(s->now / (1000.0 / 60.0)) / delay % s->measure_frames;
    if (s->measure[f])
        blit(s->measure[f], x, y - (float)s->pvi.measure.h * 0.5f,
             w, (float)s->pvi.measure.h, 0xffffffff, 2, 2);
}

float ez2_skin_lane_bottom(const ez2_skin *s, int lane)
{
    const ez2_pvi_track *t = track(s, lane);

    if (!t)
        return 480.0f;
    return (float)(t->y + t->h);
}

float ez2_skin_note_h(const ez2_skin *s, int lane)
{
    int tw = 0, th = 0;

    if (!s || lane < 0 || lane >= MAX_LANES || s->lane[lane].note_frames <= 0 ||
        !s->lane[lane].note[0])
        return 0.0f;
    ezTextureSize(s->lane[lane].note[0], &tw, &th);
    return (float)th;
}

void ez2_skin_set_gf(ez2_skin *s, int gf)
{
    if (s)
        s->gf = gf;
}

void ez2_skin_set_chart_pos(ez2_skin *s, int tick, int beat)
{
    if (!s)
        return;
    s->chart_tick = tick;
    s->chart_beat = beat;
}

void ez2_skin_tick(ez2_skin *s, double now_ms, const int *lane_down, int lanes)
{
    int dt60, tick;
    int i;

    if (!s)
        return;
    /* THE PANEL TICKS AT 60 Hz, NOT ONCE PER CALL. Every counter below is
     * the original's per-update2 step (Panel::m42a450 @0x42a450 for the
     * beam, the catcher clip's frame), and update2 runs once a frame at 60.
     * The caller's loop is unpaced (LATENCY.md: ~770 iterations a second),
     * so the step is scaled by how many 60 Hz ticks the stage clock has
     * crossed since the last call - zero on most calls, one now and then.
     * `now_ms` is the STAGE clock: it sits at zero through the READY count
     * and is re-based when the song starts, which freezes and then restarts
     * the counters exactly as update2's early return does. */
    tick = (int)(now_ms * 60.0 / 1000.0);
    dt60 = tick - s->tick_prev;
    if (dt60 < 0)
        dt60 = 0;
    if (dt60 > 60)
        dt60 = 60;                       /* a stall is not a fast-forward */
    s->tick_prev = tick;
    s->last = now_ms;
    s->now  = now_ms;
    if (s->judge_fresh) { s->judge_at = now_ms; s->judge_fresh = 0; }
    if (s->combo_fresh) { s->combo_at = now_ms; s->combo_fresh = 0; }
    if (s->ruby_fail_fresh) { s->ruby_fail_at = now_ms; s->ruby_fail_fresh = 0; }
    s->frame += (unsigned)dt60;

    for (i = 0; i < MAX_LANES; i++)
        if (s->long_held[i])
            s->long_tick[i] += dt60;

    for (i = 0; i < MAX_LANES && i < lanes; i++) {
        const ez2_pvi_track *t = &s->pvi.tracks[i];
        LaneTex *L = &s->lane[i];
        float mx = (float)t->bar_max_h;

        if (!t->present || !t->enable)
            continue;

        /* THE PRESS BEAM, per the two functions that own it.
         *
         * TrackSink::m4299e0 @0x4299e0 takes the key EDGE, not the held
         * state:
         *
         *     (a quoted block of the reconstruction is left out of this copy)
         *
         * so a press RESTARTS the beam from nothing - re-pressing part way
         * through a shrink snaps it back and regrows, which is most of what
         * the beam looks like in play.
         *
         * Panel::m42a450 @0x42a450 then steps it ONCE PER TICK by the file's
         * own numbers, flat - no delta time anywhere:
         *
         *     state 1: ff4 += f60 (GrowUpSpeed), clamped to f5c (MaxHeight)
         *     state 2: ff4 -= f64 (ShrinkSpeed); at or below 0 the level
         *              goes to 0.0001f and the state to 0
         *     state 0: the item is SKIPPED - nothing is drawn
         *
         * The port read the two speeds as pixels per SECOND and multiplied
         * by an invented 4, which at the shipped 70/70 and 60 Hz filled a
         * 300px bar in about a second where the game fills it in four and a
         * half TICKS. That is the "behaves weirdly". */
        if (lane_down && lane_down[i]) {
            if (!L->bar_was_down) {
                L->bar_state = 1;
                L->bar_h = 0.0001f;
            }
            L->bar_was_down = 1;
        } else {
            if (L->bar_was_down)
                L->bar_state = 2;
            L->bar_was_down = 0;
        }
        if (L->bar_state == 1) {
            L->bar_h += (float)t->bar_grow * (float)dt60;
            if (L->bar_h > mx) L->bar_h = mx;
        } else if (L->bar_state == 2) {
            L->bar_h -= (float)t->bar_shrink * (float)dt60;
            if (0.0f >= L->bar_h) {
                L->bar_h = 0.0001f;
                L->bar_state = 0;
            }
        }
        L->bomb_frame = -1;
        if (L->bomb_at > 0.0 && s->bomb_frames > 0) {
            int delay = s->pvi.cool_bomb.frame_delay > 0 ? s->pvi.cool_bomb.frame_delay : 1;
            int f = (int)((now_ms - L->bomb_at) / (1000.0 / 60.0)) / delay;
            /* EZ2CATCH's burst (m470370 @0x470370) loads only MaxFrame
             * images and stops at `f1574` = MaxFrame (0x4704b5): effect_0
             * ..4, where the tree also has effect_5. */
            int last = s->pvi.cool_bomb.max_frame + (s->catcher_clip ? 0 : 1);

            if (f < s->bomb_frames && f < last)
                L->bomb_frame = f;
            else
                L->bomb_at = 0.0;
        }
    }
}

static void draw_bed_over(ez2_skin *s);

void ez2_skin_draw_bed(ez2_skin *s)
{
    int i;

    if (!s)
        return;

    /* EZ2CATCH's BLACK OPTION, first of everything CatchPanel::update
     * @0x4724f0 draws: `setBlend(9, 6); drawTex(tex, 98, -5, 444, 432,
     * 0x99ffffff)` over the background, with tex its p_opaque.bmp - an 8x8
     * of RGB 8,8,8 - so DESTCOLOR / INVSRCALPHA leaves the field window at
     * about 43% of the BGA under it. */
    if (s->catcher_clip && s->overlay && s->opaque)
        blit(s->opaque, 98.0f, -5.0f, 444.0f, 432.0f, 0x99ffffff, 9, 6);

    /* THE FIELD'S BACKDROP IS ONE BLACK GRADIENT OVER ALL THE LANES, not a
     * coloured fill per lane. Panel::m42a240 @0x42a240 is the first thing
     * the panel draws and it draws exactly this:
     *
     *     (a quoted block of the reconstruction is left out of this copy)
     *
     * - ONE quad, its two colours HARDCODED black at alpha 0x96 over black
     * at 0xff, gated on TRACK 1's BkColor1/BkColor2 being nonzero and blended
     * with TRACK 1's BKAlphaFunc. f11c/f120/f124/f128 is the bounding box of
     * every Track section, accumulated as each one loads (loadGdsItem
     * @0x427820: f11c seeded 640 and taken down to the smallest x, f120
     * seeded 480 and taken down to the smallest y, f124/f128 grown to reach
     * the furthest right and bottom edges).
     *
     * BkColor1 and BkColor2 are NOT a lane fill. They are a GATE here, and
     * their real use is the note's trailing beam - the tap drawer
     * (src/gfpaneltap.cpp) passes `e->f1c, e->f20` to m427bd0 / m40a5a0 as
     * the two colours of the body under a note.
     *
     * The port filled every lane with its own BkColor1 -> BkColor2 ramp, and
     * the shipped values are vivid (Track1 is 80,0,40,150 over 10,0,10,255,
     * its neighbours blue and green), which is the reported "white and blue"
     * background the original does not have. */
    {
        const ez2_pvi_track *t0 = &s->pvi.tracks[0];
        float x0 = 640.0f, y0 = 480.0f, x1 = 0.0f, y1 = 0.0f;
        int any = 0;

        for (i = 0; i < MAX_LANES; i++) {
            const ez2_pvi_track *t = &s->pvi.tracks[i];

            if (!t->present)
                continue;                 /* every SECTION, enabled or not */
            if ((float)t->x < x0) x0 = (float)t->x;
            if ((float)t->y < y0) y0 = (float)t->y;
            if ((float)(t->x + t->w) > x1) x1 = (float)(t->x + t->w);
            if ((float)(t->y + t->h) > y1) y1 = (float)(t->y + t->h);
            any = 1;
        }
        if (s->catcher_clip) {
            /* THE CATCH PANEL FILLS EVERY LANE: CatchPanel's frame drawer
             * (GFPanel::m462e00's twin) runs setBlend(f14, f18) and m40a5a0
             * (x, y, w, h, bk1, bk2) for each of its thirteen items, colour
             * or none - measured: thirteen 36x480 quads at alpha 0 on every
             * catch frame, and no single overlay. */
            int li2;

            ezSetCombiner(0);
            for (li2 = 0; li2 < MAX_LANES; li2++) {
                const ez2_pvi_track *tk = &s->pvi.tracks[li2];

                if (!tk->present || !tk->enable)
                    continue;
                ezSetBlend(tk->bk_src > 0 ? tk->bk_src : 5,
                           tk->bk_dst > 0 ? tk->bk_dst : 6);
                ezDrawRectV((float)tk->x, (float)tk->y,
                            (float)(tk->x + tk->w), (float)(tk->y + tk->h),
                            argb(tk->bk1), argb(tk->bk2));
            }
        } else if (any && x1 > x0 && y1 > y0 &&
            (t0->bk1.a || t0->bk1.r || t0->bk1.g || t0->bk1.b ||
             t0->bk2.a || t0->bk2.r || t0->bk2.g || t0->bk2.b)) {
            ezSetCombiner(0);
            ezSetBlend(t0->bk_src > 0 ? t0->bk_src : 5,
                       t0->bk_dst > 0 ? t0->bk_dst : 6);
            /* AND THE GF FAMILY'S IS FOUR PIXELS NARROWER. The two frame
             * drawers differ by exactly that: Panel::m42a240 @0x42a240
             * passes its width straight through
             * (`m40a5a0(na, f120, f124, f128, ...)`) where GFPanel::m462e00
             * @0x462e00 passes `ff0 - 4.0f`
             * (../src/gamepanels.cpp:2272 against :2330). Measured on
             * playscratch_hits: the port's union is 159 wide and the
             * original's overlay 155. */
            ezDrawRectV(x0, y0, s->gf ? x1 - 4.0f : x1, y1,
                        0x96000000u, 0xff000000u);
        }
    }

    for (i = 0; i < MAX_LANES; i++) {
        const ez2_pvi_track *t = &s->pvi.tracks[i];
        LaneTex *L = &s->lane[i];
        float x, y, w, h;

        if (!t->present || !t->enable)
            continue;
        x = (float)t->x; y = (float)t->y; w = (float)t->w; h = (float)t->h;

        /* Per track, only the BORDER LINES. m42a240's second half walks the
         * items and draws each one's left edge (LineWidth f28, LineColor
         * f2c) and right edge (f34 / f38) through m40ac80, under a fixed
         * 5/6 - and nothing else. There is no per-lane fill; see the
         * backdrop above. */
        ezSetCombiner(0);
        ezSetBlend(5, 6);
        /* OUTSIDE THE LANE: m462e00 / m42a240 put the left guide line at
         * `x - LineWidth` (the side flag down) and the right at `x + w` -
         * measured on 7K: the original's 3-pixel line at 20..23 for a lane
         * at 23, the port's at 23..26. */
        if (t->left_line_w > 0)
            ezDrawRect(x - (float)t->left_line_w, y, x, y + h, argb(t->left_line));
        if (t->right_line_w > 0)          /* likewise outside: x + w .. */
            ezDrawRect(x + w, y, x + w + (float)t->right_line_w, y + h,
                       argb(t->right_line));

        /* THE PRESS BEAM. m42a450 @0x42a450 draws it under a fixed 2/2 -
         * not the lane's BKAlphaFunc and not the key plate's - at the
         * TRACK's own x and width, with its foot pinned to the track's
         * bottom edge (`f08 + f10`, i.e. Coord.y + Size.h) and its top at
         * that minus the level, ROUNDED. An idle lane draws nothing at all;
         * a shrinking one still draws. */
        if (L->bar_state != 0 && L->bar) {
            float top = (float)(int)(y + h - L->bar_h + 0.5f);

            ez2_skin_lift_push(s);
            blit(L->bar, x, top, w, L->bar_h, argb(t->bar_color), 2, 2);
            ez2_skin_lift_pop(s);
        }
    }

    /* EZ2CATCH draws these OVER its fruit (below). */
    if (!s->catcher_clip)
        draw_bed_over(s);
}

/* THE CATCH PANEL'S LAYERS GO ON TOP OF THE FRUIT. CatchPanel::update
 * @0x4724f0 draws the lanes (m46f8e0), the notes (m470070), and only then
 * the key panel (m471ae0) and panel_left / panel_right (m470f80) - so a
 * fruit in lane 1 loses 14 px under panel_left, lane 13 sits mostly behind
 * panel_right, and a dropped fruit vanishes under the bottom panel. The
 * keys panels draw them first. */
void ez2_skin_draw_panel(ez2_skin *s)
{
    if (s && s->catcher_clip)
        draw_bed_over(s);
}

static void draw_bed_over(ez2_skin *s)
{
    int li;

    /* The key panel bitmap and the groove light's back plate. */
    /* OPAQUE, like 1p_left: the original draws 1p_panel, 1p_right and the
     * gauge fill ONE/ZERO (measured 2/1 on play5k_hits); the port had them
     * alpha-blended. */
    /* AT ITS TEXTURE'S SIZE, NOT THE .pvi Size - the same rule the target bar
     * has. Every ordinary mode writes `Size= 0,0` here, which already means
     * the texture's own, so this only shows on the CV2 sub-modes, whose
     * panels carry a real one: CV2's 7-key style says 256,256 and its
     * `8th\1pbottom` is 278x128, and the original draws 278x128 (measured on
     * cv27k). The port obeyed the Size and squashed a 278-wide plate into a
     * 256-wide box twice as tall - "the panel was all stretched and strange"
     * (the owner, 2026-09-08). */
    if (s->key_panel)
        blit(s->key_panel, (float)s->pvi.key_panel.x, (float)s->pvi.key_panel.y,
             0.0f, 0.0f, 0xffffffff,
             (s->catcher_clip || s->gf) ? 5 : 2, (s->catcher_clip || s->gf) ? 6 : 1);   /* catch and GF: alpha, measured */
    /* [RubyKeyPanel], drawn right after the key panel as Panel::update2
     * orders it (m42bbe0 then m42d290 @0x42d290). The FailStr chart sits at
     * the panel origin and plays once through; while it is on screen the
     * bitmap is NOT drawn - m42d290 returns after the chart's refresh says
     * it is still playing. Grade 1/2 starts it, any better grade detaches
     * it (ez2_skin_on_judge), which puts the bitmap straight back. */
    if (s->pvi.ruby_key.enable) {
        int playing = 0;

        if (s->ruby_fail_active && s->ruby_fail) {
            int n = ez2_bga_clip_frames(s->ruby_fail);
            int f = (int)((s->now - s->ruby_fail_at) / (1000.0 / 60.0));

            if (n > 0 && f < n) {
                ez2_bga_clip_draw_at(s->ruby_fail, f, 0.0f, 0.0f);
                playing = 1;
            } else
                s->ruby_fail_active = 0;
        }
        if (!playing && s->ruby_key)
            blit(s->ruby_key, (float)s->pvi.ruby_key.x, (float)s->pvi.ruby_key.y,
                 0.0f, 0.0f, 0xffffffff, 2, 1);
    }
    for (li = 0; li < s->pvi.light_count; li++) {
    const struct ez2_pvi_light *lt = &s->pvi.lights[li];

    if (s->light_back[li])
        blit(s->light_back[li], (float)lt->x, (float)lt->y,
             (float)lt->w, (float)lt->h, 0xffffffff, 2, 1);
    if (s->light_front[li] && s->beat_ms > 1.0) {
        /* m42cf40 @0x42cf40's second layer: additive, every channel the
         * same grey, fading across the period and snapping back - the
         * pulse. step = (counter %% period) * 255 / period - 1, floored. */
        int step;
        unsigned int g;

        /* ON THE CHART'S TICKS, NOT THE CLOCK: fadeStep(f28, f2c) is
         * cycleFrame with 255 steps - (pos % beat) * 255 / beat - 1, floored
         * - so the pulse walks ~9 a frame at 125 BPM and restarts on the
         * beat (measured: fd f3 ea e2 d9 ... 04, then fa). The ms form is
         * the fallback for a skin without a chart position. */
        if (s->chart_beat > 0)
            step = (int)(((unsigned)s->chart_tick % (unsigned)s->chart_beat) * 255u /
                         (unsigned)s->chart_beat) - 1;
        else
            step = (int)(((double)((long)s->now % (long)s->beat_ms))
                         * 255.0 / s->beat_ms) - 1;
        if (step < 0)
            step = 0;
        g = (unsigned int)(255 - step);
        blit(s->light_front[li],
             (float)lt->front_x, (float)lt->front_y,
             (float)lt->front_w, (float)lt->front_h,
             (g << 24) | (g << 16) | (g << 8) | g, 2, 2);
    }
    }
    if (s->left_back)
        blit(s->left_back, (float)s->pvi.left_gauge.back_x,
             (float)s->pvi.left_gauge.back_y, 0.0f, 0.0f, 0xffffffff, 2, 1);
    if (s->gauge_back)
        blit(s->gauge_back, (float)s->pvi.gauge.back_x, (float)s->pvi.gauge.back_y,
             0.0f, 0.0f, 0xffffffff, 2, 1);

    /* The target line - only when the section is enabled (the catch style
     * carries a disabled 1x1 TargetBar and the original draws nothing). */
    if (s->pvi.target.count > 0 && s->pvi.target.enable && !s->omit_target) {
        const ez2_pvi_target *tb = &s->pvi.target.bars[s->target_style];

        ez2_skin_lift_push(s);
        /* One pixel above its Coord (bar_y), and ADDITIVE: the original's
         * target_bar_N quads are blend 2/2 (measured), not 5/6. */
        if (s->target) {
            EzTexture *bar = s->target;

            if (s->target_count > 0 && s->chart_beat > 0) {
                int i = (int)(((unsigned)s->chart_tick % (unsigned)s->chart_beat) * 6u /
                              (unsigned)s->chart_beat) - 1;

                if (i < 0)
                    i = 0;
                if (i < s->target_count && s->target_frames[i])
                    bar = s->target_frames[i];
            }
            /* AT THE TEXTURE'S OWN SIZE, NOT THE .pvi Size: Panel::m42bce0
             * @0x42bce0 draws f1854[frame] with w = h = 0. Measured: 7K's
             * style says 300x6 and the bar is 215 wide, Street's 160 and it
             * is 162; the .pvi Size only coincides on 5K. */
            blit(bar, (float)tb->x, bar_y(s), 0.0f, 0.0f, 0xffffffff,
                 s->gf ? 5 : 2, s->gf ? 6 : 2);   /* GF: 5/6, measured on scratch */
        }
        else {
            ezSetCombiner(0);
            ezSetBlend(5, 6);
            ezDrawRect((float)tb->x, bar_y(s), (float)(tb->x + tb->w),
                       bar_y(s) + (float)tb->h, 0xc0ffffff);
        }
        ez2_skin_lift_pop(s);
    }
}

/* The AUTO badge, m427c50 @0x427c50 from m42b470: two thirds of the lane's
 * width, centred on it, 54 tall and additive, standing 8 above the target
 * bar's Coord (LoadPVI's f114 - no sway) - only where the bar is enabled, or
 * a note skin past the first is on, which raises the same flag. */
void ez2_skin_draw_auto(ez2_skin *s)
{
    int i, tw = 0, th = 0;
    float y;

    if (!s || !s->auto_badge || s->pvi.target.count <= 0 ||
        !(s->pvi.target.enable || s->target_style > 0))
        return;
    ezTextureSize(s->auto_badge, &tw, &th);
    y = (float)s->pvi.target.bars[s->target_style].y - 8.0f - (float)th;
    for (i = 0; i < MAX_LANES; i++) {
        const ez2_pvi_track *t = &s->pvi.tracks[i];
        float w = (float)t->w * (2.0f / 3.0f);

        if (s->auto_lane[i] && t->present && t->enable)
            blit(s->auto_badge, (float)t->x + ((float)t->w - w) * 0.5f, y,
                 w, 54.0f, 0xffffffff, 2, 2);
    }
}

/* The press glows draw over the notes, so they are their own pass. */
void ez2_skin_draw_press(ez2_skin *s, const int *lane_down)
{
    int i;

    if (!s)
        return;
    for (i = 0; i < MAX_LANES; i++) {
        const ez2_pvi_track *t = &s->pvi.tracks[i];
        LaneTex *L = &s->lane[i];
        if (!t->present || !t->enable || !L->press || !lane_down || !lane_down[i])
            continue;
        blit(L->press, (float)t->press_x, (float)t->press_y, 0.0f, 0.0f,
             argb(t->press_color), t->press_src, t->press_dst);
    }
}

/* THE BEAM. Panel's tap drawer m42af30 @0x42af30 and hold drawer m42a630
 * @0x42a630 (src/panelhold.cpp, src/panelholdbar.cpp) run, unless mix style
 * 7 or the lane's bk colours are both zero, a rectangle's two vertical edges
 * (m427bd0 @0x427bd0: one-pixel lines at x and x + w - 1, colour c0 at the
 * start and c1 at the end) ABOVE and BELOW the note, each bodyH = h * fe8 /
 * 14 long, the lower one clamped at the target bar's bottom (f18d4 = the
 * bar's y + its texture's height). Measured on the original (tools/oracle,
 * play5k_hits chart frame 1000): a lane-4 note at y 226 with lines at x
 * 123/150 from 117.86 to 225 and from 226 to 333.14, colour c80000ff - the
 * lane's own bk colour - blend 5/6. The port drew none. */
static int sat200(int v)
{
    int s = v * 255 / 200;

    return s > 255 ? 255 : s < 0 ? 0 : s;
}

static float beam_bottom(const ez2_skin *s);

unsigned ez2_skin_note_beam_color(const ez2_skin *s, int lane)
{
    const ez2_pvi_track *t = track(s, lane);

    if (!t || !t->present || !t->enable ||
        !(t->bk1.a || t->bk1.r || t->bk1.g || t->bk1.b ||
          t->bk2.a || t->bk2.r || t->bk2.g || t->bk2.b))
        return 0;
    return ((unsigned)t->bk1.a << 24) | ((unsigned)sat200(t->bk1.r) << 16) |
           ((unsigned)sat200(t->bk1.g) << 8) | (unsigned)sat200(t->bk1.b);
}

int ez2_skin_note_beams(const ez2_skin *s, int lane, float y, float hold_top, float rate,
                        float out[6])
{
    const ez2_pvi_track *t = track(s, lane);
    int tw = 0, th = 0;
    float bodyH, bottom, h3;

    out[0] = out[1] = out[2] = out[3] = out[4] = out[5] = 0.0f;
    if (rate <= 0.0f || !ez2_skin_note_beam_color(s, lane) || s->lane[lane].note_frames <= 0)
        return 0;
    if (s->lane[lane].note[0])
        ezTextureSize(s->lane[lane].note[0], &tw, &th);
    /* the same numbers ez2_skin_draw_note draws with */
    bodyH = (float)t->h * rate * (1.0f / 14.0f);
    bottom = beam_bottom(s);
    if (hold_top < y - 1.0f) {
        float half = (float)th * 0.5f, ytop = hold_top - half, y1 = ytop + half * 0.5f;

        out[0] = y1 - bodyH;
        out[1] = bodyH;
        out[4] = y1 + 1.0f;
        out[5] = y - ytop;
        h3 = bodyH;
        if (bodyH + y + 1.0f > bottom)
            h3 = bottom - y - 1.0f > 0.0f ? bottom - y - 1.0f : 0.0f;
    } else {
        out[0] = y - bodyH;
        out[1] = bodyH;
        h3 = bodyH;
        if (y + bodyH + 1.0f > bottom)
            h3 = bottom - (y + 1.0f) + 1.0f > 0.0f ? bottom - (y + 1.0f) + 1.0f : 0.0f;
    }
    out[2] = y + 1.0f;
    out[3] = h3;
    return 1;
}

static void beam(float lx, float rx, float y, float h, unsigned c0, unsigned c1)
{
    ezDrawLine(lx, y, lx, y + h, c0, c1);
    ezDrawLine(rx, y, rx, y + h, c0, c1);
}

/* THE TARGET BAR SWAYS. Panel::m428c60 @0x428c60 (src/gamepanels.cpp), the
 * keys panel's swaying readout: with FIX TARGETBAR off,
 *
 *     t = clock * 2;  y = sin((t >> 3) % span * 6.28 / (span * 0.5))
 *     f1848 = (int)(y + y) + f18d8 + g_1b2ea80
 *
 * f18d8 being the .pvi Coord (363 in the 5K style) and g_1b2ea80 zero
 * unless the fix is on (-2, which the bar's own draw takes off again:
 * ez2_skin_set_note_dy). Measured on play5k_hits: the bar's row runs 363,
 * 364, 363, 362, 363, 364 ... with a 960 ms period, i.e. the clock is the
 * stage's ms and the span 480 (or ms/10 and 48 - the frames cannot tell
 * them apart); 6.28, not two pi, decides the exact frame the truncation
 * flips on. The beam's clamp (f18d4 = f1848 + the texture's height) moves
 * with it. */
static float target_sway(const ez2_skin *s)
{
    unsigned t = (unsigned)(s->now * 2.0);
    unsigned u = (t >> 3) % 480u;
    double y = sin((double)u * 6.28 / 240.0);

    return (float)(int)(y + y);
}

float ez2_skin_target_sway(const ez2_skin *s)
{
    return s && s->pvi.target.count > 0 ? target_sway(s) : 0.0f;
}

/* The sway around the CHOSEN entry's Coord - which is the note skin's, and
 * the ghost skins sit 22 px higher than the flat bar (341 against 363). The
 * judgement ROW is deliberately not moved with it: that is where the notes
 * are scored, the .pvi puts the ghost's 32-pixel picture around the same
 * line rather than on a different one, and nothing measured says otherwise
 * yet - no recording here has a note skin past the sixth. */
static float bar_y(const ez2_skin *s)
{
    return (float)s->pvi.target.bars[s->target_style].y + target_sway(s);
}

static float beam_bottom(const ez2_skin *s)
{
    if (s->pvi.target.count > 0) {
        int tw = 0, th = 0;

        /* f1850 = heightOf(f1854[0]): the texture's, not the Size's. */
        if (s->target)
            ezTextureSize(s->target, &tw, &th);
        /* f18d4 = f1850 + f1848 + g_1b2ea80, and f1848 has it once already */
        return bar_y(s) + (float)(th > 0 ? th : 6) + 2.0f * g_note_dy;
    }
    return ez2_skin_judge_y(s) + 6.0f;
}

void ez2_skin_draw_note(ez2_skin *s, int lane, float y, float hold_top, int judged,
                        float rate, unsigned int c_head, unsigned int c_tail)
{
    (void)judged;
    const ez2_pvi_track *t = track(s, lane);
    LaneTex *L;
    EzTexture *n;
    int tw = 0, th = 0, f;
    float x, w;
    /* A JUDGED NOTE IS NOT DIMMED. Panel::m4270a0 @0x4270a0 - the "fade
     * colour for the current window" every note and hold segment takes its
     * colour from - returns a flat 0xffffffff unless one of THREE FADE
     * OPTIONS is up (slot->f474 / f47c / f484, "three mutually-exclusive
     * fade modes, tested in this order"). Those are the hidden/sudden family
     * and they are off by default. Nothing in the ladder keys on whether the
     * note has been judged; a held long note stays fully opaque for its whole
     * length, which is what was reported.
     *
     * The caller computes that ladder (ez2_optwords_note_color): `c_head` is
     * m4270a0(now, start), `c_tail` m4270a0(now, start + width) - the hold
     * drawer's cStart / cEnd, the tap drawer's single colour being the
     * first. Both are 0xffffffff with no fader up. */
    unsigned color = c_head;

    if (!t || !t->present || !t->enable)
        return;
    L = &s->lane[lane];
    if (L->note_frames <= 0)
        return;
    /* THE NUMBERED NOTE TEXTURES ARE NOT ANIMATION FRAMES. `prefix0.bmp`
     * .. `prefix5.bmp` are six COLOUR VARIANTS of the same bar, and which
     * one a note gets is a property of the NOTE, not of the clock:
     * SlotState.skin @+0x1c is "the hit's skin index: -1 for the lane's own
     * skin, else a row of the panel's override table", and the note-run
     * walker's own note says "while either reskin gate is up, a hit whose
     * offset names a loaded override texture swaps the voice; skin -1 or a
     * missing override falls back to the column's (or first) skin".
     *
     * So the ordinary case - no reskin option up - is index 0 for every
     * note, held still. The port cycled `(frame / 4) % count`, which strobed
     * every note through all six colours several times a second: the
     * reported "heavy flicker".
     *
     * The array stays because the reskin option indexes it; nothing sets a
     * per-note skin yet, so every note takes the first. */
    /* ...EXCEPT THAT THE VOICE IS PICKED PER FRAME BY THE BEAT. Panel::m42b470
     * @0x42b470 calls the note-run drawer with `frame = cycleFrame(f28,
     * f2c)` - the chart position modulo the beat in six steps, stepped
     * back one and floored, the target bar's own counter - and m42b2f0
     * takes e->f68[col] with that column: so every note shows variant 0
     * for a third of the beat and 1..4 a sixth each, in step across the
     * field (measured: note_bar_blue_3 on 5K, note_bar_effect_1 on 7K).
     * The old (frame / 4) % count was the flicker; pinning 0 was the
     * over-correction. The reskin override (st.skin) still comes first
     * when set. */
    f = 0;
    /* ...and on the catch field too: m470070 @0x470070 passes the same
     * column, `(now % span * 6 / span) - 1` floored, and m46ff40 takes
     * `e->f68[col]` (0x46ffad) - the recording draws note_0..note_4 a beat.
     * The strawberry's frames are byte-identical, which is why it once
     * looked still; the emerald, fish, heart, melon, pineapple, sapphire
     * and tomato are not. */
    if (s->chart_beat > 0 && L->note_frames > 1) {
        f = (int)(((unsigned)s->chart_tick % (unsigned)s->chart_beat) * 6u /
                  (unsigned)s->chart_beat) - 1;
        if (f < 0)
            f = 0;
        if (f >= L->note_frames)
            f = L->note_frames - 1;
    }
    n = L->note[f];
    if (!n)
        return;
    ezTextureSize(n, &tw, &th);
    /* The catch field's `y` is the fruit's BOTTOM (ez2_skin_judge_y); the
     * layout below is written for the keys drawers' centre. */
    if (s->catcher_clip) {
        y -= (float)th * 0.5f;
        hold_top -= (float)th * 0.5f;
    }
    w = (float)t->w;
    x = (float)t->x + (w - (float)tw) * 0.5f;
    if (rate > 0.0f &&
        (t->bk1.a || t->bk1.r || t->bk1.g || t->bk1.b ||
         t->bk2.a || t->bk2.r || t->bk2.g || t->bk2.b)) {
        float bodyH = (float)t->h * rate * (1.0f / 14.0f);
        float bottom = beam_bottom(s);
        float lx = (float)t->x, rx = (float)t->x + w - 1.0f;
        /* THE BEAM'S COLOUR IS NOT BkColor1 AS WRITTEN. Measured on every 5K
         * lane: a lane with BkColor1 200,200,200,150 beams 96ffffff ->
         * 00ffffff, one with 0,0,200,200 beams c80000ff -> 000000ff. The
         * alpha is BkColor1's; each colour channel is scaled 255/200 and
         * clamped (200 -> 255, 0 -> 0 - only those two values occur in the
         * shipped styles, so the scale is the port's reading of them); the
         * far end is the same colour at alpha 0. */
        unsigned c0 = ((unsigned)t->bk1.a << 24) |
                      ((unsigned)sat200(t->bk1.r) << 16) |
                      ((unsigned)sat200(t->bk1.g) << 8) |
                      (unsigned)sat200(t->bk1.b);
        unsigned c1 = c0 & 0x00ffffffu;
        float half = (float)th * 0.5f;
        float h3;

        ezSetCombiner(0);
        ezSetBlend(5, 6);
        if (hold_top < y - 1.0f) {
            /* m42a630: y1 = yTop + vh/4, the body from y1 + 1 for
             * capEnd - yTop, the tail beam below capEnd + 1. */
            float ytop = hold_top - half;
            float y1 = ytop + half * 0.5f;

            beam(lx, rx, y1, -bodyH, c0, c1);
            beam(lx, rx, y1 + 1.0f, y - ytop, c0, c1);
            h3 = bodyH;
            if (bodyH + y + 1.0f > bottom) {
                h3 = bottom - y - 1.0f;
                if (h3 <= 0.0f)
                    h3 = 0.0f;
            }
            beam(lx, rx, y + 1.0f, h3, c0, c1);
        } else {
            /* m42af30: from the note's middle up, and from a pixel below
             * it down. */
            beam(lx, rx, y, -bodyH, c0, c1);
            h3 = bodyH;
            if (y + bodyH + 1.0f > bottom) {
                h3 = bottom - (y + 1.0f) + 1.0f;
                if (h3 <= 0.0f)
                    h3 = 0.0f;
            }
            beam(lx, rx, y + 1.0f, h3, c0, c1);
        }
    }
    if (hold_top < y - 1.0f) {
        /* A HOLD IS A THREE-SLICE BAR, not a stretched texture. Panel's hold
         * drawer m42a630 @0x42a630 (../../src/panelholdbar.cpp) lays it out
         * as, with vh the texture's own height and h the body's length:
         *
         *   yTop   height vh/2   uv (0, 0,   1, 0.5)   the TOP half
         *   capY   height h      uv (0, 0.5, 1, 0  )   ONE SCANLINE, stretched
         *   capEnd height vh/2   uv (0, 0.5, 1, 0.5)   the BOTTOM half
         *
         * with capY = yTop + vh/2 and capEnd = capY + h. The middle's uv
         * HEIGHT IS ZERO - a single texel row at the texture's midpoint
         * repeated down the body - which is the whole trick: the two caps
         * keep their shading and the middle cannot smear however long the
         * note is. The port stretched the entire 30x7 bar over the body,
         * which is the reported texture glitch.
         *
         * The port's `y` is the head's CENTRE and `hold_top` the tail's, so
         * capY is hold_top, capEnd is y, and yTop is hold_top - vh/2. The
         * bar's bottom cap IS the head - m42a630 draws these three quads and
         * nothing else, where a TAP goes through m42af30's single quad. */
        float half = (float)th * 0.5f;
        float ytop = hold_top - half;
        float bodyh = y - hold_top;
        float xy[8];
        static const float uv_top[4] = { 0.0f, 0.0f, 1.0f, 0.5f };
        static const float uv_mid[4] = { 0.0f, 0.5f, 1.0f, 0.0f };
        static const float uv_end[4] = { 0.0f, 0.5f, 1.0f, 0.5f };

        ezSetCombiner(0);
        ezSetBlend(5, 6);
        ezBindTexture(0, n);
        /* The colours as m42a630 lays them: the top cap cEnd (the tail's),
         * the body cEnd over cStart through m404950's two-colour quad, the
         * bottom cap cStart (the head's). */
        quad_xywh(xy, x, ytop, (float)tw, half);
        ezDrawQuad(xy, uv_top, c_tail);
        if (bodyh > 0.0f) {
            unsigned int c4[4];

            c4[0] = c4[1] = c_tail;
            c4[2] = c4[3] = color;
            quad_xywh(xy, x, hold_top, (float)tw, bodyh);
            if (c_tail == color)
                ezDrawQuad(xy, uv_mid, color);
            else
                ezDrawQuadColors(xy, uv_mid, c4);
        }
        quad_xywh(xy, x, y, (float)tw, half);
        ezDrawQuad(xy, uv_end, color);
        ezBindTexture(0, 0);
        return;
    }
    blit(n, x, y - (float)th * 0.5f, (float)tw, (float)th, color, 5, 6);
}

/* A gauge's strip, `g` of it from the bottom up, at its own top left. */
static void gauge_quad(EzTexture *t, float x0, float y0, float g)
{
    int gw = 0, gh = 0, src = 2, dst = 1;
    float xy[8], uv[4], top;

    ezTextureSize(t, &gw, &gh);
    if (gw <= 0 || gh <= 0 || g <= 0.0f)
        return;
    top = y0 + (float)gh * (1.0f - g);
    xy[0] = x0;              xy[1] = top;
    xy[2] = x0 + (float)gw;  xy[3] = top;
    xy[4] = x0 + (float)gw;  xy[5] = y0 + (float)gh;
    xy[6] = x0;              xy[7] = y0 + (float)gh;
    uv[0] = 0.0f; uv[1] = 1.0f - g; uv[2] = 1.0f; uv[3] = g;
    ezSetCombiner(0);
    opaque_blend(t, &src, &dst);
    ezSetBlend(src, dst);
    ezBindTexture(0, t);
    ezDrawQuad(xy, uv, 0xffffffff);
    ezBindTexture(0, 0);
}

/* THE RATE READOUT, Panel::m42d080 @0x42d080 through GfxText::m40aaa0
 * @0x40aaa0: the speed percent as "%2.2f" ("%2.1f" from ten up), the point
 * glyph pulled in by 0.4 of the pitch on both sides, and a string of three
 * or fewer started one glyph further right. */
static void draw_speed(ez2_skin *s)
{
    const ez2_pvi_font *f = &s->pvi.speed;
    const char *point = strchr(f->format, '.');
    float x = (float)f->x, pitch = (float)(f->pitch > 0 ? f->pitch : f->font_w);
    char buf[16];
    const char *p;

    if (!f->enable || !s->speed_font[0] || s->speed_pct <= 0)
        return;
    snprintf(buf, sizeof buf, "%2.*f",
             s->speed_pct >= 1000 || (point && point[1] == '1') ? 1 : 2,
             (double)s->speed_pct / 100.0);
    if (strlen(buf) <= 3)
        x += (float)f->font_w;
    for (p = buf; *p; p++, x += pitch) {
        if (*p == '.')
            x -= pitch * 0.4f;
        else if (*p < '0' || *p > '9')
            continue;
        blit(s->speed_font[*p == '.' ? FONT_DIGITS : *p - '0'], x, (float)f->y,
             (float)f->font_w, (float)f->font_h, 0xffffffff, f->src, f->dst);
        if (*p == '.')
            x -= pitch * 0.4f;
    }
}

#define LIFT_FLASHES 85.0f
void ez2_skin_draw_front(ez2_skin *s, long score, long max_combo, long combo,
                         float gauge01)
{
    char buf[32];
    int i;

    if (!s)
        return;

    /* The gauge fill: the strip clipped to the gauge, from the bottom up. */
    if (s->gauge_fill) {
        int gw = 0, gh = 0;
        float g = gauge01 < 0.0f ? 0.0f : (gauge01 > 1.0f ? 1.0f : gauge01);
        /* ONE PIXEL RIGHT AND DOWN OF THE COORD, AND OPAQUE. The original
         * draws the fill through KGraphics::m404660 @0x404660 - the crop
         * quad whose half-texel bias lands on the wrong (shared) quad, so
         * its vertices go out UNBIASED: GaugeCoord 190,53 is a quad from
         * exactly 190.0 (measured: x 190.0, bottom 358.0, blend 2/1). The
         * texture family's x - 0.5 is what the rest of this file draws with,
         * so the fill takes + 1 here to land on the same pixels. */
        float x0 = (float)s->pvi.gauge.gauge_x + 1.0f, y0 = (float)s->pvi.gauge.gauge_y + 1.0f;

        ezTextureSize(s->gauge_fill, &gw, &gh);
        /* EZ2CATCH's GAUGE EASES AND PULSES. CatchPanel::m472020
         * @0x472020, once a tick: `f1b28 += (life - f1b28) * 0.2`, then a
         * height of `f1b28 * 0.01 * h` clamped to h and rounded to whole
         * pixels, and on every new beat `f1b28 += 3` - so the bar chases a
         * drop over a few frames and kicks three points on the beat. Drawn
         * only while the life is above zero, as before. */
        if (s->catcher_clip && gh > 0 && g > 0.0f) {
            unsigned steps;
            float disp;

            if (!s->gauge_seeded) {
                s->gauge_disp = g * 100.0f;
                s->gauge_frame = s->frame;
                s->gauge_beat = s->chart_beat > 0 ? s->chart_tick / s->chart_beat : 0;
                s->gauge_seeded = 1;
            }
            for (steps = s->frame - s->gauge_frame; steps > 0 && steps < 600; steps--) {
                int beat = s->chart_beat > 0 ? s->chart_tick / s->chart_beat : 0;

                s->gauge_disp += (g * 100.0f - s->gauge_disp) * 0.2f;
                if (beat != s->gauge_beat) {
                    s->gauge_beat = beat;
                    s->gauge_disp += 3.0f;
                }
            }
            s->gauge_frame = s->frame;
            disp = s->gauge_disp * 0.01f * (float)gh;
            if (disp > (float)gh)
                disp = (float)gh;
            disp = (float)(int)(disp + 0.5f);
            g = disp / (float)gh;
        }
        gauge_quad(s->gauge_fill, x0, y0, g);
        if (s->left_fill)
            gauge_quad(s->left_fill, (float)s->pvi.left_gauge.gauge_x + 1.0f,
                       (float)s->pvi.left_gauge.gauge_y + 1.0f, g);
    }

    /* THE RUBY GAUGE. [RubyGauge]'s chart (RubyGauge.str: gaugebck 2/2 under
     * its gaugebcm mask 1/3) at its HotSpot, then MaxItem items of ItemSize
     * from Coord, opaque 2/1, every item the SAME frame: cycleFrame with
     * MaxFrame steps on the chart's beat - (pos % beat) * 4 / beat - 1,
     * floored (measured on playruby_hits: gauge_0 for half the beat, then
     * gauge_1 and gauge_2 a quarter each, all five at 240 + 32i, 23). How
     * many items a lower gauge shows is UNMEASURED (both recordings sat
     * near full); ceil(gauge * MaxItem) here. */
    if (s->pvi.ruby.enable) {
        int n = s->pvi.ruby.max_item > 0 ? s->pvi.ruby.max_item : 5;
        int shown = (int)(gauge01 * (float)n + 0.999f);
        int fi = 0, k;

        if (s->ruby_back && ez2_bga_clip_frames(s->ruby_back) > 0)
            ez2_bga_clip_draw_at(s->ruby_back,
                                 (int)(s->frame % (unsigned)ez2_bga_clip_period(s->ruby_back)),
                                 (float)s->pvi.ruby.hot_x, (float)s->pvi.ruby.hot_y);
        if (s->ruby_frames > 0 && s->chart_beat > 0) {
            fi = (int)(((unsigned)s->chart_tick % (unsigned)s->chart_beat) *
                       (unsigned)s->ruby_frames / (unsigned)s->chart_beat) - 1;
            if (fi < 0)
                fi = 0;
            if (fi >= s->ruby_frames)
                fi = s->ruby_frames - 1;
        }
        if (shown > n)
            shown = n;
        for (k = 0; k < shown && s->ruby_frames > 0; k++)
            if (s->ruby_item[fi])
                blit(s->ruby_item[fi],
                     (float)(s->pvi.ruby.x + k * s->pvi.ruby.item_w),
                     (float)s->pvi.ruby.y,
                     (float)s->pvi.ruby.item_w, (float)s->pvi.ruby.item_h,
                     0xffffffff, 2, 1);
    }

    draw_speed(s);

    /* Score and max combo in their digit fonts, with the file's format. */
    if (s->pvi.score.enable && s->score_font[0]) {
        snprintf(buf, sizeof buf,
                 s->pvi.score.format[0] ? s->pvi.score.format : "%07d", (int)score);
        digits(s->score_font, buf, (float)s->pvi.score.x, (float)s->pvi.score.y,
               (float)s->pvi.score.font_w, (float)s->pvi.score.font_h,
               (float)(s->pvi.score.pitch > 0 ? s->pvi.score.pitch : s->pvi.score.font_w),
               s->pvi.score.src, s->pvi.score.dst);
    }
    if (s->pvi.max_combo.enable && s->mc_font[0]) {
        snprintf(buf, sizeof buf,
                 s->pvi.max_combo.format[0] ? s->pvi.max_combo.format : "%04d",
                 (int)max_combo);
        digits(s->mc_font, buf, (float)s->pvi.max_combo.x, (float)s->pvi.max_combo.y,
               (float)s->pvi.max_combo.font_w, (float)s->pvi.max_combo.font_h,
               (float)(s->pvi.max_combo.pitch > 0 ? s->pvi.max_combo.pitch
                                                  : s->pvi.max_combo.font_w),
               s->pvi.max_combo.src, s->pvi.max_combo.dst);
    }

    ez2_skin_lift_push(s);
    /* The bombs. */
    for (i = 0; i < MAX_LANES; i++) {
        const ez2_pvi_track *t = &s->pvi.tracks[i];
        LaneTex *L = &s->lane[i];
        if (L->bomb_frame < 0 || !t->present || !t->enable)
            continue;
        if (L->bomb_frame < s->bomb_frames && s->bomb[L->bomb_frame]) {
            /* Panel::m4282b0 @0x4282b0:
             *
             *   drawTex(tex, item.w*0.5 + item.x - w*0.5 + fe4,
             *                (item.h + item.y) + <judge offset> + f0c,
             *                w, h, -1)
             *
             * so the x IS the lane's centre less half the bomb - which the
             * port had - but the y is drawTex's TOP EDGE, not a centre. The
             * port subtracted another h/2, putting a 120px bomb sixty pixels
             * above the line it is supposed to burst on. A zero Size takes
             * the texture's own, as everywhere else in this family. */
            float cx = (float)t->x + (float)t->w * 0.5f;
            /* THE ROW IS THE TRACK'S BOTTOM PLUS THE BAR'S SWAY:
             * gamepanels.cpp:5733 - (item.h + item.y) + (f1848 - g_1b2ef8c
             * - f18d8) + hot - the second term being the sway's offset
             * from the .pvi Coord. Measured on 7K: flare_bar at y 290.5 =
             * 375 - 1 - 83 - 0.5; the port's judge-row form gave 279.5. */
            float sway = s->pvi.target.count > 0 ? target_sway(s) : 0.0f;
            float cy = (float)(t->y + t->h) + sway + (float)s->pvi.cool_bomb.hot_y;
            /* EZ2CATCH's burst is on the catcher, not the lane's foot:
             * m470370 @0x470370 puts it at `f1950 + f1578` - the TargetBar's
             * y plus HeightHotSpot, no sway (0x470449): 377 - 95 = 282. */
            if (s->catcher_clip && s->pvi.target.count > 0)
                cy = (float)s->pvi.target.bars[0].y + (float)s->pvi.cool_bomb.hot_y;
            float w = (float)s->pvi.cool_bomb.w, h = (float)s->pvi.cool_bomb.h;

            blit(s->bomb[L->bomb_frame], cx - w * 0.5f, cy, w, h,
                 0xffffffff, 2, 2);
        }
    }

    /* THE LONGNOTEBOMB of the keys and scratch panels - Panel::m4288d0
     * @0x4288d0 and GFPanel::m4617e0 @0x4617e0: on every lane whose long
     * note is being held, FOUR frames round (the count is the code's, not
     * MaxFrame) of FrameDelay ticks each, additive, placed as the CoolBomb
     * is with the section's own size and HeightHotSpot. */
    if (!s->catcher_clip && s->long_bomb_frames > 0) {
        int delay = s->pvi.long_bomb.frame_delay > 0 ? s->pvi.long_bomb.frame_delay : 1;
        float sway = s->pvi.target.count > 0 ? target_sway(s) : 0.0f;

        for (i = 0; i < MAX_LANES; i++) {
            const ez2_pvi_track *t = &s->pvi.tracks[i];
            EzTexture *b = s->long_bomb[(s->long_tick[i] / delay) % 4];
            float w = (float)s->pvi.long_bomb.w, h = (float)s->pvi.long_bomb.h;

            if (!s->long_held[i] || !t->present || !t->enable || !b)
                continue;
            if (w <= 0.0f || h <= 0.0f) {
                int tw = 0, th = 0;

                ezTextureSize(b, &tw, &th);
                if (w <= 0.0f) w = (float)tw;
                if (h <= 0.0f) h = (float)th;
            }
            blit(b, (float)t->x + (float)t->w * 0.5f - w * 0.5f,
                 (float)(t->y + t->h) + sway + (float)s->pvi.long_bomb.hot_y,
                 w, h, 0xffffffff, 2, 2);
        }
    }

    /* EZ2CATCH's LONGNOTEBOMB - CatchPanel::m4707c0 @0x4707c0. Every lane
     * whose long fruit has its head caught and its tail still open (ffc,
     * raised at 0x46fc7e) loops long_effect_N - MaxFrame frames, FrameDelay
     * ticks each - at the size the section gives, centred on the lane, its
     * top at the TargetBar's y plus HeightHotSpot (377 - 75), additive. */
    if (s->catcher_clip && s->long_bomb_frames > 0 && s->pvi.target.count > 0) {
        int delay = s->pvi.long_bomb.frame_delay > 0 ? s->pvi.long_bomb.frame_delay : 1;
        int nf = s->pvi.long_bomb.max_frame > 0 ? s->pvi.long_bomb.max_frame
                                                : s->long_bomb_frames;
        int f;

        if (nf > s->long_bomb_frames)
            nf = s->long_bomb_frames;
        f = (int)((s->frame / (unsigned)delay) % (unsigned)nf);
        for (i = 0; i < MAX_LANES; i++) {
            const ez2_pvi_track *t = &s->pvi.tracks[i];
            float w = (float)s->pvi.long_bomb.w, h = (float)s->pvi.long_bomb.h;

            if (!s->long_held[i] || !t->present || !t->enable || !s->long_bomb[f])
                continue;
            blit(s->long_bomb[f], (float)t->x + (float)t->w * 0.5f - w * 0.5f,
                 (float)s->pvi.target.bars[0].y + (float)s->pvi.long_bomb.hot_y,
                 w, h, 0xffffffff, 2, 2);
        }
    }

    ez2_skin_lift_pop(s);
    /* The two flashes go up with the line as far as there is room for the combo
     * over the field's top; a line above them leaves them on the plate. */
    if (s->lift > 0.0f)
        ezPushShiftY(s->lift < LIFT_FLASHES ? -s->lift : -LIFT_FLASHES);

    /* The combo clip: the unit clip for the digit count, its digit cells set,
     * played from the frame it was triggered on and left on its last frame. */
    if (s->combo_active >= 0 && s->combo_clip[s->combo_active]) {
        /* AT ITS HOT SPOT. m42b830 @0x42b830 reads the pair straight after
         * the font and parks the chart there once, at load:
         *
         *     (a quoted block of the reconstruction is left out of this copy)
         *
         * f214/f218 being the clip's own origin. The port drew the clip at
         * its authored coordinates with no origin at all, so the whole combo
         * sat HotSpot away from where it belongs - (-44, -9) on the shipped
         * StreetMix skin. (The origin is panel-relative and set once; it is
         * NOT re-anchored on the lane that was hit.) */
        ez2_bga_clip *c = s->combo_clip[s->combo_active];
        int n = ez2_bga_clip_frames(c);
        int f = (int)((s->now - s->combo_at) / (1000.0 / 60.0));
        /* EZ2CATCH's combo FOLLOWS THE CATCHER: m471830 @0x471830
         * overwrites the chart's x every frame with `f18 + f14 - 100`
         * (0x471a57) - the field's x plus the paddle's, 100 left - and
         * keeps the HotSpot's y; the HotSpot x is never used. */
        if (n > 0 && f < n && s->combo_fade < 100) {
            int through = s->combo_fade > 0 && ezSeeThroughBegin();

            ez2_bga_clip_draw_at(c, f,
                                 s->catcher_clip ? s->paddle_anchor - 100.0f
                                                 : (float)s->pvi.combo.hot_x,
                                 (float)s->pvi.combo.hot_y);
            if (through)
                ezSeeThroughEnd((float)s->combo_fade / 100.0f);
        }
    }

    /* The judgement flash, once through and gone. */
    if (s->judge_active >= 0 && s->judge_clip[s->judge_active]) {
        /* The same origin rule as the combo above - [Judgment] carries its
         * own HotSpot (-15, -14 on the shipped StreetMix skin) and the port
         * was drawing the flash without it. */
        ez2_bga_clip *c = s->judge_clip[s->judge_active];
        int n = ez2_bga_clip_frames(c);
        int f = (int)((s->now - s->judge_at) / (1000.0 / 60.0));
        if (n > 0 && f < n) {
            int through = s->judge_fade > 0 && s->judge_fade < 100 && ezSeeThroughBegin();

            /* THE CATCH PLATE RIDES THE PADDLE: CatchPanel's update
             * (gamepanels.cpp:4686) puts its judgement chart at (f18 + f14
             * - 280, f154c) - the field's x plus the paddle's, 280 left,
             * at the section's own y. Measured: decision_fail at 111.5 with
             * the bar at 93.5; the port drew it at the field's centre. */
            if (s->judge_fade < 100)
                ez2_bga_clip_draw_at(c, f,
                                     (float)s->pvi.judgment.hot_x +
                                     (s->catcher_clip ? s->paddle_anchor - 280.0f : 0.0f),
                                     (float)s->pvi.judgment.hot_y);
            if (through)
                ezSeeThroughEnd((float)s->judge_fade / 100.0f);
        } else
            s->judge_active = -1;
    }
    ez2_skin_lift_pop(s);
    (void)combo;
}

void ez2_skin_on_judge(ez2_skin *s, ez2_judgement j, int lane, int timing)
{
    if (!s || j <= EZ2_J_NONE || j > EZ2_J_MISS)
        return;
    s->judge_active = (int)j;
    s->judge_at = s->now;
    s->judge_fresh = 1;
    /* [RubyKeyPanel]'s FailStr: the press flash m42d370 @0x42d370
     * (src/panelpress.cpp:69) attaches it on game grade 1 or 2 - an unhit
     * note or the mash band - and attaches NOTHING on any other grade. */
    if (s->pvi.ruby_key.enable) {
        if (j == EZ2_J_MISS || j == EZ2_J_FAIL) {
            s->ruby_fail_active = 1;
            s->ruby_fail_at = s->now;
            s->ruby_fail_fresh = 1;
        } else
            s->ruby_fail_active = 0;
    }
    /* Panel::m4280a0 @0x4280a0: with [JudgmentTex] Enable, cell 1 of the
     * attached judgement chart takes the grade's plate - for EVERY grade,
     * not COOL alone (SCREEN-AUDIT.md 5.9).
     *
     * AND THE LAST TWO KEY NAMES ARE CROSSED. The block is read
     * POSITIONALLY - `Panel::m428000` @0x428000 takes Enable and then six
     * textures straight into f1448[0..5], in the file's order, which is
     * KoolTex, FastCoolTex, SlowCoolTex, GoodTex, MissTex, FailTex - and
     * m4280a0 then indexes it by the GAME's grade:
     *
     *     grade 5 (KOOL) -> [0]        grade 2 -> [4], the file's MissTex
     *     grade 4 (COOL) -> [2] / [1]  grade 1 -> [5], the file's FailTex
     *     grade 3 (GOOD) -> [3]
     *
     * Game grade 1 is a note that was never pressed (ez2/score.h) and game
     * grade 2 is the mash band - so an UNHIT note wears the plate the .pvi
     * calls FailTex and a mashed one wears MissTex, which is the opposite
     * of what the two key names suggest. Measured: a silent stage draws
     * decision_fail 3156 times on the original where the port drew
     * decision_miss at the same frames. The COUNTS are not crossed - the
     * original's own log calls those notes MISS, as the port does - only
     * the plates. */
    if (s->judge_clip[j] && s->pvi.judgment_tex.enable) {
        int plate = -1;

        switch (j) {
        case EZ2_J_KOOL: plate = JPLATE_KOOL; break;
        case EZ2_J_COOL: plate = timing == 1 ? JPLATE_COOL_FAST
                               : timing == 0 ? JPLATE_COOL_SLOW : -1; break;
        case EZ2_J_GOOD: plate = JPLATE_GOOD; break;
        case EZ2_J_FAIL: plate = JPLATE_MISS; break;
        case EZ2_J_MISS: plate = JPLATE_FAIL; break;
        default: break;
        }
        if (plate >= 0 && s->judge_plate[plate])
            ez2_bga_clip_set_texture_ref(s->judge_clip[j], 1, 0, s->judge_plate[plate]);
    }
    if ((j == EZ2_J_KOOL || j == EZ2_J_COOL || j == EZ2_J_GOOD) &&
        lane >= 0 && lane < MAX_LANES && s->bomb_frames > 0)
        s->lane[lane].bomb_at = s->now > 0.0 ? s->now : 1.0;
}

void ez2_skin_on_combo(ez2_skin *s, long combo)
{
    char buf[32], ref[EZ2_PVI_PATH + 16], full[2048];
    int len, i, unit;
    ez2_bga_clip *c;

    if (!s)
        return;
    if (combo <= 0) {
        s->combo_active = -1;
        s->combo_shown = 0;
        return;
    }
    snprintf(buf, sizeof buf, "%ld", combo);
    len = (int)strlen(buf);
    unit = len < 1 ? 0 : (len > 4 ? 3 : len - 1);
    c = s->combo_clip[unit];
    if (!c)
        return;
    /* The unit clip's digit cells are its layers after the word (layer 1),
     * filled the way drawLine @0x467670 fills every cell run: from the LAST
     * character, so layer 2 is the ones digit, layer 3 the tens (combo00.str
     * has exactly layers 2 and 3 for a two-digit combo). */
    for (i = 0; i < len; i++) {
        int d = buf[len - 1 - i] - '0';

        /* the font the skin loaded, lent: a load here read the disk on
         * every hit (2143 loads in 40 s of a song) */
        if (s->combo_font[d]) {
            ez2_bga_clip_set_texture_ref(c, 2 + i, 0, s->combo_font[d]);
            continue;
        }
        snprintf(ref, sizeof ref, "%s%c.bmp", s->pvi.combo.font, buf[len - 1 - i]);
        if (resolve(s, ref, full, sizeof full))
            ez2_bga_clip_set_texture(c, 2 + i, 0, full);
    }
    s->combo_active = unit;
    s->combo_at = s->now;
    s->combo_fresh = 1;
    s->combo_shown = combo;
}

/* ---- the skin importer's view (skin.h) ------------------------------------ */

struct EzTexture *ez2_skin_part_texture(const ez2_skin *s, ez2_skin_part part, int i)
{
    if (!s || i < 0)
        return 0;
    switch (part) {
    case EZ2_SKIN_SCORE_FONT:     return i < FONT_DIGITS ? s->score_font[i] : 0;
    case EZ2_SKIN_MAX_COMBO_FONT: return i < FONT_DIGITS ? s->mc_font[i] : 0;
    case EZ2_SKIN_COMBO_FONT:     return i < FONT_DIGITS ? s->combo_font[i] : 0;
    case EZ2_SKIN_BOMB:           return i < s->bomb_frames ? s->bomb[i] : 0;
    case EZ2_SKIN_GAUGE_BACK:     return i == 0 ? s->gauge_back : 0;
    case EZ2_SKIN_GAUGE_FILL:     return i == 0 ? s->gauge_fill : 0;
    case EZ2_SKIN_MEASURE:        return i < s->measure_frames ? s->measure[i] : 0;
    case EZ2_SKIN_PRESS_BAR:      return i < MAX_LANES ? s->lane[i].bar : 0;
    case EZ2_SKIN_TARGET:
        if (s->target_count > 0)
            return i < s->target_count ? s->target_frames[i] : 0;
        return i == 0 ? s->target : 0;
    }
    return 0;
}

int ez2_skin_target_rest(const ez2_skin *s, float *x, float *y, int *alpha_blend)
{
    const ez2_pvi_target *tb;

    if (!s || s->pvi.target.count <= 0 || !s->pvi.target.enable || !s->target)
        return 0;
    tb = &s->pvi.target.bars[s->target_style];
    *x = (float)tb->x;
    *y = (float)tb->y;
    *alpha_blend = s->gf;
    return 1;
}

int ez2_skin_beam_levels(const ez2_skin *s, float *out, int max)
{
    int order[MAX_LANES], n = 0, i, j;

    if (!s || !out)
        return 0;
    for (i = 0; i < MAX_LANES && i < s->pvi.track_count; i++) {
        if (!ez2_skin_lane_enabled(s, i))
            continue;
        for (j = n; j > 0 && ez2_skin_lane_x(s, order[j - 1]) > ez2_skin_lane_x(s, i); j--)
            order[j] = order[j - 1];
        order[j] = i;
        n++;
    }
    for (j = 0; j < n && j < max; j++) {
        const LaneTex *L = &s->lane[order[j]];
        int mx = s->pvi.tracks[order[j]].bar_max_h;

        out[j] = (L->bar_state != 0 && mx > 0) ? L->bar_h / (float)mx : 0.0f;
    }
    return n < max ? n : max;
}

int ez2_skin_note_frames(const ez2_skin *s, int lane)
{
    if (!s || lane < 0 || lane >= MAX_LANES)
        return 0;
    /* the catch field's fruit takes no beat frame (ez2_skin_draw_note) */
    if (s->catcher_clip)
        return s->lane[lane].note_frames > 0 ? 1 : 0;
    return s->lane[lane].note_frames;
}

void ez2_skin_omit_target(ez2_skin *s, int omit)
{
    if (s)
        s->omit_target = omit;
}

struct ez2_bga_clip *ez2_skin_judge_clip(const ez2_skin *s, ez2_judgement j)
{
    return s && j > EZ2_J_NONE && j <= EZ2_J_MISS ? s->judge_clip[j] : 0;
}

struct ez2_bga_clip *ez2_skin_combo_clip(const ez2_skin *s, int digits)
{
    return s && digits >= 1 && digits <= 4 ? s->combo_clip[digits - 1] : 0;
}

int ez2_skin_resolve(const ez2_skin *s, const char *ref, char *out, size_t n)
{
    return s ? resolve(s, ref, out, n) : 0;
}

/* The play field drawn from the game's own skin - the .pvi (ez2/pvi.h) and
 * the textures and clips it names.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * What the game's Panel draws is entirely what its skin file says: per lane
 * a fill, borders, a press glow and a rising press bar, animated note bars;
 * across the field the key panel bitmap, the groove gauge (a back plate and
 * a fill strip clipped to the gauge), the score and max-combo digit fonts,
 * the combo clip with its digit cells, the judgement flash clips, the bombs
 * on a hit. This module owns all of that so `ez2play` only says WHERE the
 * notes are and WHAT happened; the skin says how it looks.
 *
 * Coordinates are the file's - a 640x480 field, which is the port's own
 * screen. Lane indices are the mode's lane order (ez2/gds.h), which is also
 * the .pvi's Track order. A skin that fails to load leaves the caller to its
 * own drawing; every texture the skin cannot find is simply not drawn, never
 * an error - a mode whose tree lacks a texture plays like the game does. */
#ifndef EZ2_SKIN_H
#define EZ2_SKIN_H

#include "../ez2/pvi.h"
#include "../ez2/score.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ez2_skin ez2_skin;

/* Load System\<mode>\panel\STYLE_<mode>1_<player>.pvi and everything it
 * names. NULL when the file is missing or unreadable. */
ez2_skin *ez2_skin_load(const char *root, const char *mode_name, int player);
void      ez2_skin_free(ez2_skin *s);

/* The full option set: `black` picks the "_Black_" panel spelling (falling
 * back to the plain one when the mode does not ship it), `note_style` the
 * NoteAniTexture index (out of range falls back to 0). */
/* `style` is the play field's STYLE_<mode><style>_<player>.pvi number, ONE
 * BASED as the filenames are - the song select's pedal cycles it while the
 * option panel is up (g_37dcf1c + 1). Out of range falls back to 1. */
/* `cv2` picks the CV2 panel directory - see ez2/pvi.h. */
ez2_skin *ez2_skin_load_ex(const char *root, const char *mode_name, int player,
                           int black, int note_style,
                           int style, int cv2);

/* Whether the Black panel is the one that loaded (a style without one falls
 * back to the plain panel). */
int ez2_skin_is_black(const ez2_skin *s);

/* EZ2CATCH's key panel, side panels and gauge back, which its panel draws
 * AFTER the fruit (ez2_skin_draw_bed leaves them out for that field). A
 * no-op on every other field. */
void ez2_skin_draw_panel(ez2_skin *s);

/* EZ2CATCH's BLACK background option: dim the field window (drawn first,
 * by ez2_skin_draw_bed). */
void ez2_skin_set_overlay(ez2_skin *s, int on);

/* Lane `lane` (the skin's track number) has a long note under way - held on
 * a key, or a caught long fruit, its tail still open - which loops the
 * LongNoteBomb on it. */
void ez2_skin_set_long_held(ez2_skin *s, int lane, int held);

/* THE AUTO ASSIST: lane `lane` is played for the player. It wears the AUTO
 * badge (ez2_skin_draw_auto, over the notes), and its notes light only the
 * bomb - ez2_skin_on_assist in place of ez2_skin_on_judge. */
void ez2_skin_set_auto(ez2_skin *s, int lane);
void ez2_skin_draw_auto(ez2_skin *s);
void ez2_skin_on_assist(ez2_skin *s, int lane);

/* EZ2CATCH's character, 1..7: `Catcher<n>\Bar<n>.str` and its two
 * fallback frames (CatchPanel::LoadPVI's tail, catchpanelgds.cpp:195,
 * `g_1b2efa0 + 1`). The load picks Catcher1; a tree without the asked-for
 * folder keeps it. */
void ez2_skin_set_catcher(ez2_skin *s, int n);

/* The groove light's pulse period - one beat, 60000/bpm; the front plate
 * fades across it and snaps back (m42cf40 @0x42cf40's second layer). Zero
 * leaves the light unpulsed. */
void ez2_skin_set_beat(ez2_skin *s, double period_ms);

/* The scroll speed the panel's own readout shows (SpaceMix's SPEED window),
 * in percent; 0 shows none. */
void ez2_skin_set_speed(ez2_skin *s, int percent);

/* One measure boundary crossing the field at `y` (its vertical centre) -
 * the caller walks the visible boundaries; the art, animation and blend are
 * the skin's. */
void ez2_skin_draw_measure(ez2_skin *s, float y);

/* The same line, but only across `x`..`x+w`.
 *
 * THE MEASURE LINE IS ONE FULL-WIDTH SPRITE from the .pvi, which is right
 * while the whole field scrolls together. It stops being right the moment two
 * players run different note speeds: a boundary is at a different height for
 * each of them, and a single line spanning both fields would be at the wrong
 * height for one. So a split field draws it twice, each clipped to that
 * player's lanes. `ez2_skin_draw_measure` is exactly this with the .pvi's own
 * rectangle, so the unsplit path is unchanged. */
void ez2_skin_draw_measure_span(ez2_skin *s, float y, float x, float w);

/* Reload ONE lane's note series from a different NoteAniTexture index.
 *
 * PER-PLAYER NOTE SKINS WITHOUT A SECOND SKIN. Two players wanting different
 * notes looks at first like two `ez2_skin` loads, and that is the wrong shape:
 * it would double the texture set, and then every shared piece of furniture -
 * the bed, the key panel, the front plate, the lane geometry - would exist
 * twice and have to be reconciled, because those span the whole field and
 * there is only one field.
 *
 * The notes are the only part that is genuinely per player, and they are
 * already stored PER LANE (`LaneTex.note[]`). Each player owns a set of lanes,
 * so their style is applied to their own lanes and nothing else moves.
 *
 * Returns 1 if the lane now has a note series. An unshipped style falls back
 * to index 0, the way loading does. */
int ez2_skin_lane_note_style(ez2_skin *s, int lane, int note_style);

/* Geometry the caller lays its notes on. */
int   ez2_skin_lane_enabled(const ez2_skin *s, int lane);
float ez2_skin_lane_x(const ez2_skin *s, int lane);        /* left edge */
float ez2_skin_lane_w(const ez2_skin *s, int lane);
float ez2_skin_judge_y(const ez2_skin *s);
/* JUDGEMENT CHANGE (ez2/selectcode.h): the keys panels' notes and measure lines
 * `dy` off the judge line, for every skin; the target bar stays. 0 is off. */
void ez2_skin_set_note_dy(float dy);

/* The field's horizontal extent in design space, over the ENABLED tracks -
 * `ez2_layout_anchor_for_box` (../ez2/layout.h) turns it into the screen edge
 * this skin belongs to when the canvas is wider than 640. Returns 0 when the
 * skin has no enabled track, leaving the outputs untouched. */
int   ez2_skin_field_bounds(const ez2_skin *s, int *left, int *right);

/* One lane's width, which EZ2CATCH's paddle measures itself in - m46d360
 * @0x46d360 takes a single `width` for the whole field and steps lane `i` at
 * `i * width`, so this is the field's pitch rather than any one track's own
 * box. Falls back to an even share of the screen with no skin. */
int   ez2_skin_lane_width(const ez2_skin *s, int lane_count);

/* EZ2CATCH's paddle, at `x` in the same space m46d360 @0x46d360 keeps it -
 * measured from the field's left edge in lane widths - covering `half` to
 * its left and one lane to its right, which is that function's own
 * `x > lo - half && lo + width > x` written as a box. `open` is the
 * per-lane result so the drawn box and the judged lanes cannot disagree. */
void  ez2_skin_draw_paddle(ez2_skin *s, float x, float half, int lane_count,
                           const int *open);                 /* the target line */
float ez2_skin_line_bottom(const ez2_skin *s);             /* the target bar's lower edge */
/* THE LIFT (the port's own, ez2/lanecover.h): the line and all that is drawn on
 * it - notes, beams, bursts, combo, judgement, catcher - go up together by so
 * many of the game's pixels. Every y above stays as authored: the notes are
 * drawn between push and pop, the rest does it itself. */
void ez2_skin_set_lift(ez2_skin *s, float px);
/* THE COMBO SEEN THROUGH, word and number, and the judgement apart from it:
 * percent of what is behind that shows; 100 = not drawn. The port's own too. */
void ez2_skin_set_text_fade(ez2_skin *s, int combo, int judge);
void ez2_skin_lift_push(const ez2_skin *s);
void ez2_skin_lift_pop(const ez2_skin *s);
float ez2_skin_field_top(const ez2_skin *s);               /* where notes appear */
const ez2_pvi *ez2_skin_pvi(const ez2_skin *s);

/* Once per frame, before drawing: advances the press bars and the frame
 * counters. `lane_down` is indexed by lane. */
void ez2_skin_tick(ez2_skin *s, double now_ms, const int *lane_down, int lanes);

/* Layer 1: the lane bed - fills, borders, press glows and bars, the key
 * panel, the groove-light back plate, the gauge back plate, the target line. */
void ez2_skin_draw_bed(ez2_skin *s);

/* A note on `lane` whose head is at `y`; a hold reaches up to `hold_top`
 * (pass y for a tap). `judged` dims it. */
/* `rate` is the lane's scroll factor (the original's e->fe8: MeasureScale
 * times the live rate) - it sizes the BEAM, the pair of lane-edge lines the
 * tap and hold drawers run a fourteenth of the field above and below every
 * note in the lane's bk1/bk2 colours; 0 draws none. */
/* `c_head` / `c_tail` are the fader colours (ez2/optword.h,
 * ez2_optwords_note_color) at the head and the tail - 0xffffffff for both
 * with no fader option up. A tap takes `c_head`. */
void ez2_skin_draw_note(ez2_skin *s, int lane, float y, float hold_top,
                        int judged, float rate,
                        unsigned int c_head, unsigned int c_tail);

/* Layer 2b: the press glows, over the notes. `lane_down` by lane. */
void ez2_skin_draw_press(ez2_skin *s, const int *lane_down);

/* The chart position (ticks) and the beat (ticks), for the counters the
 * original keys on f28 % f2c: the target bar's cycling frame and the groove
 * light's pulse. Set once a frame before the draw. */
void ez2_skin_set_chart_pos(ez2_skin *s, int tick, int beat);

/* The GF panel family (ScratchMix, the 6th style's director): its key
 * panel and target bar are alpha-blended 5/6 where Panel's are opaque and
 * additive (measured on playscratch_hits). Set once after open. */
void ez2_skin_set_gf(ez2_skin *s, int gf);

/* The lane's note texture height in pixels (the first variant), or 0 when
 * the lane has none. The drawers cull a note when its top edge is a whole
 * texture height above the field (`e->f08 - vh > y`), so the window a
 * note enters through is the sprite's own size. */
float ez2_skin_note_h(const ez2_skin *s, int lane);
/* The lane's bottom edge (Coord y + Size h): where the drawers drop a note
 * whose top edge has passed it (`yv >= e->f10 + e->f08`). */
float ez2_skin_lane_bottom(const ez2_skin *s, int lane);

/* Layer 3: the readouts and effects - the gauge fill, score, max combo, the
 * combo clip, the judgement flash and the bombs. `gauge01` is 0..1. */
void ez2_skin_draw_front(ez2_skin *s, long score, long max_combo, long combo,
                         float gauge01);

/* Events. A judgement restarts the flash clip (and a bomb on the lane for
 * GOOD or better); a combo change restarts the combo clip. `timing` says
 * whether the press was early (1) or late (0), or -1 when it does not
 * apply - a COOL then shows the skin's fast/slow plate ([JudgmentTex]'s
 * FastCoolTex / SlowCoolTex) in place of the plain one. */
void ez2_skin_on_judge(ez2_skin *s, ez2_judgement j, int lane, int timing);
void ez2_skin_on_combo(ez2_skin *s, long combo);

/* THE SKIN IMPORTER'S VIEW (SKIN-EDITOR-ROADMAP.md C: ez2play
 * --export-skin play): what the skin loaded, read-only. A picture by what
 * it is and its index (a digit, a frame), 0 past the end or when the skin
 * has none; the judgement flash clips by grade and the combo clips by digit
 * count (1..4); and the skin's own path resolution (the panel directory,
 * then the asset root, `.bmp` as `.abm` first). */
typedef enum ez2_skin_part {
    EZ2_SKIN_SCORE_FONT, EZ2_SKIN_MAX_COMBO_FONT, EZ2_SKIN_COMBO_FONT,
    EZ2_SKIN_BOMB, EZ2_SKIN_GAUGE_BACK, EZ2_SKIN_GAUGE_FILL, EZ2_SKIN_MEASURE,
    EZ2_SKIN_TARGET,                    /* the target bar's frames, by the beat */
    EZ2_SKIN_PRESS_BAR                  /* a track's press beam (i = the track) */
} ez2_skin_part;
struct EzTexture;
struct ez2_bga_clip;
struct EzTexture   *ez2_skin_part_texture(const ez2_skin *s, ez2_skin_part part, int i);
struct ez2_bga_clip *ez2_skin_judge_clip(const ez2_skin *s, ez2_judgement j);
struct ez2_bga_clip *ez2_skin_combo_clip(const ez2_skin *s, int digits);
int ez2_skin_resolve(const ez2_skin *s, const char *ref, char *out, size_t n);
/* The target bar's sway now, design pixels (0 for a skin with no bar):
 * what the bar and the bombs' row move by. */
float ez2_skin_target_sway(const ez2_skin *s);
/* The target bar where it rests (its .pvi Coord, no sway): 1 and its x, y
 * and whether it is drawn 5/6 (else additive 2/2) when the bar is a
 * picture; 0 when the skin draws none or a plain rectangle. And the bed
 * without it, for the importer to draw the bar on its own. */
int  ez2_skin_target_rest(const ez2_skin *s, float *x, float *y, int *alpha_blend);
void ez2_skin_omit_target(ez2_skin *s, int omit);
/* The press beams' levels, 0..1 of each track's MaxHeight (0 idle), the
 * enabled tracks in their order across the field from the left; how many
 * (at most `max`). */
int  ez2_skin_beam_levels(const ez2_skin *s, float *out, int max);
/* A note's BEAM (the tap and hold drawers' thin lines at the lane's edges,
 * ez2_skin_draw_note): its up to three segments as screen spans - out[0..1]
 * the one above the note (top y, length; its colour at the BOTTOM, fading
 * up), out[2..3] the one below (top, length; colour at the top, fading
 * down, stopped at the target bar's bottom), out[4..5] a hold body's (top,
 * length; colour at the top). 0 when the lane draws none. `rate` is what
 * the draw is handed. The colour (the lane's BkColor1 as the drawer reads
 * it) is ez2_skin_note_beam_color, 0 for none. */
int      ez2_skin_note_beams(const ez2_skin *s, int lane, float y, float hold_top, float rate,
                             float out[6]);
unsigned ez2_skin_note_beam_color(const ez2_skin *s, int lane);
/* How many beat frames a lane's notes cycle through (1 when they do not). */
int  ez2_skin_note_frames(const ez2_skin *s, int lane);

#ifdef __cplusplus
}
#endif

#endif /* EZ2_SKIN_H */

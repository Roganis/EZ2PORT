/* The song select's hidden code: a pedal held and FX1 three times.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * m446440 @0x446440 watches the pedals: while one is held each effector button
 * (6..9) and white key (10..14, 18..22) that goes down is a command, and
 * m4462e0 @0x4462e0 matches the run of them against three sequences at
 * 0x4aaf18; the pedal let go forgets them. Final EX ships ONE that can be
 * entered, {6, 6, 6}, toggleOption's 1: "FIX TARGETBAR", which the screen calls
 * JUDGEMENT CHANGE. The other two (the course gauge, the catch judging) begin
 * with the terminator, which no button sends.
 *
 * What it does is in the drawing alone (Panel::m428c60 @0x428c60): the notes,
 * their beams and the measure lines stand two pixels higher and the target bar
 * where it was, so a note meets the bar that much later. The judging is not
 * told. */
#ifndef EZ2_SELECTCODE_H
#define EZ2_SELECTCODE_H

#define EZ2_CODE_FX1 6                  /* cab inputs: FX1..FX4 are 6..9 */
#define EZ2_JUDGE_CHANGE_DY (-2.0f)     /* 0x48e4b8 */

typedef struct ez2_select_code {
    int held;                           /* the pedal, at the last tick */
    int seq[10], len;
} ez2_select_code;

/* One tick, before its keys: is a pedal down? The tick it goes down on takes no
 * command yet (getState 3, not 2). */
void ez2_select_code_tick(ez2_select_code *c, int pedal);
/* A button went down this tick: 1 when it completes the code. */
int  ez2_select_code_key(ez2_select_code *c, int code);

#endif

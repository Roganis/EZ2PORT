/* The lamp path, wired up: the model, the bindings and the hardware.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Three pieces exist separately so each can be tested on its own -
 *
 *     ez2/lamps.h    the original's 32 output channels and the rules that
 *                    move them. No dependencies, no hardware.
 *     ez2/lampcfg.h  which device output drives which lamp. Text.
 *     platform.h     ezLights*, which opens devices and writes reports.
 *
 * - and this is the one file that knows all three, so a tool needs one call a
 * frame rather than a lamp subsystem of its own. It lives beside the BGA
 * renderer for the same reason that does: it needs the platform seam, so it
 * cannot be in ez2core, and more than one tool wants it, so it should not be
 * inside one.
 *
 * ---- the screen shapes ---------------------------------------------------
 *
 * The original does not have one lamp routine; each screen drives the lamps
 * its own way, and the four shapes are reproduced as they are:
 *
 *     TITLE / MODE SELECT   blinkAlternateLamps @0x44b330, every frame, plus
 *                           the START lamps
 *     SONG SELECT           SongSelectDirector::update2 @0x446540's own blink
 *                           - a different counter and a different duty - plus
 *                           the START lamps
 *     PLAY                  the key lamps ROUTED to the buttons (m4189e0 /
 *                           m418a50 / m418af0 at stage setup), so a lamp
 *                           lights under the hand with nothing per-frame
 *                           deciding it, plus BattleMode's intro pulse
 *     ANYTHING ELSE         dark - setFlags(0), which is what every screen's
 *                           teardown does
 *
 * ---- the port's input channels are not the cabinet's slots ---------------
 *
 * The routed lamps follow SLOTS - the 26 entries bindButtons @0x418c90
 * creates, numbered the way the `.gds` files number them. The port's own input
 * enum (platform.h's EZ_IN_*) is a different numbering, and in one place a
 * different SHAPE: the cabinet has four buttons above the keys that the `.gds`
 * descriptors call keys six and seven of each side (codes 6/7 and 8/9), while
 * the port exposes them twice, as EZ_IN_KEY6/KEY7 and as EZ_IN_EFFECT1..4.
 * They are the same four physical buttons, so this ORs the pair - a slot is
 * held when either channel that names it is held. Anything else would leave a
 * lamp dark under a pressed button.
 */
#ifndef EZ2_LIGHTS_H
#define EZ2_LIGHTS_H

#include "../ez2/lamps.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Which shape the current screen wants. */
enum {
    EZ2_LIGHTS_DARK = 0,   /* every lamp off - a screen's teardown */
    EZ2_LIGHTS_TITLE,      /* TitleDirector::tickLamps + the START lamps */
    EZ2_LIGHTS_MODESELECT, /* blinkAlternateLamps + the START lamps */
    EZ2_LIGHTS_SELECT,     /* the select screen's own blink + the START lamps */
    EZ2_LIGHTS_PLAY,       /* routed to the buttons + the intro pulse */
    /* The operator's LIGHTING TEST page - TestLighting @0x476020, whose ctor
     * arms all three routing groups so every key lamp follows its button while
     * the page is up, for BOTH seats and whoever is or is not in the game. The
     * page's own two rows drive the neon and the four cabinet lamps directly
     * (TestLightingSink::onMenu @0x475e60), so this shape sets no pattern of
     * its own - it routes, and lets the page set what it sets. */
    EZ2_LIGHTS_TEST
};

/* Load the bindings and open whatever is bound. `cfg_path` null means the
 * default (~/.config/ez2port/lights.ini).
 *
 * Returns the number of lamps that have somewhere to go, which is 0 on a
 * machine with no lighting board - the normal case, and not an error. The
 * model runs either way, so a caller can read it for an on-screen overlay
 * whatever the answer was. */
int  ez2_lights_open(const char *cfg_path);
void ez2_lights_close(void);

/* The screen shape, and the state the shapes need. Call when something
 * changes, not every frame; the values are remembered.
 *
 * `mode` is the game's mode index (g_modeIndex), which decides which lamps a
 * player's row has - see ez2_lamps_player. `both_banks` is the select screen's
 * ClubMix/SpaceMix/10RadioMix/14RadioMix test. */
void ez2_lights_screen(int screen);
void ez2_lights_mode(int mode, int both_banks);
void ez2_lights_players(int p1_joined, int p2_joined);
void ez2_lights_credit(int enough_credit);
/* The title: a seat has been taken (the START press), so the lamps flash. */
void ez2_lights_title_seated(int seated);
/* The title: this frame is the first with a coin in (`m_restart == 1` -
 * update2 counts it up while `have > 0`), which puts the lamp walk back to
 * its first picture on the next lamp tick. */
void ez2_lights_title_restart(void);
/* The song select: keys 2 and 4 follow their buttons (inputRubyMix @0x43b8d0
 * and the other mode handlers: `getState(0xb) == 3 -> setOutput(0x11, 1)`,
 * else 0, for a joined seat) - the lamps read the buttons themselves. The
 * effector row shows the options: `page` and `v` are ez2_lamps_select_fx's.
 * Call it on the frames the wheel is live; it holds still otherwise. */
void ez2_lights_select_fx(int page, const int v[4]);
/* BattleMode::update2 @0x41c660: the intro pulse runs only while the READY
 * clip is up and past frame 0xcd; once the count latches the player lamps
 * go off. Tell the frame which state the play screen is in. */
void ez2_lights_ready(int counting_past_cue);
/* update2 @0x4249e0: `setOutput(4, now % beat < beat * 2 / 3)` - output 4
 * blinks on the beat at two-thirds duty for the whole song. */
void ez2_lights_beat(int on);

/* THE PORT'S OWN: a button the song that plays itself presses, by its slot
 * (ez2/lamps.h), so its lamp shows a passer-by which button a key of the
 * screen is. Beside the real buttons, in the play shape alone; leaving that
 * lets go of them all. */
void ez2_lights_auto(int slot, int down);

/* Once a frame, after input has been polled. Reads the input levels into the
 * slot trackers, runs the screen's shape, resolves the routing and pushes the
 * result at the hardware.
 *
 * `advance` says whether this iteration is a 60 Hz TICK. The screens' shapes
 * are frame counters at the cabinet's rate - blinkAlternateLamps @0x44b330 is
 * "fifteen of thirty", BattleMode's pulse "forty of sixty" - and the port's
 * loops do not all run at 60: the paced screens sleep ~16 ms an iteration and
 * pass 1, but the PLAY loop deliberately runs free (about 4,800 iterations a
 * second here, see ../LATENCY.md) and must pass 1 only on a real 60 Hz
 * boundary, or a one-second blink becomes a flicker.
 *
 * The tracking, the routing and the hardware write happen every call either
 * way - those follow the buttons, not the clock. */
void ez2_lights_frame(int advance);

/* The model, for a caller that wants to read the channels - a debug overlay,
 * a test - or drive one directly the way a screen does with setOutput. */
ez2_lamps *ez2_lights_model(void);

/* How many lamps ended up bound to something, and to how many devices - for
 * the one line a tool prints at startup. */
int  ez2_lights_bound(void);
int  ez2_lights_devices(void);

#ifdef __cplusplus
}
#endif

#endif /* EZ2_LIGHTS_H */

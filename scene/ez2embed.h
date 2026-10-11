/* The ABI of ez2embed, EZ2DEMOSCENE as a library (SCENE-RENDERER.md).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The library is built by the EZ2DEMOSCENE workspace (crates/ez_embed,
 * `libez2embed.so` / `ez2embed.dll`) and loaded at run time by
 * scene/scenehost.c; nothing links against it. Its one exported symbol
 * returns a versioned table. Within one EZS_ABI entries are only appended,
 * and `size` says how much of the table the library has, so a newer port
 * reads an older library's table safely.
 *
 * Every call is made with the port's GL context current, on the thread
 * that owns it. The library runs wgpu's GL backend ON that context and
 * leaves GL state changed behind it: the caller runs
 * ezPlatformGLStateReset after `render`.
 *
 * Mirrors crates/ez_embed/src/lib.rs (`Api`, `Clock`) field for field. */
#ifndef EZ2_SCENE_EZ2EMBED_H
#define EZ2_SCENE_EZ2EMBED_H

#include <stdint.h>

#define EZS_ABI 1

typedef struct EzsHost  EzsHost;    /* one per GL context */
typedef struct EzsScene EzsScene;   /* one loaded project */
typedef void *(*EzsGetProc)(const char *name);

typedef struct EzsClock {
    double song_ms;     /* the audio clock, what the player hears; <0 = no song */
    double beat;        /* beats since the chart's origin, fractional */
    float  bpm;         /* the tempo now; <= 1 = the scene's own */
    float  dt_ms;       /* since the last frame, for a free-running scene */
} EzsClock;

/* The play field this frame (SCENE-RENDERER.md step 3), for the scene's
 * live layers. Mirrors EZ2SKIN's crates/ez_game/src/field.rs. */
typedef struct EzsNote {
    float   x, w;           /* the lane's centre and width, fractions of the field */
    float   head, tail;     /* 0 = the judge line, 1 = the field's top; a tap's tail = head */
    int16_t lane;           /* the port's lane index */
    uint8_t player;         /* 0 = player one */
    uint8_t flags;          /* EZS_NOTE_HOLD, and the record's kind byte << 4 */
} EzsNote;
#define EZS_NOTE_HOLD 1
#define EZS_NOTE_KIND_SHIFT 4   /* kind = flags >> 4 (0..15; 7..12 are special) */

/* A note's beam this frame (set_note_beams): the thin lines at its lane's
 * edges above and below it, as the classic skin draws them. Heights as a
 * note's (0 = the judge line, 1 = the field's top): each segment's lower
 * edge and its length - `up` above the note (its colour at the bottom),
 * `down` below it to the target bar's bottom and a hold's `body` (their
 * colour at the top). A length of 0 is no segment. */
typedef struct EzsNoteBeam {
    float   up_base, up_len, down_base, down_len, body_base, body_len;
} EzsNoteBeam;

/* A measure line on the field this frame (set_measures). */
typedef struct EzsMeasure {
    float   at;             /* 0 = the judge line, 1 = the field's top */
    uint8_t player;         /* 0 = player one */
    uint8_t pad[3];
} EzsMeasure;

/* What a lane is (set_lane_roles), by the chart track it plays. */
enum {
    EZS_LANE_KEY = 0, EZS_LANE_SCRATCH = 1, EZS_LANE_PEDAL = 2, EZS_LANE_EFFECTOR = 3
};

typedef struct EzsLane {
    float   x, w;
    int16_t lane;
    uint8_t player;
    uint8_t held;           /* its key is down */
} EzsLane;

/* One entry of a list (SKIN-EDITOR-ROADMAP.md A3): a song on the wheel, a
 * ranking row. What `value` holds is the stream's (SKIN-INVENTORY in
 * SKIN-EDITOR-ROADMAP.md lists them). Mirrors crates/ez_embed's `Item`. */
typedef struct EzsItem {
    float   offset;         /* from the selection, in entries; fractional while it moves */
    int32_t index;          /* the entry's own number in the whole list */
    float   value[4];
} EzsItem;

typedef struct EzsApi {
    uint32_t abi, size;
    EzsHost  *(*host_new)(EzsGetProc get_proc);
    void      (*host_free)(EzsHost *);
    /* a project file (.ez2.json), else a built-in preset by name */
    EzsScene *(*scene_open)(EzsHost *, const char *path_utf8);
    void      (*scene_free)(EzsScene *);
    void      (*set_clock)(EzsScene *, const EzsClock *);
    void      (*set_signal)(EzsScene *, uint32_t id, float value);        /* step 2 */
    void      (*hit)(EzsScene *, uint32_t kind, int32_t lane, double song_ms); /* step 2 */
    /* draw into a GL_RGBA8 2D texture of w x h; 0 = drawn */
    int       (*render)(EzsScene *, uint32_t gl_texture, int w, int h);
    /* why the last call failed; host 0 = why host_new failed */
    const char *(*last_error)(EzsHost *);
    /* appended (check `size`): this frame's notes and lanes */
    void      (*set_field)(EzsScene *, const EzsNote *notes, int32_t n,
                           const EzsLane *lanes, int32_t lanes_n);
    /* appended: a note in `lane` was just judged `kind` (EZS_HIT_KOOL ..
     * EZS_HIT_FAIL) - a burst on the judge line */
    void      (*note_judged)(EzsScene *, int32_t lane, uint32_t kind);
    /* appended: a word from the game (EZS_TEXT_*), UTF-8 */
    void      (*set_text)(EzsScene *, uint32_t id, const char *utf8);
    /* appended (SKIN-EDITOR-ROADMAP.md A2): a word by NAME, `{name}` in the
     * scene's text - a screen's own plates (`text.<role>`) and the words
     * of the screen inventory (SKIN-INVENTORY in SKIN-EDITOR-ROADMAP.md) */
    void      (*set_word)(EzsScene *, const char *name, const char *utf8);
    /* appended (A3): a picture for the scene's `slot` (a plate showing a
     * game picture): the port's GL_RGBA8 texture, w x h, copied on the GPU
     * before the next render. gl_texture 0 empties the slot. */
    void      (*set_image)(EzsScene *, const char *slot, uint32_t gl_texture, int w, int h);
    /* appended: 1 when the scene shows the slot (so the port feeds only
     * those) */
    int       (*wants_image)(EzsScene *, const char *slot);
    /* appended (A3): the entries of the list `stream` this frame (replacing
     * the last); set_item_word gives entry `i` (its place in `items`) a
     * word, `{item.<name>}`; an entry's picture is the slot
     * `<stream>.<index>` (set_image). wants_list: 1 when a layer of the
     * scene is drawn per entry of the stream. */
    void      (*set_list)(EzsScene *, const char *stream, const EzsItem *items, int32_t n);
    void      (*set_item_word)(EzsScene *, const char *stream, int32_t i,
                               const char *name, const char *utf8);
    int       (*wants_list)(EzsScene *, const char *stream);
    /* appended: a picture for `slot` as pixels (RGBA8, top-down, w x h) -
     * for one that does not change every frame, whatever the texture's GL
     * format (an HD pack's are compressed) - and the size the port draws it
     * at, in design pixels (an HD or native-text picture has more pixels) */
    void      (*set_image_pixels)(EzsScene *, const char *slot, const uint8_t *rgba,
                                  int w, int h, float draw_w, float draw_h);
    /* appended (SKIN-EDITOR-ROADMAP.md B): what each lane is, EZS_LANE_*
     * by the port's lane index (roles[lane]) - sent once a stage */
    void      (*set_lane_roles)(EzsScene *, const uint8_t *roles, int32_t n);
    /* appended: this frame's measure lines on the field (none through the
     * ready count, as the original draws none) */
    void      (*set_measures)(EzsScene *, const EzsMeasure *lines, int32_t n);
    /* appended: each note's beam, for the notes of the last set_field in
     * their order (follow-up: the play import's note beams) */
    void      (*set_note_beams)(EzsScene *, const EzsNoteBeam *beams, int32_t n);
    /* appended (the way between screens): a game screen in a transition,
     * for a scene made the theme's [scene.transition] (a project with
     * screen_transitions) - the screen's name (g_screen), how much of the
     * scene's own picture (the gap) shows, 0..1 (below 0: no screen in a
     * transition, the scene draws as itself), and whether the screen is
     * going out (else coming in). The screen's picture is the slot
     * "screen" (set_image). The scene hears it as EZS_SIG_TRANSITION and
     * EZS_SIG_TRANSITION_OUT too, and the word {screen}. */
    void      (*set_transition)(EzsScene *, const char *screen, float gap, int32_t leaving);
    /* appended: THE THEME'S PACE for `screen` (owner, 2026-10-01: a
     * transition's timing follows the theme) - seconds it takes to go out,
     * to come in, and the gap's hold once it went out; 0 = the game's own
     * length. The port runs the screen's fades that long. */
    void      (*transition_timing)(EzsScene *, const char *screen, float *out_s,
                                   float *in_s, float *hold_s);
    /* appended: one of the THEME'S WORDS (owner, 2026-10-02: one file for
     * every scene of a theme, its words.ini, read by the port) - the game's
     * word, the theme's, and where it lands (`only`: a word's name, a
     * list's, a family ending in '*'; "" = everywhere). The scene's own
     * word map comes first and wins. */
    void      (*add_word_swap)(EzsScene *, const char *from, const char *to,
                               const char *only);
} EzsApi;

/* The game, as live channels (SCENE-RENDERER.md step 2). A scene hears a
 * value or a hit only if it declares a channel of that NAME and kind; the
 * names and these ids are one list, EZ2SKIN's crates/ez_game. Ids are
 * never renumbered or reused, only appended. */
enum {                              /* set_signal: values, 0..1 unless said */
    EZS_SIG_COMBO       = 0,        /* combo / the chart's notes */
    EZS_SIG_COMBO_COUNT = 1,        /* the combo itself */
    EZS_SIG_GAUGE       = 2,
    EZS_SIG_PROGRESS    = 3,        /* song start 0 .. last note 1 */
    EZS_SIG_RATE        = 4,        /* the score rate, 100 % = 1 */
    EZS_SIG_KEYS_HELD   = 5,        /* the share of keys down */
    EZS_SIG_GRADE       = 6,        /* 0 = F .. 10 = S4 (CV2: 0..6) */
    EZS_SIG_SCORE       = 7,        /* the score itself */
    EZS_SIG_MAX_COMBO   = 8,
    EZS_SIG_CLEARED     = 9,        /* 1 once the stage is cleared */
    EZS_SIG_SEATED      = 10,       /* 1 once the player is in (the title's START) */
    /* appended (SKIN-EDITOR-NEXT.md G4, G9) */
    EZS_SIG_TIMING      = 11,       /* the last judged press: 1 early (FAST), 0
                                       late or on time (SLOW) - a COOL's plate */
    EZS_SIG_TARGET_SWAY = 12,       /* the target bar's sway, design pixels
                                       (-2..2); the bombs' row moves with it */
    EZS_SIG_NOTE_STYLE  = 13,       /* the player's own note skin, 0..11 (G1:
                                       a skin's notes in each style) */
    EZS_SIG_LANE_1      = 16,       /* .. EZS_SIG_LANE_1 + 15: lane held, 0/1,
                                       numbered within the player's side (lanes
                                       11..16 appended: ClubMix's 13, SpaceMix's
                                       and 14RadioMix's 16) */
    EZS_SIG_LANES       = 16
};
enum {                              /* hit: moments */
    EZS_HIT_KOOL = 0, EZS_HIT_COOL = 1, EZS_HIT_GOOD = 2,
    EZS_HIT_MISS = 3, EZS_HIT_FAIL = 4,
    EZS_HIT_JUDGEMENT   = 5,        /* any of the five */
    EZS_HIT_KEY_PRESS   = 6,
    EZS_HIT_COMBO_BREAK = 7,
    EZS_HIT_COMBO_100   = 8,
    EZS_HIT_STAGE_CLEAR = 9,
    EZS_HIT_STAGE_FAIL  = 10,
    EZS_HIT_KINDS       = 11
};
/* PLAYER TWO: the same values and hits for the second field, at player
 * one's id plus these (EZS_SIG_P2 + EZS_SIG_COMBO is player two's combo;
 * its lanes are numbered within its own side). Progress, stage clear and
 * stage failed are the whole stage's and have no player-two twin. */
#define EZS_SIG_P2 32u
#define EZS_HIT_P2 16u
/* THE MENU SCREENS' STATE (step 4): the screen's, not a player's. */
enum {
    EZS_SIG_MENU_ITEM     = 64,     /* the selected entry, from 0 */
    EZS_SIG_MENU_COUNT    = 65,     /* how many entries */
    EZS_SIG_MENU_POSITION = 66,     /* the selection across the list, 0..1 */
    EZS_SIG_MENU_SCROLL   = 67,     /* the wheel's own position in entries */
    EZS_SIG_MENU_PAGE     = 68      /* the screen's page: a scene's timeline can follow it */
};
enum {
    EZS_HIT_MENU_MOVE   = 32,
    EZS_HIT_MENU_DECIDE = 33,
    EZS_HIT_MENU_BACK   = 34
};
/* EVERY SCREEN (SKIN-EDITOR-ROADMAP.md A2): what each shows the same way.
 * Credits and coins are data like the rest (P3). */
enum {
    EZS_SIG_CREDITS          = 69,  /* whole credits in the machine */
    EZS_SIG_COINS            = 70,  /* coins towards the next credit */
    EZS_SIG_COINS_PER_CREDIT = 71,  /* the operator's CreditCoins; 0 = free play */
    EZS_SIG_FREE_PLAY        = 72,  /* 1 in free play */
    EZS_SIG_CREDIT_ENOUGH    = 73,  /* 1 when a START would seat a player */
    EZS_SIG_CREDIT_SHOWN     = 74,  /* 1 on a screen the classic skin shows the credit plate on */
    EZS_SIG_PHASE_PROGRESS   = 75,  /* a clip screen: how far through its phase, 0..1
                                       (Menu page is the phase) */
    EZS_SIG_LEAVING          = 76,  /* 1 once the screen is on its way out
                                       (the title's START, a decide); 2 in a
                                       closing hold (the mode select's) */
    EZS_SIG_MENU_PAGES       = 77,  /* how many pages the screen has now */
    EZS_SIG_COUNTDOWN        = 78,  /* the screen's timer, whole seconds left */
    EZS_SIG_JOIN_OPEN        = 79,  /* 1 while the other side may still join */
    EZS_SIG_MODE             = 80,  /* the mode's number (ez2/mode.h: 0 = 5KeyMix) */
    EZS_SIG_VERSION          = 81,  /* the title's version plate as a number (1510 = 15.10) */
    /* the song select (SKIN-EDITOR-ROADMAP.md A2) */
    EZS_SIG_TIER             = 82,  /* the chart column: 0 NM, 1 HD, 2 SHD, 3 EX */
    EZS_SIG_CATEGORY         = 83,  /* the category bank shown, from 0 */
    EZS_SIG_OPTION_PAGE      = 84,  /* the option layer: 0 shut, 1 page one, 2 page two */
    EZS_SIG_STYLE            = 85,  /* the play-field style picked, from 0 */
    EZS_SIG_RANK_SHOWN       = 86,  /* 1 while the ranking panel is out */
    EZS_SIG_BPM              = 87,  /* the song's tempo (its highest) */
    EZS_SIG_BPM_LOW          = 88,  /* its lowest, 0 for a steady one */
    EZS_SIG_SONG_VERSION     = 89,  /* the game the song came in: 0 1ST TRAX .. 18 FINAL EX */
    EZS_SIG_STAGE            = 90,  /* the stage of the credit, from 1 */
    EZS_SIG_ROUNDS           = 91,  /* the credit's stages, 0 = no limit shown */
    EZS_SIG_NOTE_ORDER       = 92,  /* the order option: 0 off, 1 RANDOM .. 10 SP */
    EZS_SIG_NOTE_SKIN        = 93,  /* the note skin option, 0..11 */
    EZS_SIG_FADER            = 94,  /* 0 off, 1 FADE OUT, 2 FADE IN, 3 BLINK */
    EZS_SIG_PANEL            = 95,  /* 0 off, 1 REVERSE, 2 4D, 3 5D */
    EZS_SIG_BGA_OPTION       = 96,  /* the background option, 0..2 */
    EZS_SIG_AUTO             = 97,  /* the auto assist, 0..3 */
    EZS_SIG_LEVEL            = 98,  /* the chart's level */
    /* the result */
    EZS_SIG_WINNER           = 99,  /* two players: 1 player one, 2 player two, 0 a draw */
    EZS_SIG_BANNER           = 100, /* 1 once the two-player banner is up */
    EZS_SIG_BONUS_GRADE      = 101, /* CV2Mix's bonus step, 0..3 */
    EZS_SIG_BONUS            = 102, /* the bonus added to the score */
    EZS_SIG_PLACE            = 103, /* the place the score took in the table, 1..5; 0 none */
    /* the ranking and the name entry */
    EZS_SIG_RANK_PLACE       = 104, /* the session's place in the table, 1..99; 0 none */
    EZS_SIG_RANK_SCROLL      = 105, /* the table's scroll, in rows (fractional) */
    EZS_SIG_NAME_CURSOR      = 106, /* the name entry's letter, 0..8 */
    EZS_SIG_NAME_WHEEL       = 107, /* the letter wheel's pick: 0..25 A-Z, 26..35 0-9, ... 48 END, 49 DEL */
    EZS_SIG_NAME_WHEEL_POS   = 108, /* its eased position, in letters (fractional) */
    /* the play screen (A4) */
    EZS_SIG_READY            = 109, /* 1 through the ready count */
    EZS_SIG_STAGE_STATE      = 110, /* 0 playing, 1 cleared, 2 failed */
    EZS_SIG_SPEED            = 111, /* the scroll speed, % (100 = 1x) */
    /* the way between screens (set_transition) */
    EZS_SIG_TRANSITION       = 112, /* how much of the gap shows, 0..1 */
    EZS_SIG_TRANSITION_OUT   = 113, /* 1 while a screen goes out, 0 while one comes in */
    /* set by the library itself from EZS_HIT_MENU_MOVE, never sent */
    EZS_SIG_MENU_SPINNING    = 114, /* 1 while the menu moves fast (a spin, a held key) */
    /* the play screen's effector panel (the settings pop-up) */
    EZS_SIG_EFFECTOR         = 115, /* how far the panel is up, 0..1 (in, held, out; the stage's start, an action, START held) */
    EZS_SIG_EFFECTOR_HELD    = 116, /* 1 while START holds it (the speed section armed: START + turntable) */
    EZS_SIG_BASS_BOOST       = 117, /* the effector's bass boost, 0/1 (FX1) */
    EZS_SIG_TREBLE_BOOST     = 118, /* its treble boost, 0/1 (FX2) */
    /* the song select */
    EZS_SIG_OPTION_PAGES     = 119  /* how many pages the option layer has (RubyMix 1) */
};
/* A PLAYER'S RESULT, the second block of player values: player one at
 * these ids, player two at id + EZS_SIG_P2 (the rule of the first). */
enum {
    EZS_SIG_KOOLS        = 128,     /* KOOL count */
    EZS_SIG_COOLS        = 129,
    EZS_SIG_GOODS        = 130,
    EZS_SIG_MISSES       = 131,
    EZS_SIG_FAILS        = 132,
    EZS_SIG_NOTES        = 133,     /* the chart's notes */
    EZS_SIG_FULL_COMBO   = 134      /* 1 for an all-combo */
};
/* A PLAYER'S PRESS BEAMS, the third block of player values (player two at
 * id + EZS_SIG_P2): each lane's beam, 0..1 of its MaxHeight, lanes in their
 * order across the field from the left - the .pvi's own grow and shrink
 * (scene/skin.c), so a skin's beam rises and falls as the classic one. */
enum {
    EZS_SIG_BEAM_1       = 192      /* .. EZS_SIG_BEAM_1 + 15 (lanes 11..16
                                       appended, as the lanes' above) */
};
/* THE CONTROL DECK - the cabinet's controls, on every screen: whether each
 * is held, and what it does on this screen now (an EZS_ACT_* - a skin's
 * panel lights a button while it is down and labels it by its action).
 * Player one's side here, player two's at id + EZS_SIG_P2; the effector
 * row is shared. */
enum {
    EZS_SIG_DECK_KEY_1          = 256, /* a key held, 0/1 */
    EZS_SIG_DECK_KEY_2          = 257,
    EZS_SIG_DECK_KEY_3          = 258,
    EZS_SIG_DECK_KEY_4          = 259,
    EZS_SIG_DECK_KEY_5          = 260,
    EZS_SIG_DECK_KEY_6          = 261,
    EZS_SIG_DECK_KEY_7          = 262,
    EZS_SIG_DECK_TURNTABLE      = 263, /* its spin now: 1 up, -1 down, 0 still */
    EZS_SIG_DECK_TURN           = 264, /* its position in turns (a disc's rotation) */
    EZS_SIG_DECK_PEDAL          = 265,
    EZS_SIG_DECK_START          = 266,
    EZS_SIG_DECK_KEY_1_DOES     = 272, /* what it does here: EZS_ACT_* */
    EZS_SIG_DECK_KEY_2_DOES     = 273,
    EZS_SIG_DECK_KEY_3_DOES     = 274,
    EZS_SIG_DECK_KEY_4_DOES     = 275,
    EZS_SIG_DECK_KEY_5_DOES     = 276,
    EZS_SIG_DECK_KEY_6_DOES     = 277,
    EZS_SIG_DECK_KEY_7_DOES     = 278,
    EZS_SIG_DECK_TURNTABLE_DOES = 279,
    EZS_SIG_DECK_PEDAL_DOES     = 280,
    EZS_SIG_DECK_START_DOES     = 281,
    EZS_SIG_DECK_FX_1           = 320, /* the effector row (shared) */
    EZS_SIG_DECK_FX_2           = 321,
    EZS_SIG_DECK_FX_3           = 322,
    EZS_SIG_DECK_FX_4           = 323,
    EZS_SIG_DECK_FX_1_DOES      = 324,
    EZS_SIG_DECK_FX_2_DOES      = 325,
    EZS_SIG_DECK_FX_3_DOES      = 326,
    EZS_SIG_DECK_FX_4_DOES      = 327
};
/* What a control does (the EZS_SIG_DECK_*_DOES values): one list for every
 * screen, only appended. A skin labels them in its own words; the port's
 * English ones come as {deck.key1} ... (tools/ez2play/deck.c). */
enum {
    EZS_ACT_NONE       = 0,         /* nothing on this screen now */
    EZS_ACT_DECIDE     = 1,         /* choose / confirm */
    EZS_ACT_BACK       = 2,         /* cancel, close, go back */
    EZS_ACT_MOVE       = 3,         /* move the selection (both ways) */
    EZS_ACT_PREV       = 4,         /* move it one way */
    EZS_ACT_NEXT       = 5,         /* ... the other */
    EZS_ACT_PAGE       = 6,         /* change page / tab */
    EZS_ACT_OPTIONS    = 7,         /* open or close the options */
    EZS_ACT_TIER       = 8,         /* change the difficulty */
    EZS_ACT_SPEED_DOWN = 9,
    EZS_ACT_SPEED_UP   = 10,
    EZS_ACT_CATEGORY   = 11,        /* change the category */
    EZS_ACT_START      = 12,        /* start the game (with a credit) */
    EZS_ACT_SKIP       = 13,        /* skip the screen */
    EZS_ACT_JOIN       = 14,        /* the other side joins */
    EZS_ACT_LETTER     = 15,        /* type a letter */
    EZS_ACT_DELETE     = 16,        /* rub a letter out */
    EZS_ACT_PLAY       = 17,        /* play the notes */
    EZS_ACT_EFFECT     = 18,        /* a play effect (the effector) */
    EZS_ACT_CHANGE     = 19,        /* step the option under the cursor */
    EZS_ACT_RANKING    = 20,        /* show the ranking */
    EZS_ACT_STYLE      = 21,        /* change the play style */
    EZS_ACT_COUNT      = 22
};
enum {
    EZS_HIT_COIN        = 35,       /* a coin landed */
    EZS_HIT_SECRET      = 36,       /* a hidden code was entered */
    EZS_HIT_TIER_MOVE   = 37,       /* the chart column moved */
    EZS_HIT_TIER_REFUSED = 38,      /* ... or would not */
    EZS_HIT_OPTION_STEP = 39,       /* an option stepped */
    EZS_HIT_OPTION_TAB  = 40,       /* the option layer opened, paged or shut */
    EZS_HIT_STYLE_CHANGE = 41,      /* the style changed */
    EZS_HIT_RANK_STING  = 42,       /* the result's grade sting (tick 155) */
    EZS_HIT_BONUS_PAID  = 43,       /* CV2Mix's bonus went into the score */
    EZS_HIT_RANK_ROW    = 44,       /* the ranking crossed a row */
    EZS_HIT_NAME_TYPE   = 45,       /* a letter typed, deleted or rubbed out */
    EZS_HIT_NAME_CONFIRM = 46,      /* the name was confirmed */
    EZS_HIT_TICK        = 47        /* the countdown ticked in its last seconds */
};
/* A judged press's timing, per player (player two at id + EZS_HIT_P2):
 * the .pvi's FAST / SLOW plates. */
enum {
    EZS_HIT_FAST        = 48,       /* a press judged early */
    EZS_HIT_SLOW        = 49        /* a press judged late (or on time) */
};

/* Words from the game (set_text): `{title}` etc. in a scene's text. */
enum {
    EZS_TEXT_TITLE = 0, EZS_TEXT_ARTIST = 1, EZS_TEXT_GENRE = 2,
    EZS_TEXT_LEVEL = 3, EZS_TEXT_MODE = 4, EZS_TEXT_TIER = 5,
    EZS_TEXT_PLAYER = 6, EZS_TEXT_GRADE = 7,
    EZS_TEXT_P2_PLAYER = 8, EZS_TEXT_P2_GRADE = 9
};

typedef const EzsApi *(*EzsApiFn)(void);
#define EZS_API_SYMBOL "ez2embed_api"

#endif

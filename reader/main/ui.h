/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
#pragma once
/* The reader's screens. One task calls all of this; what the player asks for goes
 * out through `UiHost`, whose functions must return at once. Portable, as gfx. */
#include <cstdint>

struct UiOption { const char *label, *value; bool lo, hi, page; };   /* page: the lane cover's, which has one of its own */

struct UiCover { int on, skin, at; };                    /* shown, its design, percent of the lanes */

/* What a player's best songs are worth in a mode, as the game works it out; points in tenths. */
struct UiRank { char mode[16]; int pts, tier, pct, next, plus, rows, hot; };     /* tier 0..10; the way to the next in percent and points; what the last song brought; its songs, and how many of them are HOT */
struct UiRankRow { char song[32]; int hot, diff, level, ach, pts; };        /* ach 0..10000 */
#define RANK_ROWS 50                                     /* the HOT songs first */

struct UiHost {
    void (*decline)(void);                               /* an unknown card is left unnamed */
    void (*create)(const char *name, const char *pin);
    void (*pin)(const char *pin);
    void (*cancel)(void);
    void (*step)(int row, int delta);
    void (*options_done)(void);
    void (*sign_out)(void);
    void (*speed)(int step);                             /* in a song: percents, or +-1 for a rung */
    void (*side)(int side);                              /* whose reader this is, 1 or 2 */
    void (*rank)(int at);                                /* the rank page wants its songs, from this one on */
    void (*cover)(const UiCover *two, int through);      /* the lane cover and the lift, all of both, and the combo's percent, as below; 15 times a second at most */
};

void ui_init(const UiHost &host);
void ui_trouble(const char *s);                          /* the touch panel's, "" = none: on the pages a finger is wanted on */
void ui_touch(bool down, int x, int y);                  /* as it is now, once a picture at most */
void ui_frame(void);                                     /* a 60th of a second on, and the list */

void ui_status(const char *text, bool live);
void ui_card(const char *uid, const char *kind, const char *name);   /* name "": unknown */
void ui_pin_bad(const char *text);
void ui_pin_locked(void);                                /* too many tries: back to waiting */
void ui_session(const char *name, int plays, const char *last);
void ui_last(const char *last);
void ui_options(const UiOption *o, int n);               /* strings must stay */
void ui_signed_out(void);
void ui_side(int side);
/* The game's speed while a song plays. `song` as one begins: it brings the page
 * up; null: the dial has moved; pct 0: the song is over. */
void ui_speed(int pct, const char *song, bool rungs);
/* The lane cover and the lift as the game has them. The game keeps them, this only shows and sets them. */
void ui_cover(const UiCover *two, int through);          /* through: how far the combo is seen through, 0..100 = not there */
void ui_rank(const UiRank &r);
void ui_rank_row(int at, const UiRankRow &r);
void ui_green(int number);                               /* in a song: the green number, the covers in it */
int  ui_page(void);                                       /* for the simulator: 7 = the speed, 8 = the lane cover, 9 = the rank */

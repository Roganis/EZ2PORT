/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
#pragma once
/* The reader's screens. One task calls all of this; what the player asks for goes
 * out through `UiHost`, whose functions must return at once. Portable, as gfx. */
#include <cstdint>

struct UiOption { const char *label, *value; bool lo, hi, page; };   /* page: the lane cover's, which has one of its own */

struct UiCover { int on, skin, at; };                    /* shown, its design, percent of the lanes */

/* What a player's best songs are worth in a mode, as the game works it out; points in tenths. */
struct UiRank { char mode[16]; int pts, tier, pct, next, plus, rows, hot; };     /* tier 0..10; the way to the next in percent and points; what the last song brought; its songs, and how many of them are CLASSIC ("hot" on the wire, as they were first called) */
struct UiRankRow { char song[32]; int hot, diff, level, ach, pts; };        /* ach 0..10000 */
#define RANK_ROWS 50                                     /* the CLASSIC songs first */

/* The search page: two ranges and three rows that are stepped. What they are and what
 * they say is the game's; a range's two ends are places from 0 to `max`. */
struct UiSearchRow { char label[12], text[36]; int lo, hi, max; };
#define SEARCH_ROWS   5
#define SEARCH_RANGES 2                                  /* the first ones */
enum { SEARCH_SHOW = SEARCH_ROWS, SEARCH_CLEAR, SEARCH_ASK };

enum { CODE_LOGIN, CODE_NEW, CODE_SETUP, CODE_FIRST };  /* digits to sign in with; a player with no card; a phone code, please; its first digits */
enum { CARDS_ADD, CARDS_STOP, CARDS_DROP };            /* the next card tapped is the player's too; not after all; give up those added */

struct UiHost {
    void (*decline)(void);                               /* an unknown card is left unnamed */
    void (*create)(const char *name, const char *pin);
    void (*pin)(const char *pin);
    void (*cancel)(void);
    void (*step)(int row, int delta);
    void (*options_done)(void);
    void (*sign_out)(void);
    void (*side)(int side);                              /* whose reader this is, 1 or 2 */
    void (*rank)(int at);                                /* the rank page wants its songs, from this one on */
    void (*cover)(const UiCover *two, int combo, int judge);      /* the lane cover and the lift, all of both, and the two percents, as below; 15 times a second at most */
    void (*search)(int what, int a, int b);              /* a range: its two ends; a row: -1 or 1 in `a`; or SEARCH_* */
    void (*cards)(int what);                             /* CARDS_* */
    void (*code)(int what, const char *digits);          /* CODE_* */
    void (*rivals)(int at);                              /* the rivals' page wants its players, from this one on */
    void (*rival)(const char *who, bool on);             /* chosen, or no more */
};

void ui_init(const UiHost &host);
void ui_trouble(const char *s);                          /* the touch panel's, "" = none: on the pages a finger is wanted on */
void ui_touch(bool down, int x, int y);                  /* as it is now, once a picture at most */
void ui_frame(void);                                     /* a 60th of a second on, and the list */

void ui_status(const char *text, bool live);
void ui_card(const char *uid, const char *kind, const char *name);   /* name "": unknown */
void ui_known(const char *name);                         /* the card a page is up for has a profile after all, or another name */
void ui_pin_bad(const char *text);
void ui_pin_locked(void);                                /* too many tries: back to waiting */
void ui_session(const char *name, int plays, const char *last);
void ui_last(const char *last);
void ui_options(const UiOption *o, int n);               /* strings must stay */
void ui_signed_out(void);
void ui_side(int side);
/* A song, by name as it begins, which brings its page; and its end. */
void ui_song(bool on, const char *song);
/* The lane cover and the lift as the game has them. The game keeps them, this only shows and sets them. */
void ui_cover(const UiCover *two, int combo, int judge);     /* how far the combo and the judgement are seen through, 0..100 = not there */
void ui_rank(const UiRank &r);
void ui_rank_row(int at, const UiRankRow &r);
void ui_search(int found, bool any);                     /* songs, -1 = no mode is chosen; something is asked for */
void ui_search_row(int at, const UiSearchRow &r);
/* The cards page: how many were added (-1 = as before), a word on it or nullptr, and
 * whether the next card tapped is still waited for. The page is there once the game said. */
void ui_cards(int added, const char *text, bool waiting);
/* The rivals this player has, and the players there are (-1 = not counted yet); one of those. */
void ui_rivals(int mine, int all);
void ui_rival_row(int at, const char *who, const char *name, bool is);
/* The phone code: the game has them; the player has one (1), or no card at all (2); the
 * picture for the authenticator app; what was wrong; it is set up. */
void ui_code_on(void);
void ui_code_has(int code);
void ui_code_picture(const char *uri);
void ui_code_say(const char *text);
void ui_code_done(const char *text);
void ui_green(int number);                               /* in a song: the green number, the covers in it */
int  ui_page(void);                                       /* for the simulator: 7 = a song's, 8 = the lane cover, 9 = the rank, 10 = the search */

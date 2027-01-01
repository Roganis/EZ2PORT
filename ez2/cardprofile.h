/* WHAT A CARD KEEPS - one player's own settings, between their credits.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The cabinet forgets a player's options at every credit; a card carries them.
 * The reader (an ESP32 with a PN532 and a screen, at the end of a serial line)
 * says who signed in, and holds the options the original has. The port's own
 * file, `cards/<hash>.ini` in its settings folder, holds those too and what the
 * reader has no room for: the note speed, EZ2CATCH's pair, the two boosts, the
 * last song, the lane cover and the lift.
 *
 * WHO WINS where both know an option: the reader. It hears of every change made
 * in the game (ez2_card_msg_options), so what it says at the sign-in is that,
 * or something newer picked on its screen.
 *
 * A PLAYER IS KNOWN TO EVERY READER. A reader has its players in itself: the
 * name, the PIN (a hash of it) and the options. The card's file has them as well
 * (`ez2_card_reader`), and each card tapped, known there or not, is answered with
 * them (`player`), so that whoever made their profile on one reader has it on the
 * other, and on a new one. `plays` counts the sign-ins and is the age of what a
 * reader knows: more of them than in the file is news, as many or fewer is not.
 * A reader is asked once for all it has (`players`), for those from before this.
 * Since version 8 of the reader's program; an older one goes on by itself.
 *
 * SEVERAL CARDS, ONE PLAYER. Signed in, a player can add another card, or the phone,
 * on the reader (`link`). It opens the player of the card the profile was made with,
 * whose number goes on being the player's: the PIN, the file and the scores hang on it.
 * The player's file lists the added ones (`also`), and each has a small file of its own,
 * `cards/<hash>.card`, with that number in it; one the player does not list is void.
 * Since version 9 of the reader's program.
 *
 * A PHONE CODE (totp.h) is a login with no card at all: six digits typed on the
 * reader, which say who it is as well. The secret is the player's, in their file, and
 * is set up signed in, by a picture (`totp`) that an authenticator app reads. A
 * player who never had a card has a number made up by the reader, E3 and chance.
 *
 * NOT KEPT FROM PLAY: the note order and the auto assist, which change what a
 * score is worth and are easily forgotten on. Picked on the reader's own screen
 * they are applied; the game never writes them there. */
#ifndef EZ2_CARDPROFILE_H
#define EZ2_CARDPROFILE_H

#include <stddef.h>

#include "lanecover.h"
#include "mode.h"
#include "ranking.h"
#include "skill.h"
#include "songdb.h"
#include "songsearch.h"
#include "totp.h"

#ifdef __cplusplus
extern "C" {
#endif

#define EZ2_CARD_SONG 64            /* a song table key, and its end */
#define EZ2_CARD_RECENT 30          /* songs of a mode, the last one first */
#define EZ2_CARD_CAT_OWN 999        /* last_cat: the player's own tab, whichever side they are on */

/* The fourteen option words, by the enum below. */
#define EZ2_CARD_OPTWORDS 14
#define EZ2_CARD_ALSO 4             /* cards a player can add to their own */
#define EZ2_CARD_RIVALS 3           /* players whose scores are shown beside one's own */
#define EZ2_CARD_ID 16              /* what names a player's files, in hex: ez2_card_leaf without its .ini */
#define EZ2_CARD_UID 20             /* the longest number, in hex */
#define EZ2_CARD_PIN 32             /* the hash, in hex */

typedef struct ez2_card_reader {
    int  plays;                     /* sign-ins; -1 = no reader has told of this card yet */
    char name[24];                  /* as it was typed there: longer than the game's */
    char pin[EZ2_CARD_PIN + 1];     /* "" = a card with none */
    int  opts[EZ2_CARD_OPTWORDS];   /* with the ones the game has no use for */
} ez2_card_reader;

typedef struct ez2_card {
    char name[EZ2_RANK_NAME + 1];   /* the name entry's; "" = none yet */
    int  note_speed;                /* how fast the notes go, the effector panel's green number (tempo x
                                     * percent), every mode but the two below; 0 = a card from before it */
    int  note_speed_catch;          /* EZ2CATCH's */
    int  speed;                     /* the percent it last was, for a card without it; 0 = the mode's own */
    int  speed_catch;               /* EZ2CATCH's; 0 = its own */
    int  speed_cv2;                 /* CV2Mix's dial, 0..20; -1 = its own */
    int  note_skin;                 /* 0..11 */
    int  note_cv2;                  /* 0..1 */
    int  fader;                     /* 0..3 */
    int  panel;                     /* 0..3: off, reverse, 4D, 5D */
    int  bga;                       /* 0..2: on, black, off */
    int  judge;                     /* JUDGEMENT CHANGE */
    int  catcher, catch_skin;       /* 0..6, 0..9 */
    int  style[EZ2_MODE_COUNT];     /* the panel skin, 0 = the first */
    int  bass, treble;              /* the effector's two boosts, as the last song ended */
    char last[EZ2_MODE_COUNT][EZ2_CARD_SONG];   /* the song played last, "" = none */
    int  last_cat[EZ2_MODE_COUNT];  /* and the category it was picked in */
    char recent[EZ2_MODE_COUNT][EZ2_CARD_RECENT][EZ2_SONGDB_KEY + 1];      /* "" after the last */
    ez2_covers covers;              /* the lane cover and the lift, set on the reader alone */
    ez2_search search;              /* the reader's search page, as it was left */
    int  from_phone;                /* set there since the last sign-in: what a reader says of its options is older */
    int  search_on;                 /* its songs are in the player's tab: what they played last is, else */
    int  stages;                    /* played, for the record */
    ez2_card_reader reader;         /* what a reader has to know of its player */
    char also[EZ2_CARD_ALSO][EZ2_CARD_UID + 1];     /* the cards added, "" after the last */
    char rival[EZ2_CARD_RIVALS][EZ2_CARD_ID + 1];   /* "" after the last */
    char code_uid[EZ2_CARD_UID + 1];            /* the player's own number, as the phone code alone does not say it; "" = no code */
    char code_secret[EZ2_TOTP_SECRET + 1];
    int  code_skew;                 /* how far this PC's clock is off, in the code's steps */
} ez2_card;

void ez2_card_defaults(ez2_card *c);
/* A card's number as `also` has it: hex, in capitals. 0 = not one. */
int  ez2_card_uid(const char *from, char out[EZ2_CARD_UID + 1]);
/* Which of `also` it is, -1 = none. */
int  ez2_card_also(const ez2_card *c, const char *uid);
/* A song was played: it is the first of the mode's `recent`. */
void ez2_card_played(ez2_card *c, ez2_mode m, const char *key);

/* WHAT A PLAYER CAN SET FROM THEIR PHONE, by the names of the card's file, `PanelSkin.<mode>`
 * among them (there 0 is the first skin). The `i`th one's name and where it stands, 0 past
 * the last; a value below `lo` is one that was never set. Not in it: the note order and the
 * auto assist, as above, and what only the game counts. */
const char *ez2_card_setting(const ez2_card *c, int i, int *v, int *lo, int *hi);
/* 0 = no such setting, or out of its range. */
int  ez2_card_set(ez2_card *c, const char *key, int v);

/* The file name for a card's number: not the number itself, so that a settings
 * folder does not list the cards. (Not a secret: a four-byte number can be
 * tried until it fits.) Case and separators do not matter. 0 when `uid` holds
 * nothing usable. */
int  ez2_card_leaf(const char *uid, char *out, size_t n);

/* Reads `path` over the defaults; a value out of range is left out. 1 when the
 * file was there. */
int  ez2_card_load(const char *path, ez2_card *c);
/* The whole file, written aside and renamed (savefile.h). 1 = saved. */
int  ez2_card_save(const char *path, const ez2_card *c);

/* ---- the reader's option block -------------------------------------------
 * Fourteen of the original's option words, by its own names and numbers. The
 * ones the port does not use are kept as they came, to be sent back so. */
enum {
    EZ2_CARDOPT_ORDER, EZ2_CARDOPT_NOTE_SKIN, EZ2_CARDOPT_FADER, EZ2_CARDOPT_BGA,
    EZ2_CARDOPT_PANEL, EZ2_CARDOPT_AUTO, EZ2_CARDOPT_SWITCH, EZ2_CARDOPT_DIMENSION,
    EZ2_CARDOPT_AUTOPLAY, EZ2_CARDOPT_JUDGE, EZ2_CARDOPT_CATCH_JUDGE,
    EZ2_CARDOPT_SCRATCH_L, EZ2_CARDOPT_SCRATCH_R, EZ2_CARDOPT_PEDAL,
    EZ2_CARDOPT_COUNT
};

typedef struct ez2_card_opts {
    int have;                       /* the message had a block */
    int v[EZ2_CARDOPT_COUNT];
} ez2_card_opts;

typedef char ez2_card_optwords_check[EZ2_CARD_OPTWORDS == EZ2_CARDOPT_COUNT ? 1 : -1];

void ez2_card_take(ez2_card *c, const ez2_card_opts *o);    /* the reader's into the card's */
void ez2_card_give(const ez2_card *c, ez2_card_opts *o);    /* and back; the rest untouched */

/* The panel skins, one a mode, which a reader can show and choose. An older one
 * says nothing of them, and so does one that has never had this card's: then
 * the port's stand, and are sent to it. EZ2CATCH and CV2Mix are not among them. */
typedef struct ez2_card_skins {
    int have;
    int v[EZ2_MODE_COUNT];          /* 0 = the first; -1 = not said */
} ez2_card_skins;

void ez2_card_take_skins(ez2_card *c, const ez2_card_skins *s);

/* ---- the two sides' lines ------------------------------------------------- */
enum { EZ2_CARD_NONE = 0, EZ2_CARD_SIGNIN, EZ2_CARD_OPTIONS, EZ2_CARD_SIGNOUT,
       EZ2_CARD_HELLO,              /* which side the reader is on; no card */
       EZ2_CARD_SPEED,              /* a speed key of a reader before version 6, in a song; no card */
       EZ2_CARD_COVER,              /* its lane cover page; no card */
       EZ2_CARD_RANK,               /* its rank page wants songs, from `at` on */
       EZ2_CARD_SEARCH,             /* its search page; no card */
       EZ2_CARD_UPDATE,             /* the reader's own program is being replaced */
       EZ2_CARD_PLAYER,             /* one of the players it has, when asked for them */
       EZ2_CARD_LINK,               /* the player adds `card`, or with none of it gives up those added */
       EZ2_CARD_RIVALLIST,          /* the players there are, from `at` on */
       EZ2_CARD_RIVAL,              /* `card`, an EZ2_CARD_ID, is one of this player's rivals (`show`), or no more */
       EZ2_CARD_TOTP,               /* the player sets up a phone code, or types the first one */
       EZ2_CARD_CODE,               /* nobody yet: the `code` of whoever wants to sign in */
       EZ2_CARD_TAP };              /* any card at all, before anybody signs in */

typedef struct ez2_card_event {
    int  what;                      /* EZ2_CARD_* */
    char uid[64];
    char name[32];                  /* as the reader has it */
    char card[EZ2_CARD_UID + 1];    /* LINK */
    char code[7];                   /* CODE, TOTP: "" there = a new secret is wanted */
    int  plays;                     /* SIGNIN, PLAYER, TAP: -1 = not said */
    int  has_pin;                   /* SIGNIN, PLAYER: `pin` was in it: a reader that shares its players */
    char pin[EZ2_CARD_PIN + 1];
    ez2_card_opts opts;
    ez2_card_skins skins;
    int  side;                      /* HELLO: 1 or 2 */
    ez2_covers covers;              /* COVER: both, as they are now */
    int  step;                      /* SPEED: percent to add, 1, 10 or 25, or less */
    int  combo;                     /* COVER: its `combo` was in it: an older reader has none */
    int  judge;                     /* ...and its `judge` */
    int  at;                        /* RANK: the first row wanted. SEARCH: the row changed, -1 = none: */
    int  lo, hi;                    /* SEARCH: a range's, as it is now, */
    int  turn;                      /* or how a row that is stepped is, -1 or 1; 0 = `lo` and `hi` */
    int  show, clear;               /* SEARCH: the songs into the song list; everything back to ANY */
    int  pct;                       /* UPDATE: how far; 100 = done, -1 = it did not work */
} ez2_card_event;

/* One line of a reader program's output: `{"ev":"signin","uid":..,"name":..,
 * "opts":{..}}` and its sisters, `{"ev":"hello","side":2}` and
 * `{"ev":"speed","step":-25}`, `{"ev":"cover","on":1,"skin":2,"at":30,
 * "lon":1,"lskin":0,"lat":20,"combo":40,"judge":0}`, the three from `lon` the lift's,
 * `{"ev":"search","at":0,"lo":11,"hi":14}`, `{"ev":"search","at":2,"step":1}`,
 * `{"ev":"link","uid":..,"card":..}`, `{"ev":"link","uid":..,"drop":1}`,
 * `{"ev":"totp","uid":..,"new":1}`, `{"ev":"totp","uid":..,"code":"123456"}`, `{"ev":"code","code":"123456"}`,
 * `{"ev":"rivals","uid":..,"at":0}`, `{"ev":"rival","uid":..,"who":..,"on":1}`,
 * `{"ev":"search","show":1}`, `{"ev":"search","clear":1}`, and ez2reader's own
 * `{"ev":"update","pct":40}`. 0 for anything else. */
int  ez2_card_event_parse(const char *line, ez2_card_event *e);

/* A name as the game's name entry could have typed it: its fifty characters,
 * eight of them at most, no blanks at the end. */
void ez2_card_name(const char *from, char out[EZ2_RANK_NAME + 1]);

/* A reader's player into the card's file: 1 = something in it is new. `known`: the
 * file was there. Its options stand then, being those of the last credit. */
int  ez2_card_learn(ez2_card *c, const ez2_card_event *e, int known);

/* Lines for the reader, newline and all; 0 when one does not fit. The reader
 * drops a line past 255 characters with its five of prefix, and takes an option
 * left out for off, so only what is set is sent. */
#define EZ2_CARD_LINE 250
size_t ez2_card_msg_options(char *out, size_t n, const ez2_card_opts *o);
size_t ez2_card_msg_skins(char *out, size_t n, const ez2_card *c);
size_t ez2_card_msg_text(char *out, size_t n, const char *cmd, const char *text);
size_t ez2_card_msg_result(char *out, size_t n, const char *song, long score,
                           int grade, int place);
size_t ez2_card_msg_signout(char *out, size_t n);
/* Whose reader it is, 1 or 2: it keeps it, and says `hello` with it. */
size_t ez2_card_msg_side(char *out, size_t n, int side);
/* All of a player, for a reader of version 8 on, which takes a line this long. `c` 0,
 * or with nothing of a reader's in it: nobody has made a profile with this card. */
#define EZ2_CARD_LONG 660
/* `card`: the one that was tapped, where it is one the player added; else 0. A reader
 * before version 9 passes over that one. */
size_t ez2_card_msg_player(char *out, size_t n, const char *uid, const char *card, const ez2_card *c);
/* How many cards the player added, and what came of the last change; `text` 0 at a sign-in.
 * `code`: 1 = a phone code too, 2 = and no other way in, so that it cannot go. */
size_t ez2_card_msg_link(char *out, size_t n, int added, int code, const char *text);
/* The rivals: how many this player has, and of how many players to choose from, -1 = not
 * counted yet; and one of those, whose number a reader is not told. */
size_t ez2_card_msg_rivals(char *out, size_t n, int mine, int all);
size_t ez2_card_msg_rival_row(char *out, size_t n, int at, const char *id, const char *name, int on);
/* The phone code. `key`: "on" = this game has it; "uri" = the picture to show; "text" = what
 * was wrong; "done" = it is set up; "enter" = the code was right, and this one is in:
 * their `player` went before. */
size_t ez2_card_msg_totp(char *out, size_t n, const char *key, const char *value);
/* What an authenticator app reads. At most 102 characters: what the reader's picture holds is 106. */
size_t ez2_card_totp_uri(char *out, size_t n, const char *name, const char *secret);
/* Asks for every player it has. */
size_t ez2_card_msg_players(char *out, size_t n);
/* Asks for that `hello`. */
size_t ez2_card_msg_hello(char *out, size_t n);
/* The dial in the song being played, for the reader's speed page: with `song` as
 * it begins, 0 percent when it is over. `rungs`: CV2Mix's, which has one step. */
size_t ez2_card_msg_speed(char *out, size_t n, const char *song, int pct, int rungs);
/* The lane cover and the lift its player has, for the reader's page: at a sign-in and as a
 * song begins. An older reader passes over it. */
size_t ez2_card_msg_cover(char *out, size_t n, const ez2_covers *c);
/* The green number as it is now, the cover in it; 0 = no song. */
size_t ez2_card_msg_green(char *out, size_t n, int number);
/* The rank (skill.h) in one mode, the points in tenths: its colour 0..10, how far to the
 * next in percent and in points, `plus` = what the last song brought, `rows` = the
 * songs in it, `hot` (as it was first called) of them the CLASSIC ones, which the reader then asks for. An older reader passes over both. */
size_t ez2_card_msg_rank(char *out, size_t n, ez2_mode m, int pts, int max, int plus, int rows, int classic);
/* `title`: what the reader can write of it, ASCII. */
size_t ez2_card_msg_rank_row(char *out, size_t n, int at, const ez2_skill_row *r, const char *title);
/* The search page (songsearch.h): how many songs it finds, -1 = no mode is chosen yet,
 * and whether it asks for anything; and a row of it. A reader before version 7
 * passes over both. */
size_t ez2_card_msg_search(char *out, size_t n, int found, int any);
size_t ez2_card_msg_search_row(char *out, size_t n, const ez2_search *s, int row);

#ifdef __cplusplus
}
#endif

#endif

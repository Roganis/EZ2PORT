/* WHAT THE PHONE APP CAN ASK - the scores, the players and the song being played.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * THE PORT'S OWN (the owner, 2027-01-01). A phone on the cabinet's network shows what the
 * game knows. tools/ez2phones.c is the network; here are the answers, out of the game's
 * files and the settings folder's, and out of what the game says on the pipe.
 *
 * TWO REQUESTS DO SOMETHING: one changes a player's own settings (ez2_card_setting), the
 * other signs them in. Both have to be theirs, and are signed with what only the phone and the game know, the card's file name
 * (the hash of its number), over a number that the game made for it and takes once: who
 * listens on the network can neither make one nor send it again. Nothing is written here:
 * the game is told (ez2_phoneapi_tell), does it when it has a moment, and says so.
 *
 * SIGNING IN wants somebody at the cabinet as well: the game asks for START on that side.
 * A phone that the game does not know sends its card's file name along, hidden from the
 * network (dhkey.h). One without the app has no card: it scans a code on the game's screen
 * (`door`), which is one, made for it there and shown to nobody else, and needs no START.
 *
 * WHAT NEVER LEAVES: a card's number, a PIN, a phone code's secret - nor the name of a
 * player's file, which is a hash of the card's number, and a card with a four-byte number
 * is found from it by trying them all. A player is `id` here: that name hashed again with
 * a secret of this machine (phones.key).
 *
 * WHO THE PHONE IS: the app is a card, and knows its number. It asks with a hash of it
 * (ez2_phoneapi_who) and not with the number, which anybody on the network could then use.
 *
 *   /api/hello                    what this is, and the modes that have a song list
 *   /api/live?since=N             the song being played, and the last ones played
 *   /api/songs?mode=M             the mode's songs: key, title, artist, levels
 *   /api/song?mode=M&key=K        its scores: the machine's five and each player's best
 *   /api/players                  the players, and their rank in each mode
 *   /api/player?id=P&mode=M       one: the songs the rank is made of, every play, rivals
 *   /api/me?who=H                 which player has the card of that hash, and a `stamp` that is
 *                                 another when /api/keep has something new; `door`, when H is
 *                                 the code on the game's screen; `seat`, where the player is
 *                                 signed in or what came of trying
 *   /api/door                     a `nonce`, and `pub` for a new phone
 *   /api/play?who=H&nonce=N&side=1[&name=..][&code=..][&pub=..&box=..]&sig=S    sign in there
 *   /api/keep?id=P                all the scores of a player and their rivals, for a phone to
 *                                 show where there is no game
 *   /api/results?id=P             the last songs they played, as the result's ADVANCED page
 *                                 has them (tools/ez2play/playlog.c), the newest first
 *   /api/settings?who=H           that player's settings, [value, least, most], and a `nonce`
 *   /api/set?who=H&nonce=N&Key=V&...&sig=S    S: the HMAC-SHA256 of all before `&sig=`
 *   /disc?mode=M&key=K[&tier=T]   the song's disc, as a BMP
 */
#ifndef EZ2_PHONEAPI_H
#define EZ2_PHONEAPI_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EZ2_PHONE_PORT 5739             /* the "EZ2" of a telephone's keys, and a G more */
#define EZ2_PHONE_PROTO 1

typedef struct ez2_phoneapi ez2_phoneapi;

typedef struct ez2_phonereply {
    int         status;                 /* 200, 400, 404, 500 */
    const char *type;                   /* of the body */
    char       *body;                   /* malloc'd; the caller's */
    size_t      n;
} ez2_phonereply;

/* The settings folder is ez2_cfgdir, the added songs' root ez2_usersongs_root. `secret`:
 * any bytes that stay the same from run to run. 0 on no memory. */
ez2_phoneapi *ez2_phoneapi_open(const char *root, const char *exe, const char *build, const char *secret);
void          ez2_phoneapi_close(ez2_phoneapi *a);

/* A line of the game's (`live`, `kept`, `door` and `seat`, tools/ez2play/phones.c); others are left
 * alone. `now`: seconds, for how long ago a song was played. */
void ez2_phoneapi_hear(ez2_phoneapi *a, const char *line, long long now);

/* `target` is a GET's, with its `?`. Always fills `r`. */
void ez2_phoneapi_ask(ez2_phoneapi *a, const char *target, long long now, ez2_phonereply *r);

/* The next line for the game, `{"ev":"set","id":FILE,"n":N,"Key":V,...}` or
 * `{"ev":"play","id":FILE,"side":1,"new":0,"door":0,"name":"","code":""}`; 0 = none. */
int ez2_phoneapi_tell(ez2_phoneapi *a, char *line, size_t n);

/* The signature of a request, `what`, by the card whose file is `leaf16`. */
void ez2_phoneapi_sign(const char *leaf16, const char *what, size_t n, char out[65]);

/* The hash of a card's number the app asks with: of the player's file name, so that the
 * game, which keeps no number, can tell. */
void ez2_phoneapi_who(const char *leaf16, char out[65]);

#ifdef __cplusplus
}
#endif

#endif

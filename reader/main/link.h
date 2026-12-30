/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
/*
 * Host link — the channel between the reader and the game PC.
 *
 * Runs over the same USB cable used for flashing and the console: the
 * ESP32-S3's USB-Serial-JTAG appears as /dev/ttyACM* on Linux or a COM port
 * on Windows. Events and log output share the line, so every protocol line
 * carries a prefix the host can filter on and everything else is noise it
 * can ignore.
 *
 *   reader -> host    @NFC {"ev":"signin","uid":"048A2B…","name":"ALICE",
 *                            "plays":12,"opts":{"NoteArrange":1,…}}
 *   host   -> reader  @CMD {"cmd":"message","text":"CREDITS 3"}
 *                     @CMD {"cmd":"result","song":"…","score":123456,
 *                            "grade":8,"place":0}
 *
 * Option blocks are keyed by the game's own KProfile key names, so a block
 * on the wire maps one-for-one onto profile.ini.
 *
 * One JSON object per line, newline-terminated.
 *
 * The players are shared with the other reader, by way of the game: it answers a
 * `card` with what it knows of it, asks for all there are here (`players`), and
 * hears of each at the sign-in. `pin` is the hash, never the PIN:
 *
 *   host   -> reader  @CMD {"cmd":"player","uid":"048A2B…","name":"ALICE",
 *                            "pin":"9f…","plays":12,"opts":{…},"skins":{…}}
 *                     @CMD {"cmd":"player","uid":"048A2B…"}     nobody knows it
 *   reader -> host    @NFC {"ev":"player", the same}
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "gameopts.h"
#include "profiles.h"

#ifdef __cplusplus
extern "C" {
#endif

/* What the host asked the reader to do. `text` is NULL unless the command
 * carried one, and is only valid for the duration of the callback. */
typedef enum {
    LINK_CMD_UNKNOWN = 0,
    LINK_CMD_MESSAGE,      /* show text on the reader */
    LINK_CMD_STATUS,       /* replace the status line */
    LINK_CMD_SIGNOUT,      /* the game finished; drop the current player */
    LINK_CMD_ACCEPTED,     /* the host loaded the profile successfully */
    LINK_CMD_REJECTED,     /* the host could not load it */
    LINK_CMD_OPTIONS,      /* the player changed options in-game; keep them */
    LINK_CMD_RESULT,       /* a play finished; here is what they scored */
    LINK_CMD_SKINS,        /* the panel skin of each mode, as the game has them */
    LINK_CMD_HELLO,        /* the game is there: say which side this is */
    LINK_CMD_SPEED,        /* a song's speed: with `song` as it begins, 0 as it ends */
    LINK_CMD_SIDE,         /* whose reader this is, from the game's set-up page */
    LINK_CMD_COVER,        /* the lane cover and the lift as the game has them */
    LINK_CMD_GREEN,        /* in a song: the green number, the cover in it */
    LINK_CMD_RANK,         /* what the player's best songs are worth, in one mode */
    LINK_CMD_RANKROW,      /* one of those songs, as asked for */
    LINK_CMD_SEARCH,       /* the search page: how many songs it finds */
    LINK_CMD_SEARCHROW,    /* what one of its rows says */
    LINK_CMD_PLAYER,       /* a player as the game has them, or a card nobody knows */
    LINK_CMD_PLAYERS,      /* say all there are here */
    LINK_CMD_FAMILY,       /* which mode family, for the auto-assist labels */
} link_cmd_t;

/* Everything a command can carry. Fields are only meaningful for the
 * commands that define them, and every pointer is valid only for the
 * duration of the callback. */
typedef struct {
    const char        *text;      /* MESSAGE, STATUS, ACCEPTED, REJECTED,
                                     FAMILY ("keys" or "street")            */
    const game_opts_t *opts;      /* OPTIONS, or NULL if the object was
                                     missing or unusable                    */
    const uint8_t     *skins;     /* SKINS: SKIN_MODES of them (skins.h)    */
    const char        *song;      /* RESULT, SPEED                          */
    int32_t            pct;       /* SPEED                                  */
    int32_t            cover[8];  /* COVER: shown, its design, its percent; the lift's; how far
                                     the combo and the judgement are seen through, percent */
    const char        *mode;      /* RANK: the game's name for it           */
    int32_t            rank[7];   /* RANK: points in tenths, colour 0..10, the way to the next in
                                     percent and points, what the last song brought, songs, HOT ones;
                                     RANKROW: which, HOT, difficulty, level, achievement, points */
    const char        *label;     /* SEARCHROW: the row's name; what it says is in `text` */
    int32_t            search[6]; /* SEARCH: songs (-1 = no mode is chosen), something is asked for;
                                     SEARCHROW, from the third: which, a range's two ends, its last place */
    const profile_info_t *player; /* PLAYER, or NULL when the uid was not one; `skins` with it */
    bool               known;     /* PLAYER: there is more to it than the uid */
    int32_t            n;         /* GREEN                                  */
    int32_t            side;      /* SIDE: 1 or 2, 0 when it was neither    */
    int32_t            score;
    int32_t            grade;
    int32_t            place;     /* -1 when the play did not place         */
} link_payload_t;

typedef void (*link_cmd_cb_t)(link_cmd_t cmd, const link_payload_t *p);

/* Starts the reader task. Safe to call before the host is connected. */
esp_err_t link_init(link_cmd_cb_t on_command);

/* Events. uid_hex is the UID as uppercase hex with no separators. */
void link_emit_card(const char *uid_hex, bool known);

/* `skins`: the panel skin of each mode, or NULL when none was ever chosen here:
 * the game then says what it has.
 *
 * The option block travels with the sign-in so H2 has everything it needs
 * from one message, and again on sign-out so the host sees anything the
 * player changed on the reader mid-session. */
void link_emit_signin(const char *uid_hex, const profile_info_t *p, const uint8_t *skins);
/* One of those that are here, signed in or not. */
void link_emit_player(const char *uid_hex, const profile_info_t *p, const uint8_t *skins);
void link_emit_signout(const char *uid_hex, const game_opts_t *opts);
void link_emit_options(const char *uid_hex, const game_opts_t *opts, const uint8_t *skins);
/* No card needed: the reader's own player, and its keys while a song plays. */
void link_emit_hello(int side);
void link_emit_rank(int at);                /* the songs from this one on */
void link_emit_search(int what, int a, int b);      /* as in ui.h */
void link_emit_cover(const int *eight);     /* as in the payload */
void link_emit_denied(const char *uid_hex, const char *reason);

/* True once the host has said hello, so the UI can show whether the game
 * side is actually listening. */
bool link_host_present(void);

#ifdef __cplusplus
}
#endif

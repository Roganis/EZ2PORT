/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
/*
 * Per-card player profiles, persisted in NVS.
 *
 * Stored as one blob rather than a key per card: NVS keys cap at 15
 * characters and a 10-byte UID in hex is 20, so keying by UID directly
 * does not fit.
 *
 * PINs are never stored in the clear. What is kept is a truncated
 * SHA-256 over (UID || PIN); the UID acts as a per-card salt, so two
 * players who pick the same PIN do not produce the same record, and
 * dumping the flash does not hand over anyone's PIN.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "gameopts.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PROFILE_NAME_MAX   24     /* including the terminator */
#define PROFILE_PIN_LEN    4
#define PROFILE_MAX_COUNT  64

/* The last play the host reported, so the reader can show a player
 * something on sign-in rather than a bare name. Purely informational —
 * the authoritative score history lives on the PC. */
typedef struct {
    int32_t  score;
    uint8_t  grade;           /* rank()'s 0..10 or 0..6, depending on ladder */
    int8_t   place;           /* -1 = did not place */
    uint8_t  valid;
    char     song[24];
} last_play_t;

typedef struct {
    uint8_t uid[10];
    uint8_t uid_size;
    char    name[PROFILE_NAME_MAX];
    uint8_t pin_hash[16];
    bool    has_pin;
    uint32_t plays;           /* bumped on each successful verification */

    /* v3 additions. A v2 blob is migrated in place at startup and these
     * take their defaults. */
    game_opts_t opts;
    last_play_t last;
} profile_info_t;

/* The v2 record, kept only so profiles_init can migrate one. */
typedef struct {
    uint8_t  uid[10];
    uint8_t  uid_size;
    char     name[PROFILE_NAME_MAX];
    uint8_t  pin_hash[16];
    bool     has_pin;
    uint32_t plays;
} profile_v2_t;

/* A player as another reader has them, by way of the game: 1 = something changed here,
 * 0 = nothing did, or this one knows more of them (`plays`), -1 = it could not be kept.
 * With no room left the one who played least goes: the game has them all. */
int profiles_take(const profile_info_t *from);
/* The i-th, NULL past the last. */
const profile_info_t *profiles_at(size_t i);

/* Loads the stored profiles into RAM. Call once, after nvs_flash_init. */
esp_err_t profiles_init(void);

/* The profile for this card, or NULL if it has never been registered.
 * The pointer is owned by the store and is invalidated by the next write. */
const profile_info_t *profiles_lookup(const uint8_t *uid, uint8_t uid_size);

/* Convenience: just the name, or NULL. */
const char *profiles_name(const uint8_t *uid, uint8_t uid_size);

/* Creates or updates the profile. pin may be NULL to leave the card
 * without one, in which case verification is skipped. */
esp_err_t profiles_save(const uint8_t *uid, uint8_t uid_size,
                        const char *name, const char *pin);

/* True when pin matches. Always false for an unknown card. A profile with
 * no PIN set accepts any input, including NULL. */
bool profiles_check_pin(const uint8_t *uid, uint8_t uid_size, const char *pin);

/* Records a successful sign-in. */
esp_err_t profiles_note_play(const uint8_t *uid, uint8_t uid_size);

/* Stores the player's option block. Called when they leave the options
 * screen, and when the host hands back what they changed in-game. */
esp_err_t profiles_save_opts(const uint8_t *uid, uint8_t uid_size,
                             const game_opts_t *opts);

/* Stores the result the host reported for the last play. */
esp_err_t profiles_save_last(const uint8_t *uid, uint8_t uid_size,
                             const last_play_t *last);

esp_err_t profiles_forget(const uint8_t *uid, uint8_t uid_size);
esp_err_t profiles_clear(void);
size_t    profiles_count(void);

#ifdef __cplusplus
}
#endif

/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
#pragma once
/* The panel skin a card has in each mode, as chosen in the game. */
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SKIN_MODES 11

const char *skins_mode(int i);               /* the game's name for it */
int         skins_count(int i);

/* 0-based, one a mode. False, and all first ones, for a card with none kept. */
bool skins_load(const uint8_t *uid, uint8_t size, uint8_t *skins);
bool skins_save(const uint8_t *uid, uint8_t size, const uint8_t *skins);

#ifdef __cplusplus
}
#endif

/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
#pragma once
/* The FT6336G touch panel, followed by a task of its own on core 1. */
#include "esp_err.h"

typedef enum { TOUCH_OK, TOUCH_NONE, TOUCH_HELD } TouchState;    /* NONE: it does not answer; HELD: a finger that never leaves */

/* It is tried until it answers, and again if it stops. `said`: whenever that changes. */
esp_err_t touch_init(void (*said)(TouchState));

/* The finger as it is for this picture. A touch and its release never fall
 * into one picture, so the shortest tap is seen. */
bool touch_get(int *x, int *y);

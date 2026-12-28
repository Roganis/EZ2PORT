/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
#pragma once
/* Sixty pictures a second, in step with the panel. show_run() keeps core 0 for
 * itself; anything on the screen is changed through show_post(). */
#include <cstdint>
#include <functional>

#include "esp_err.h"

esp_err_t show_init(void);
void      show_post(std::function<void()> f);    /* from any task: run before a picture */
[[noreturn]] void show_run(void);

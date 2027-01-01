/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
#pragma once
/* One kind of QR code: version 5, level L, bytes. 106 of them at most, 37 modules a side. */
#include <cstdint>

#define QR_SIDE 37
#define QR_TEXT 106

/* A row is 37 bits, the left one the lowest; 1 = black. False when the text is too long. */
bool qr_make(const char *text, uint64_t rows[QR_SIDE]);

/* One kind of QR code: version 5, level L, bytes. 106 of them at most, 37 modules a side.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#ifndef EZ2_QR_H
#define EZ2_QR_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EZ2_QR_SIDE 37
#define EZ2_QR_TEXT 106

/* A row is 37 bits, the left one the lowest; 1 = black. 0 when the text is too long. */
int ez2_qr_make(const char *text, uint64_t rows[EZ2_QR_SIDE]);

#ifdef __cplusplus
}
#endif

#endif

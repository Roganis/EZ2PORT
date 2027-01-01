/* A secret that two programs agree on over a network where others listen: Diffie-Hellman, in
 * the 2048-bit group 14 of RFC 3526.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * For one thing: a phone that the game does not know yet tells it its card's file name
 * (phoneapi.h), once, which is what it signs with from then on. It keeps that from whoever
 * listens, not from whoever stands between the two and answers for both. */
#ifndef EZ2_DHKEY_H
#define EZ2_DHKEY_H

#ifdef __cplusplus
extern "C" {
#endif

#define EZ2_DH_HEX 512                  /* a number as it travels, in lower case hex */

/* What to tell the other one, of a `mine` that nobody knows. */
void ez2_dh_public(const unsigned char mine[32], char out[EZ2_DH_HEX + 1]);
/* What both have then. 0 when `theirs` is no such number. */
int  ez2_dh_shared(const unsigned char mine[32], const char *theirs, char out[EZ2_DH_HEX + 1]);

#ifdef __cplusplus
}
#endif

#endif

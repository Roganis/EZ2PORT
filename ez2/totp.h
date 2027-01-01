/* THE PHONE CODE - a player's login without a card: the six digits of any
 * authenticator app (RFC 6238, as every one of them does it: SHA-1, 30 seconds).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The phone and the game share a secret and the time. A cabinet's clock is
 * often wrong, by minutes, by its time zone: how far is found out as the code is
 * set up (`ez2_totp_far`), and kept with the player. Everything here counts in
 * steps of 30 seconds. */
#ifndef EZ2_TOTP_H
#define EZ2_TOTP_H

#ifdef __cplusplus
extern "C" {
#endif

#define EZ2_TOTP_SECRET 32              /* base32 letters: 20 bytes */

/* A new secret, by the system's own chance. 0 = it has none to give. */
int ez2_totp_secret(char out[EZ2_TOTP_SECRET + 1]);
/* The code of one step. 0 = `secret` is not one. */
int ez2_totp_code(const char *secret, long long step, char out[7]);
/* Is `code` that of `step` + `skew`, or of the one before or after? `at`: which, as a
 * skew. The nearest first. */
int ez2_totp_near(const char *secret, const char *code, long long step, int skew, int *at);
/* The same for a clock that is wrong: an hour either way, and every time zone. By
 * chance one wrong code in 2000 is found here too, so that one alone proves nothing. */
int ez2_totp_far(const char *secret, const char *code, long long step, int *at);
/* Six digits, no more? */
int ez2_totp_digits(const char *code);

#ifdef __cplusplus
}
#endif

#endif

/* The phone code against RFC 6238's own examples, and clocks that are wrong.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "../ez2/totp.h"

#include <stdio.h>
#include <string.h>

static int failures;
static void check(int ok, const char *what)
{
    printf("%s %s\n", ok ? "ok:  " : "FAIL:", what);
    failures += !ok;
}

int main(void)
{
    /* "12345678901234567890"; the RFC gives eight digits, an app shows the last six */
    static const char rfc[] = "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ";
    static const struct { long long t; const char *code; } k[] = {
        { 59, "287082" }, { 1111111109, "081804" }, { 1111111111, "050471" }, { 1234567890, "005924" }, { 2000000000, "279037" }, { 20000000000LL, "353130" } };
    char c[7], a[EZ2_TOTP_SECRET + 1], b[EZ2_TOTP_SECRET + 1];
    int i, at = 99, ok = 1;

    for (i = 0; i < 6; i++)
        ok &= ez2_totp_code(rfc, k[i].t / 30, c) && strcmp(c, k[i].code) == 0;
    check(ok, "the six of RFC 6238");
    check(ez2_totp_secret(a) && ez2_totp_secret(b) && strcmp(a, b) != 0 && ez2_totp_code(a, 1, c), "a secret is made, another each time");
    check(!ez2_totp_code("GEZDGNBV", 1, c) && !ez2_totp_code("GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJ1", 1, c), "what is none");
    check(ez2_totp_digits("000000") && !ez2_totp_digits("00000") && !ez2_totp_digits("0000000") && !ez2_totp_digits("00000a") && !ez2_totp_digits(0), "six digits");
    ez2_totp_code(rfc, 5000, c);
    check(ez2_totp_near(rfc, c, 5000, 0, &at) && at == 0, "now");
    check(ez2_totp_near(rfc, c, 5001, 0, &at) && at == -1 && ez2_totp_near(rfc, c, 4999, 0, &at) && at == 1, "a step before, and after");
    check(!ez2_totp_near(rfc, c, 5002, 0, &at), "no more than that");
    check(ez2_totp_near(rfc, c, 5240, -240, &at) && at == -240, "by a clock known to be two hours ahead");
    check(ez2_totp_far(rfc, c, 5240, &at) && at == -240, "...which is found out");
    check(ez2_totp_far(rfc, c, 5000 - 33, &at) && at == 33 && ez2_totp_far(rfc, c, 5000 + 1140 + 3, &at) && at == -1143, "so are sixteen minutes, and nine and a half hours");
    check(!ez2_totp_far(rfc, c, 50000, &at), "days are not");
    printf("%s\n", failures ? "FAILED" : "all good");
    return failures != 0;
}

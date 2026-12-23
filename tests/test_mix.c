/* Per-note volume and pan in DirectSound units.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * port/tools/oracle/score/run.sh checks these against the matched setters THEMSELVES,
 * across 3,200 cases. This file exists so the unit still has coverage on a
 * machine with no VC7.1 toolchain, and pins the values that distinguish the
 * real arithmetic from the obvious floating-point paraphrase.
 */
#include "../ez2/mixparam.h"

#include <stdio.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

int main(void)
{
    const int U = EZ2_MIX_UNITY, C = EZ2_PAN_CENTRE;

    check(ez2_ds_level(U, U, U, 127) == 0, "full volume is 0 attenuation");
    check(ez2_ds_level(U, U, U, 0) == -5000, "zero volume is -5000");

    /* THE VALUES THAT MATTER. `(v - 127)/127 * 5000` in floating point gives
     * -3740 / -2480 / -1062 here; the original's two truncating integer
     * divisions give one lsb less. That difference is the reason this
     * function exists rather than a one-line expression at the call site. */
    check(ez2_ds_level(U, U, U, 32)  == -3741, "32 is -3741, not the float -3740");
    check(ez2_ds_level(U, U, U, 64)  == -2481, "64 is -2481, not -2480");
    check(ez2_ds_level(U, U, U, 100) == -1063, "100 is -1063, not -1062");

    check(ez2_ds_level(0, U, U, 127) == -5000,
          "a zero master silences the note whatever its own volume");

    check(ez2_ds_pan(C, 0) == -10000 && ez2_ds_pan(C, 127) == 10000,
          "pan spans the full range at a centred lane");
    check(ez2_ds_pan(C, 64) == 78,
          "and 64 is 78, not 0 - the scale is 0..127 over +-10000, so the "
          "midpoint does not land exactly on centre");

    /* An off-centre lane pulls the note toward its side. */
    check(ez2_ds_pan(0, 64) == -10000, "a hard-left lane pulls a centred note left");
    check(ez2_ds_pan(127, 64) == 9842, "and a hard-right one pulls it right");

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}

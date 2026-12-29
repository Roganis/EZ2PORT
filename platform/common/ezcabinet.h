/* The cabinet's own I/O card, for the input layer and the tests.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * platform.h's ezCabinetPresent, ezCabinetRead and ezCabinetWrite are the
 * card's ports; these are what turns them into presses.
 */
#ifndef EZ2_EZCABINET_H
#define EZ2_EZCABINET_H

void ez2_cabinet_open(void);        /* look for the card, start sampling it */
void ez2_cabinet_close(void);       /* lamps out, sampling stopped */
void ez2_cabinet_frame(void);       /* once a pump: what was sampled since */
int  ez2_cabinet_down(int channel); /* the card holds this channel down */

/* A test's card in place of the real one, before ez2_cabinet_open. `in`
 * returns -1 for a port that is refused. The test samples by hand. */
void ez2_cabinet_simulate(int (*in)(int port), void (*out)(int port, int value));
void ez2_cabinet_sample(unsigned long long ns);

#endif /* EZ2_EZCABINET_H */

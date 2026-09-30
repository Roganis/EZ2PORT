/* A second stack on the same thread (EZ2EDIT-ROADMAP.md 7b).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * The game session is a program with its own frame loops - two dozen of
 * them, one per screen, each ending in ezPresent. The editor runs it as it
 * is on a fiber: resume runs it until its next present, which yields (the
 * platform's embedded mode calls ez2_fiber_yield), and the editor carries
 * on with its own frame. ONE THREAD, so the GL context is simply there on
 * both stacks. POSIX ucontext, or Windows fibers.
 */
#ifndef EZ2EDIT_FIBER_H
#define EZ2EDIT_FIBER_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ez2_fiber ez2_fiber;

/* not started until the first resume; 0 on failure */
ez2_fiber *ez2_fiber_new(void (*fn)(void *arg), void *arg, size_t stack_bytes);
/* run it until it yields or returns; 1 while it can run again */
int  ez2_fiber_resume(ez2_fiber *f);
/* from inside a fiber: back to the resume that ran it */
void ez2_fiber_yield(void);
int  ez2_fiber_done(const ez2_fiber *f);
/* a fiber that has returned, or was never resumed - one stopped half way
 * leaks what its stack held, so finish it first */
void ez2_fiber_free(ez2_fiber *f);

#ifdef __cplusplus
}
#endif

#endif

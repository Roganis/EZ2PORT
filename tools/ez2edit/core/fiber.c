/* A second stack on the same thread. See fiber.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE. */
#include "fiber.h"

#include <stdlib.h>

#ifdef _WIN32
#include <windows.h>

struct ez2_fiber {
    LPVOID fiber, caller;
    void (*fn)(void *);
    void *arg;
    int done;
};

static ez2_fiber *g_cur;

static VOID CALLBACK entry(LPVOID p)
{
    ez2_fiber *f = (ez2_fiber *)p;
    f->fn(f->arg);
    f->done = 1;
    for (;;)
        SwitchToFiber(f->caller);           /* a fiber procedure never returns */
}

ez2_fiber *ez2_fiber_new(void (*fn)(void *), void *arg, size_t stack)
{
    ez2_fiber *f = (ez2_fiber *)calloc(1, sizeof *f);
    if (!f)
        return 0;
    f->fn = fn;
    f->arg = arg;
    f->fiber = CreateFiber(stack, entry, f);
    if (!f->fiber) {
        free(f);
        return 0;
    }
    return f;
}

int ez2_fiber_resume(ez2_fiber *f)
{
    ez2_fiber *outer = g_cur;
    if (!f || f->done)
        return 0;
    if (!IsThreadAFiber())
        ConvertThreadToFiber(0);
    f->caller = GetCurrentFiber();
    g_cur = f;
    SwitchToFiber(f->fiber);
    g_cur = outer;
    return !f->done;
}

void ez2_fiber_yield(void)
{
    if (g_cur)
        SwitchToFiber(g_cur->caller);
}

void ez2_fiber_free(ez2_fiber *f)
{
    if (!f)
        return;
    DeleteFiber(f->fiber);
    free(f);
}

#else
#include <ucontext.h>

struct ez2_fiber {
    ucontext_t ctx, caller;
    void *stack;
    void (*fn)(void *);
    void *arg;
    int done;
};

static ez2_fiber *g_cur;

static void entry(void)
{
    ez2_fiber *f = g_cur;
    f->fn(f->arg);
    f->done = 1;                        /* uc_link takes it back to the resume */
}

ez2_fiber *ez2_fiber_new(void (*fn)(void *), void *arg, size_t stack)
{
    /* volatile: getcontext returns twice, as setjmp does */
    ez2_fiber *volatile f = (ez2_fiber *)calloc(1, sizeof *f);
    if (!f)
        return 0;
    f->stack = malloc(stack);
    if (!f->stack || getcontext(&f->ctx) != 0) {
        free(f->stack);
        free(f);
        return 0;
    }
    f->fn = fn;
    f->arg = arg;
    f->ctx.uc_stack.ss_sp = f->stack;
    f->ctx.uc_stack.ss_size = stack;
    f->ctx.uc_link = &f->caller;
    makecontext(&f->ctx, entry, 0);
    return f;
}

int ez2_fiber_resume(ez2_fiber *f)
{
    ez2_fiber *outer = g_cur;
    if (!f || f->done)
        return 0;
    g_cur = f;
    swapcontext(&f->caller, &f->ctx);
    g_cur = outer;
    return !f->done;
}

void ez2_fiber_yield(void)
{
    ez2_fiber *f = g_cur;
    if (f)
        swapcontext(&f->ctx, &f->caller);
}

void ez2_fiber_free(ez2_fiber *f)
{
    if (!f)
        return;
    free(f->stack);
    free(f);
}
#endif

int ez2_fiber_done(const ez2_fiber *f)
{
    return !f || f->done;
}

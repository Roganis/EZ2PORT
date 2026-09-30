/* test_fiber - the editor's fibers (tools/ez2edit/core/fiber.c, EZ2EDIT-
 * ROADMAP.md 7b): a fiber runs to each yield and back, keeps its locals
 * across them, recurses deep on its own stack, runs again after it has
 * finished only never, and two can live at once. The Windows half of the
 * suite runs this on Windows fibers.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "../tools/ez2edit/core/fiber.h"

#include <stdio.h>
#include <string.h>

static int failed;
static int trace[64], ntrace;

static void check(int ok, const char *what)
{
    printf("%s %s\n", ok ? "ok:  " : "FAIL:", what);
    failed += !ok;
}

static void counter(void *arg)
{
    int i, base = *(int *)arg;
    for (i = 0; i < 5; i++) {
        trace[ntrace++] = base + i;
        ez2_fiber_yield();
    }
}

static int deep(int n)
{
    volatile char pad[1024];
    memset((char *)pad, n & 0xff, sizeof pad);
    if (n == 0)
        return pad[0];
    return deep(n - 1) + (pad[5] == (char)(n & 0xff));
}

static void deep_fn(void *arg)
{
    *(int *)arg = deep(4000);           /* ~4 MB of frames */
    ez2_fiber_yield();
}

int main(void)
{
    int a = 100, b = 200, i, got = 0, rounds = 0;
    ez2_fiber *f = ez2_fiber_new(counter, &a, 256 * 1024), *g = ez2_fiber_new(counter, &b, 256 * 1024), *d;

    check(f && g, "two fibers made");
    while (ez2_fiber_resume(f)) {
        rounds++;
        ez2_fiber_resume(g);
    }
    check(rounds == 5 && ez2_fiber_done(f), "a fiber yields five times, then finishes");
    check(!ez2_fiber_resume(f), "a finished fiber does not run again");
    for (i = 0; i < 10; i++)
        got += trace[i] == (i % 2 ? 200 : 100) + i / 2;
    check(got == 10 && ntrace == 10, "two fibers interleave, each keeping its own locals");
    ez2_fiber_resume(g);
    check(ez2_fiber_done(g), "...and the second finishes after its fifth");
    ez2_fiber_free(f);
    ez2_fiber_free(g);
    got = 0;
    d = ez2_fiber_new(deep_fn, &got, 16u * 1024 * 1024);
    ez2_fiber_resume(d);
    check(got == 4000, "4 MB of recursion on a 16 MB fiber stack");
    ez2_fiber_resume(d);
    check(ez2_fiber_done(d), "...and back");
    ez2_fiber_free(d);
    printf("%s\n", failed ? "FAILED" : "PASSED");
    return failed != 0;
}

/* Threads and a lock. See thread.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "thread.h"

#include <stdlib.h>

#ifdef _WIN32
#include <windows.h>

typedef struct { int (*fn)(void *); void *arg; } start_rec;

static DWORD WINAPI trampoline(LPVOID p)
{
    start_rec r = *(start_rec *)p;

    free(p);
    return (DWORD)r.fn(r.arg);
}

int ez2_thread_start(ez2_thread *t, int (*fn)(void *), void *arg)
{
    start_rec *r = (start_rec *)malloc(sizeof *r);

    if (!r)
        return -1;
    r->fn = fn;
    r->arg = arg;
    t->h = CreateThread(0, 0, trampoline, r, 0, 0);
    if (!t->h) {
        free(r);
        return -1;
    }
    return 0;
}

int ez2_thread_join(ez2_thread *t)
{
    DWORD rc = 0;

    if (!t->h)
        return -1;
    WaitForSingleObject((HANDLE)t->h, INFINITE);
    GetExitCodeThread((HANDLE)t->h, &rc);
    CloseHandle((HANDLE)t->h);
    t->h = 0;
    return (int)rc;
}

int ez2_mutex_init(ez2_mutex *m)
{
    CRITICAL_SECTION *cs = (CRITICAL_SECTION *)malloc(sizeof *cs);

    if (!cs)
        return -1;
    InitializeCriticalSection(cs);
    m->h = cs;
    return 0;
}

void ez2_mutex_lock(ez2_mutex *m)   { EnterCriticalSection((CRITICAL_SECTION *)m->h); }
void ez2_mutex_unlock(ez2_mutex *m) { LeaveCriticalSection((CRITICAL_SECTION *)m->h); }

void ez2_mutex_free(ez2_mutex *m)
{
    if (!m->h)
        return;
    DeleteCriticalSection((CRITICAL_SECTION *)m->h);
    free(m->h);
    m->h = 0;
}

int ez2_cpu_count(void)
{
    SYSTEM_INFO si;

    GetSystemInfo(&si);
    return si.dwNumberOfProcessors > 0 ? (int)si.dwNumberOfProcessors : 1;
}

double ez2_now_ms(void)
{
    LARGE_INTEGER f, t;

    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1e3 / (double)f.QuadPart;
}

#else
#include <pthread.h>
#include <time.h>
#include <unistd.h>

typedef struct { int (*fn)(void *); void *arg; int rc; } start_rec;

static void *trampoline(void *p)
{
    start_rec *r = (start_rec *)p;

    r->rc = r->fn(r->arg);
    return r;
}

int ez2_thread_start(ez2_thread *t, int (*fn)(void *), void *arg)
{
    start_rec *r = (start_rec *)malloc(sizeof *r);
    pthread_t *th = (pthread_t *)malloc(sizeof *th);

    if (!r || !th) {
        free(r);
        free(th);
        return -1;
    }
    r->fn = fn;
    r->arg = arg;
    r->rc = 0;
    if (pthread_create(th, 0, trampoline, r) != 0) {
        free(r);
        free(th);
        return -1;
    }
    t->h = th;
    return 0;
}

int ez2_thread_join(ez2_thread *t)
{
    void *res = 0;
    int rc = -1;

    if (!t->h)
        return -1;
    if (pthread_join(*(pthread_t *)t->h, &res) == 0 && res) {
        rc = ((start_rec *)res)->rc;
        free(res);
    }
    free(t->h);
    t->h = 0;
    return rc;
}

int ez2_mutex_init(ez2_mutex *m)
{
    pthread_mutex_t *mx = (pthread_mutex_t *)malloc(sizeof *mx);

    if (!mx || pthread_mutex_init(mx, 0) != 0) {
        free(mx);
        return -1;
    }
    m->h = mx;
    return 0;
}

void ez2_mutex_lock(ez2_mutex *m)   { pthread_mutex_lock((pthread_mutex_t *)m->h); }
void ez2_mutex_unlock(ez2_mutex *m) { pthread_mutex_unlock((pthread_mutex_t *)m->h); }

void ez2_mutex_free(ez2_mutex *m)
{
    if (!m->h)
        return;
    pthread_mutex_destroy((pthread_mutex_t *)m->h);
    free(m->h);
    m->h = 0;
}

int ez2_cpu_count(void)
{
    long n = sysconf(_SC_NPROCESSORS_ONLN);

    return n > 0 ? (int)n : 1;
}

double ez2_now_ms(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}
#endif

static void (*g_before_change[EZ2_READERS])(void);

void ez2_before_change_set(int who, void (*stop)(void))
{
    g_before_change[who] = stop;
}

void ez2_before_change(void)
{
    int i;

    for (i = 0; i < EZ2_READERS; i++)
        if (g_before_change[i])
            g_before_change[i]();
}

/* Threads and a lock, for the core's own long jobs.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The core is SDL-free (ez2render and the tests link it alone), so it cannot
 * borrow SDL_CreateThread the way the scene loader does. The one job that
 * needs threads here is the loudness sweep (loudscan.h): fifteen thousand
 * files, a few seconds of mixing each, run either from the test menu - where
 * the screen must keep drawing while it works - or from ez2render on every
 * core. POSIX threads on Linux; the Win32 calls themselves on Windows, so the
 * drop-in build does not grow a winpthread dependency.
 */
#ifndef EZ2_THREAD_H
#define EZ2_THREAD_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ez2_thread { void *h; } ez2_thread;
typedef struct ez2_mutex  { void *h; } ez2_mutex;

/* 0 on success. `fn` runs on the new thread with `arg`. */
int  ez2_thread_start(ez2_thread *t, int (*fn)(void *), void *arg);
/* Waits for it to finish and frees it; returns what `fn` returned. */
int  ez2_thread_join(ez2_thread *t);

int  ez2_mutex_init(ez2_mutex *m);
void ez2_mutex_lock(ez2_mutex *m);
void ez2_mutex_unlock(ez2_mutex *m);
void ez2_mutex_free(ez2_mutex *m);

/* SOMETHING THE BACKGROUND READERS READ IS ABOUT TO CHANGE: the text plates'
 * manifest and words, the theme list, the asset root. Those are plain tables,
 * read without a lock and replaced from the main thread, so whoever reads
 * them on another thread (the texture prefetch, platform/platform.h) registers
 * a function here, in its own place, that returns once it has stopped; each of
 * those tables calls ez2_before_change before it changes, which stops them in
 * this order (the files' reader hands the textures' its list). Main thread only. */
enum { EZ2_READER_FILES, EZ2_READER_SONGS, EZ2_READER_TEXTURES, EZ2_READER_SAMPLES,
       EZ2_READERS };
void ez2_before_change_set(int who, void (*stop)(void));
void ez2_before_change(void);

/* Milliseconds on a clock that only goes forward, for timing a job. */
double ez2_now_ms(void);

/* How many hardware threads the machine has (1 when it cannot tell). */
int  ez2_cpu_count(void);

#ifdef __cplusplus
}
#endif

#endif

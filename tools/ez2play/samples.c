/* ez2play/samples.c - a song's samples, read while its stage is already up.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * A stage opened every sample its chart names, one after another, before it
 * drew a frame: a song of the game's has some two hundred, one made from a BMS
 * a thousand and more, and a cabinet's disk (and its virus scanner, which
 * looks at each) made that a freeze of seconds. Here a few threads look for
 * them and read them, and the main one takes what is ready a little each
 * frame, in the list's order whatever the threads' was. The READY count is
 * being shown meanwhile, and does not start counting before the last is in
 * (play.c). A stage with no count, or a run that counts frames, waits. */
#include "ez2play.h"
#include "../../ez2/thread.h"
#include "../../ez2/soundpack.h"

#define SAMPLE_THREADS 4

typedef struct {
    int          note;
    int          done;                  /* under g_smp.mu, and `data` with it */
    char         name[EZ2_EZI_NAME];
    EzSoundData *data;
} SampleFile;

static struct {
    ez2_mutex   mu;
    int         up;                     /* `mu` is made */
    ez2_thread  th[SAMPLE_THREADS];
    int         threads;
    int         stop, next;             /* under mu */
    SampleFile *file;
    int         n, cap, taken;
    char        dir[1024];
    ez2_mutex   pack_mu;
    int         pack_up, pack_read;     /* `pack_mu` is made; the pack was looked for */
    ez2_soundpack *pack;                /* the song's sounds in one file, or 0 */
} g_smp;

static int samples_stopped(void *arg)
{
    int s;

    (void)arg;
    ez2_mutex_lock(&g_smp.mu);
    s = g_smp.stop;
    ez2_mutex_unlock(&g_smp.mu);
    return s;
}

static EzSoundData *sample_read(const char *name, int (*stop)(void *))
{
    char full[2048];
    unsigned char *img;
    size_t n = 0;

    /* the first thread here reads the pack while the others wait for it */
    if (g_smp.pack_up)
        ez2_mutex_lock(&g_smp.pack_mu);
    if (!g_smp.pack_read) {
        g_smp.pack = ez2_soundpack_open(g_smp.dir, stop, 0);
        g_smp.pack_read = 1;
    }
    if (g_smp.pack_up)
        ez2_mutex_unlock(&g_smp.pack_mu);
    if (stop && stop(0))
        return 0;
    if ((img = ez2_soundpack_read(g_smp.pack, name, &n)) != 0)
        return ezSoundFromImage(img, n, name);
    /* The .ezi may name another song's folder with a relative path, and it
     * names files in whatever case it likes - both of which ez2_vfs_resolve
     * handles and a bare snprintf did not. */
    if (!ez2_vfs_resolve(g_smp.dir, name, full, sizeof full))
        snprintf(full, sizeof full, "%s/%s", g_smp.dir, name);
    return ezSoundRead(full, stop, 0);
}

static void pack_drop(void)
{
    ez2_soundpack_free(g_smp.pack);
    g_smp.pack = 0;
    g_smp.pack_read = 0;
}

static int samples_run(void *arg)
{
    (void)arg;
    ez2_mutex_lock(&g_smp.mu);
    while (!g_smp.stop && g_smp.next < g_smp.n) {
        SampleFile *f = &g_smp.file[g_smp.next++];
        EzSoundData *d;

        ez2_mutex_unlock(&g_smp.mu);
        d = sample_read(f->name, samples_stopped);
        ez2_mutex_lock(&g_smp.mu);
        f->data = d;
        f->done = 1;
    }
    ez2_mutex_unlock(&g_smp.mu);
    return 0;
}

static void samples_join(void)
{
    while (g_smp.threads > 0)
        ez2_thread_join(&g_smp.th[--g_smp.threads]);
}

void samples_add(int note, const char *name)
{
    if (g_smp.n == g_smp.cap) {
        int cap = g_smp.cap ? g_smp.cap * 2 : 512;
        SampleFile *f = (SampleFile *)realloc(g_smp.file, (size_t)cap * sizeof *f);

        if (!f)
            return;
        g_smp.file = f;
        g_smp.cap = cap;
    }
    memset(&g_smp.file[g_smp.n], 0, sizeof *g_smp.file);
    g_smp.file[g_smp.n].note = note;
    snprintf(g_smp.file[g_smp.n++].name, sizeof g_smp.file->name, "%s", name);
}

void samples_start(const char *dir)
{
    snprintf(g_smp.dir, sizeof g_smp.dir, "%s", dir);
    if (!g_smp.pack_up && ez2_mutex_init(&g_smp.pack_mu) != 0)
        return;                         /* and here */
    g_smp.pack_up = 1;
    if (!g_smp.up && ez2_mutex_init(&g_smp.mu) != 0)
        return;                         /* samples_take reads them itself */
    g_smp.up = 1;
    g_smp.stop = g_smp.next = g_smp.taken = 0;
    /* the tables a name is looked up in: their next change waits for these */
    ez2_before_change_set(EZ2_READER_SAMPLES, samples_join);
    while (g_smp.threads < SAMPLE_THREADS && g_smp.threads < g_smp.n &&
           ez2_thread_start(&g_smp.th[g_smp.threads], samples_run, 0) == 0)
        g_smp.threads++;
}

int samples_take(EzSound **snd)
{
    SampleFile *f;
    EzSoundData *d;
    int done = 1;

    if (g_smp.taken >= g_smp.n)
        return -1;
    f = &g_smp.file[g_smp.taken];
    if (g_smp.threads > 0) {
        ez2_mutex_lock(&g_smp.mu);
        done = f->done;
        ez2_mutex_unlock(&g_smp.mu);
        if (!done)
            return -2;
    }
    d = f->done ? f->data : sample_read(f->name, 0);    /* no threads to be had */
    f->data = 0;
    if (++g_smp.taken == g_smp.n)
        pack_drop();                    /* the last: nobody reads any more */
    *snd = ezSoundFromData(d);
    return f->note;
}

int samples_left(void)
{
    return g_smp.n - g_smp.taken;
}

void samples_stop(void)
{
    int i;

    if (g_smp.up) {
        ez2_mutex_lock(&g_smp.mu);
        g_smp.stop = 1;
        ez2_mutex_unlock(&g_smp.mu);
        samples_join();
        ez2_before_change_set(EZ2_READER_SAMPLES, 0);
    }
    for (i = g_smp.taken; i < g_smp.n; i++)
        ezSoundDataFree(g_smp.file[i].data);
    pack_drop();
    free(g_smp.file);
    g_smp.file = 0;
    g_smp.n = g_smp.cap = g_smp.taken = 0;
}

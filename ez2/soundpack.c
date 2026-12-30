/* An added song's sounds in one file. See soundpack.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "soundpack.h"
#include "ssf.h"
#include "vfs.h"
#include "zip.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char                *name;      /* lower case, no extension */
    const unsigned char *data;
    size_t               n, frames; /* frames 0: as many as come out */
} Sound;

struct ez2_soundpack {
    unsigned char *bytes;
    Sound         *s;
    int            n, cap;
};

static ez2_sound_decoder g_decode;

void ez2_sound_set_decoder(ez2_sound_decoder fn)
{
    g_decode = fn;
}

static void put32(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

/* An Ogg as an .ssf image of `want` frames, 0 for what there is. */
static unsigned char *ogg_image(const unsigned char *in, size_t in_n, size_t want, size_t *n)
{
    unsigned char *img = 0;
    size_t frames = 0;

    if (!g_decode || !g_decode(in, in_n, EZ2_SSF_HEADER, &img, &frames))
        return 0;
    if (want > frames) {
        unsigned char *grown = (unsigned char *)realloc(img, EZ2_SSF_HEADER + want * 4);

        if (!grown) {
            free(img);
            return 0;
        }
        img = grown;
        memset(img + EZ2_SSF_HEADER + frames * 4, 0, (want - frames) * 4);
    }
    if (want)
        frames = want;
    img[0] = 2;
    img[1] = 0;
    put32(img + 2, 44100);
    put32(img + 6, 44100 * 4);
    img[10] = 4;
    img[11] = 0;
    img[12] = 16;
    img[13] = 0;
    put32(img + 14, (unsigned long)(frames * 4));
    *n = EZ2_SSF_HEADER + frames * 4;
    return img;
}

static int is_ogg(const unsigned char *b, size_t n)
{
    return n >= 4 && memcmp(b, "OggS", 4) == 0;     /* 26447 channels, as an .ssf */
}

unsigned char *ez2_sound_image(unsigned char *bytes, size_t *n)
{
    unsigned char *img;

    if (!bytes || !is_ogg(bytes, *n))
        return bytes;
    img = ogg_image(bytes, *n, 0, n);
    free(bytes);
    return img;
}

/* `name` as the pack keeps it. */
static int plain_name(const char *name, size_t len, char *out, size_t size)
{
    size_t i, dot = len;

    for (i = 0; i < len; i++)
        if (name[i] == '.')
            dot = i;
    if (dot + 1 > size)
        return 0;
    for (i = 0; i < dot; i++)
        out[i] = name[i] >= 'A' && name[i] <= 'Z' ? (char)(name[i] + 32) : name[i];
    out[dot] = 0;
    return 1;
}

static int cmp_sound(const void *a, const void *b)
{
    return strcmp(((const Sound *)a)->name, ((const Sound *)b)->name);
}

static Sound *find(const ez2_soundpack *p, const char *name, size_t len)
{
    char plain[1024];
    Sound key;

    if (!p || !p->n || !plain_name(name, len, plain, sizeof plain))
        return 0;
    key.name = plain;
    return (Sound *)bsearch(&key, p->s, (size_t)p->n, sizeof *p->s, cmp_sound);
}

static void lengths(ez2_soundpack *p, const char *t, size_t n)
{
    const char *end = t + n;

    while (t < end) {
        const char *eol = (const char *)memchr(t, '\n', (size_t)(end - t));
        const char *stop = eol ? eol : end;
        size_t frames = 0;
        Sound *s;

        while (t < stop && *t >= '0' && *t <= '9' && frames < 100000000u)
            frames = frames * 10 + (size_t)(*t++ - '0');
        if (t < stop && *t == ' ') {
            t++;
            while (stop > t && (stop[-1] == '\r' || stop[-1] == ' '))
                stop--;
            s = find(p, t, (size_t)(stop - t));
            if (s && is_ogg(s->data, s->n))
                s->frames = frames;
        }
        t = eol ? eol + 1 : end;
    }
}

typedef struct {
    ez2_soundpack       *p;
    const unsigned char *lengths;
    size_t               lengths_n;
} Filling;

static int fill(const char *name, size_t len, const unsigned char *data, size_t n, void *user)
{
    Filling *f = (Filling *)user;
    ez2_soundpack *p = f->p;
    char plain[1024];

    if (len == 11 && memcmp(name, "lengths.txt", 11) == 0) {
        f->lengths = data;
        f->lengths_n = n;
        return 1;
    }
    if (!plain_name(name, len, plain, sizeof plain))
        return 0;
    if (p->n == p->cap) {
        int cap = p->cap ? p->cap * 2 : 1024;
        Sound *s = (Sound *)realloc(p->s, (size_t)cap * sizeof *s);

        if (!s)
            return 0;
        p->s = s;
        p->cap = cap;
    }
    memset(&p->s[p->n], 0, sizeof *p->s);
    if (!(p->s[p->n].name = (char *)malloc(strlen(plain) + 1)))
        return 0;
    strcpy(p->s[p->n].name, plain);
    p->s[p->n].data = data;
    p->s[p->n++].n = n;
    return 1;
}

static unsigned char *read_whole(const char *path, size_t *n, int (*stop)(void *), void *arg)
{
    FILE *f = fopen(path, "rb");
    unsigned char *b = 0;
    long size;
    size_t got = 0;

    if (!f)
        return 0;
    if (fseek(f, 0, SEEK_END) == 0 && (size = ftell(f)) > 0 && fseek(f, 0, SEEK_SET) == 0 &&
        (b = (unsigned char *)malloc((size_t)size)) != 0) {
        while (got < (size_t)size && !(stop && stop(arg))) {
            size_t want = (size_t)size - got, k;

            if (want > (1u << 20))
                want = 1u << 20;
            k = fread(b + got, 1, want, f);
            got += k;
            if (k < want)
                break;
        }
        if (got < (size_t)size) {
            free(b);
            b = 0;
        }
    }
    fclose(f);
    *n = got;
    return b;
}

ez2_soundpack *ez2_soundpack_open(const char *dir, int (*stop)(void *), void *arg)
{
    char path[2300];
    ez2_soundpack *p;
    Filling f;
    size_t n = 0;

    if (!ez2_vfs_child(dir, EZ2_SOUNDPACK_FILE, path, sizeof path) ||
        !(p = (ez2_soundpack *)calloc(1, sizeof *p)))
        return 0;
    memset(&f, 0, sizeof f);
    f.p = p;
    p->bytes = read_whole(path, &n, stop, arg);
    if (!p->bytes || !ez2_zip_stored(p->bytes, n, fill, &f)) {
        if (p->bytes || !(stop && stop(arg)))
            fprintf(stderr, "%s: damaged, or not a zip of stored sounds\n", path);
        ez2_soundpack_free(p);
        return 0;
    }
    qsort(p->s, (size_t)p->n, sizeof *p->s, cmp_sound);
    lengths(p, (const char *)f.lengths, f.lengths_n);
    return p;
}

void ez2_soundpack_free(ez2_soundpack *p)
{
    int i;

    if (!p)
        return;
    for (i = 0; i < p->n; i++)
        free(p->s[i].name);
    free(p->s);
    free(p->bytes);
    free(p);
}

int ez2_soundpack_count(const ez2_soundpack *p)
{
    return p ? p->n : 0;
}

unsigned char *ez2_soundpack_read(const ez2_soundpack *p, const char *name, size_t *n)
{
    const Sound *s = find(p, name, strlen(name));
    unsigned char *img;

    if (!s)
        return 0;
    if (is_ogg(s->data, s->n))
        return ogg_image(s->data, s->n, s->frames, n);
    if (!(img = (unsigned char *)malloc(s->n ? s->n : 1)))
        return 0;
    memcpy(img, s->data, s->n);
    *n = s->n;
    return img;
}

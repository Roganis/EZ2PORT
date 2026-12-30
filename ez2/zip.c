/* Zip files, stored out and stored / deflated in. See zip.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The inflater follows RFC 1951 the way Mark Adler's puff.c reads it
 * (canonical Huffman tables as counts per length plus symbols in order,
 * decoded a bit at a time) - small and slow, which a texture zip does not
 * notice. */
#include "zip.h"

#include "file.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- CRC-32 ---------------------------------------------------------------- */

unsigned long ez2_crc32(const void *data, size_t n)
{
    static unsigned long table[256];
    static int made;
    const unsigned char *p = (const unsigned char *)data;
    unsigned long c = 0xffffffffUL;
    size_t i;
    if (!made) {
        unsigned long k;
        int b;
        for (k = 0; k < 256; k++) {
            unsigned long v = k;
            for (b = 0; b < 8; b++)
                v = v & 1 ? 0xedb88320UL ^ (v >> 1) : v >> 1;
            table[k] = v;
        }
        made = 1;
    }
    for (i = 0; i < n; i++)
        c = table[(c ^ p[i]) & 0xff] ^ (c >> 8);
    return c ^ 0xffffffffUL;
}

/* ---- inflate ----------------------------------------------------------------- */

typedef struct {
    const unsigned char *in;
    size_t inlen, incnt;
    unsigned bitbuf, bitcnt;
    unsigned char *out;
    size_t outlen, outcap;
    int bad;
} inf;

typedef struct { short count[16]; short symbol[288]; } huff;

static int bits(inf *s, int need)
{
    long val = s->bitbuf;
    while (s->bitcnt < (unsigned)need) {
        if (s->incnt >= s->inlen) {
            s->bad = 1;
            return 0;
        }
        val |= (long)s->in[s->incnt++] << s->bitcnt;
        s->bitcnt += 8;
    }
    s->bitbuf = (unsigned)(val >> need);
    s->bitcnt -= (unsigned)need;
    return (int)(val & ((1L << need) - 1));
}

static int put(inf *s, unsigned char c)
{
    if (s->outlen == s->outcap) {
        size_t cap = s->outcap ? s->outcap * 2 : 65536;
        unsigned char *o = (unsigned char *)realloc(s->out, cap);
        if (!o)
            return 0;
        s->out = o;
        s->outcap = cap;
    }
    s->out[s->outlen++] = c;
    return 1;
}

static int stored(inf *s)
{
    unsigned len;
    s->bitbuf = 0;
    s->bitcnt = 0;
    if (s->incnt + 4 > s->inlen)
        return -1;
    len = s->in[s->incnt] | (s->in[s->incnt + 1] << 8);
    if ((unsigned)(s->in[s->incnt + 2] | (s->in[s->incnt + 3] << 8)) != (~len & 0xffffu))
        return -1;
    s->incnt += 4;
    if (s->incnt + len > s->inlen)
        return -1;
    while (len--)
        if (!put(s, s->in[s->incnt++]))
            return -1;
    return 0;
}

static int decode(inf *s, const huff *h)
{
    int code = 0, first = 0, index = 0, len, count;
    for (len = 1; len < 16; len++) {
        code |= bits(s, 1);
        if (s->bad)
            return -1;
        count = h->count[len];
        if (code - count < first)
            return h->symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

static int construct(huff *h, const short *length, int n)
{
    short offs[16];
    int symbol, len, left;
    for (len = 0; len < 16; len++)
        h->count[len] = 0;
    for (symbol = 0; symbol < n; symbol++)
        h->count[length[symbol]]++;
    if (h->count[0] == n)
        return 0;
    left = 1;
    for (len = 1; len < 16; len++) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0)
            return left;
    }
    offs[1] = 0;
    for (len = 1; len < 15; len++)
        offs[len + 1] = (short)(offs[len] + h->count[len]);
    for (symbol = 0; symbol < n; symbol++)
        if (length[symbol] != 0)
            h->symbol[offs[length[symbol]]++] = (short)symbol;
    return left;
}

static int codes(inf *s, const huff *lencode, const huff *distcode)
{
    static const short lbase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
                                     35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
    static const short lext[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
                                    3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
    static const short dbase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
                                     257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
                                     8193, 12289, 16385, 24577 };
    static const short dext[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
                                    7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
    int symbol, len;
    size_t dist;
    do {
        symbol = decode(s, lencode);
        if (symbol < 0)
            return -1;
        if (symbol < 256) {
            if (!put(s, (unsigned char)symbol))
                return -1;
        } else if (symbol > 256) {
            symbol -= 257;
            if (symbol >= 29)
                return -1;
            len = lbase[symbol] + bits(s, lext[symbol]);
            symbol = decode(s, distcode);
            if (symbol < 0 || symbol >= 30)
                return -1;
            dist = (size_t)(dbase[symbol] + bits(s, dext[symbol]));
            if (s->bad || dist > s->outlen)
                return -1;
            while (len--)
                if (!put(s, s->out[s->outlen - dist]))
                    return -1;
        }
    } while (symbol != 256);
    return 0;
}

static int fixed(inf *s)
{
    static huff lencode, distcode;
    static int made;
    if (!made) {
        short lengths[288];
        int symbol;
        for (symbol = 0; symbol < 144; symbol++) lengths[symbol] = 8;
        for (; symbol < 256; symbol++) lengths[symbol] = 9;
        for (; symbol < 280; symbol++) lengths[symbol] = 7;
        for (; symbol < 288; symbol++) lengths[symbol] = 8;
        construct(&lencode, lengths, 288);
        for (symbol = 0; symbol < 30; symbol++) lengths[symbol] = 5;
        construct(&distcode, lengths, 30);
        made = 1;
    }
    return codes(s, &lencode, &distcode);
}

static int dynamic(inf *s)
{
    static const short order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    short lengths[320];
    huff lencode, distcode;
    int nlen, ndist, ncode, index, err;

    nlen = bits(s, 5) + 257;
    ndist = bits(s, 5) + 1;
    ncode = bits(s, 4) + 4;
    if (s->bad || nlen > 286 || ndist > 30)
        return -1;
    for (index = 0; index < ncode; index++)
        lengths[order[index]] = (short)bits(s, 3);
    for (; index < 19; index++)
        lengths[order[index]] = 0;
    if (construct(&lencode, lengths, 19) != 0)
        return -1;
    index = 0;
    while (index < nlen + ndist) {
        int symbol = decode(s, &lencode), len;
        if (symbol < 0)
            return -1;
        if (symbol < 16) {
            lengths[index++] = (short)symbol;
        } else {
            len = 0;
            if (symbol == 16) {
                if (index == 0)
                    return -1;
                len = lengths[index - 1];
                symbol = 3 + bits(s, 2);
            } else if (symbol == 17) {
                symbol = 3 + bits(s, 3);
            } else {
                symbol = 11 + bits(s, 7);
            }
            if (index + symbol > nlen + ndist)
                return -1;
            while (symbol--)
                lengths[index++] = (short)len;
        }
    }
    if (lengths[256] == 0)
        return -1;
    err = construct(&lencode, lengths, nlen);
    if (err < 0 || (err > 0 && nlen - lencode.count[0] != 1))
        return -1;
    err = construct(&distcode, lengths + nlen, ndist);
    if (err < 0 || (err > 0 && ndist - distcode.count[0] != 1))
        return -1;
    return codes(s, &lencode, &distcode);
}

unsigned char *ez2_inflate(const unsigned char *in, size_t n, size_t *out_n)
{
    inf s;
    int last, type, err;
    memset(&s, 0, sizeof s);
    s.in = in;
    s.inlen = n;
    do {
        last = bits(&s, 1);
        type = bits(&s, 2);
        if (s.bad)
            break;
        err = type == 0 ? stored(&s) : type == 1 ? fixed(&s) : type == 2 ? dynamic(&s) : -1;
        if (err || s.bad) {
            s.bad = 1;
            break;
        }
    } while (!last);
    if (s.bad) {
        free(s.out);
        return 0;
    }
    if (!s.out)
        s.out = (unsigned char *)malloc(1);
    *out_n = s.outlen;
    return s.out;
}

/* ---- writing ------------------------------------------------------------------ */

struct ez2_zip_w {
    FILE *f;
    unsigned char *dir;
    size_t dirlen, dircap;
    int entries, ok;
};

static void le16(unsigned char *p, unsigned v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); }
static void le32(unsigned char *p, unsigned long v)
{
    le16(p, (unsigned)(v & 0xffff));
    le16(p + 2, (unsigned)(v >> 16));
}
static unsigned rd16(const unsigned char *p) { return p[0] | (p[1] << 8); }
static unsigned long rd32(const unsigned char *p) { return rd16(p) | ((unsigned long)rd16(p + 2) << 16); }

ez2_zip_w *ez2_zip_create(const char *path)
{
    ez2_zip_w *z = (ez2_zip_w *)calloc(1, sizeof *z);
    if (!z)
        return 0;
    if (!(z->f = fopen(path, "wb"))) {
        free(z);
        return 0;
    }
    z->ok = 1;
    return z;
}

int ez2_zip_add(ez2_zip_w *z, const char *name, const void *data, size_t n)
{
    unsigned char h[46];
    size_t nl = strlen(name);
    unsigned long crc = ez2_crc32(data, n);
    long at = ftell(z->f);
    if (!z->ok || n > 0xffffffffUL || nl > 0xffff || at < 0)
        return z->ok = 0;
    /* the local header */
    memset(h, 0, 30);
    le32(h, 0x04034b50UL);
    le16(h + 4, 20);
    le16(h + 6, 0x0800);                 /* the names are UTF-8 */
    le32(h + 14, crc);
    le32(h + 18, (unsigned long)n);
    le32(h + 22, (unsigned long)n);
    le16(h + 26, (unsigned)nl);
    if (fwrite(h, 1, 30, z->f) != 30 || fwrite(name, 1, nl, z->f) != nl ||
        (n && fwrite(data, 1, n, z->f) != n))
        return z->ok = 0;
    /* its directory entry */
    if (z->dirlen + 46 + nl > z->dircap) {
        size_t cap = (z->dircap + 46 + nl) * 2;
        unsigned char *d = (unsigned char *)realloc(z->dir, cap);
        if (!d)
            return z->ok = 0;
        z->dir = d;
        z->dircap = cap;
    }
    memset(h, 0, 46);
    le32(h, 0x02014b50UL);
    le16(h + 4, 20);
    le16(h + 6, 20);
    le16(h + 8, 0x0800);
    le32(h + 16, crc);
    le32(h + 20, (unsigned long)n);
    le32(h + 24, (unsigned long)n);
    le16(h + 28, (unsigned)nl);
    le32(h + 42, (unsigned long)at);
    memcpy(z->dir + z->dirlen, h, 46);
    memcpy(z->dir + z->dirlen + 46, name, nl);
    z->dirlen += 46 + nl;
    z->entries++;
    return 1;
}

int ez2_zip_add_file(ez2_zip_w *z, const char *name, const char *file)
{
    size_t n = 0;
    unsigned char *b = ez2_file_read(file, &n);
    int ok = b && ez2_zip_add(z, name, b, n);
    free(b);
    if (!b)
        z->ok = 0;
    return ok;
}

int ez2_zip_close(ez2_zip_w *z)
{
    unsigned char e[22];
    long at;
    int ok;
    if (!z)
        return 0;
    at = ftell(z->f);
    memset(e, 0, sizeof e);
    le32(e, 0x06054b50UL);
    le16(e + 8, (unsigned)z->entries);
    le16(e + 10, (unsigned)z->entries);
    le32(e + 12, (unsigned long)z->dirlen);
    le32(e + 16, (unsigned long)at);
    ok = z->ok && at >= 0 && z->entries <= 0xffff &&
         fwrite(z->dir, 1, z->dirlen, z->f) == z->dirlen && fwrite(e, 1, sizeof e, z->f) == sizeof e;
    ok = (fclose(z->f) == 0) && ok;
    free(z->dir);
    free(z);
    return ok;
}

/* ---- reading ------------------------------------------------------------------ */

int ez2_zip_stored(const unsigned char *b, size_t n,
                   int (*fn)(const char *name, size_t len, const unsigned char *data,
                             size_t size, void *ctx), void *ctx)
{
    size_t eocd, p, at, size;
    unsigned entries, i, nl;

    if (n < 22)
        return 0;
    for (eocd = n - 22; rd32(b + eocd) != 0x06054b50UL; eocd--)
        if (eocd == 0 || n - eocd > 22 + 65535)
            return 0;
    entries = rd16(b + eocd + 10);
    p = rd32(b + eocd + 16);
    if (entries == 0xffff || p == 0xffffffffUL)
        return 0;                               /* Zip64 */
    for (i = 0; i < entries; i++) {
        const unsigned char *d = b + p;

        if (p > n || n - p < 46 || rd32(d) != 0x02014b50UL)
            return 0;
        nl = rd16(d + 28);
        size = rd32(d + 20);
        at = rd32(d + 42);
        if (n - p - 46 < nl || at > n || n - at < 30 || rd32(b + at) != 0x04034b50UL)
            return 0;
        p += 46 + nl + rd16(d + 30) + rd16(d + 32);
        if (nl == 0 || d[46 + nl - 1] == '/')
            continue;
        at += 30 + rd16(b + at + 26) + rd16(b + at + 28);
        if (rd16(d + 10) != 0 || (rd16(d + 8) & 1) || at > n || n - at < size)
            return 0;
        if (!fn((const char *)d + 46, nl, b + at, size, ctx))
            return 0;
    }
    return 1;
}

int ez2_zip_each(const char *path,
                 int (*fn)(const char *name, const unsigned char *data, size_t n, void *ctx),
                 void *ctx, char *err, size_t errn)
{
    size_t n = 0, eocd, p;
    unsigned char *b = ez2_file_read(path, &n);
    unsigned entries, i;
    int handed = 0;

    if (errn)
        err[0] = 0;
    if (!b) {
        snprintf(err, errn, "cannot read %s", path);
        return -1;
    }
    for (eocd = n >= 22 ? n - 22 : 0;; eocd--) {
        if (n >= 22 && rd32(b + eocd) == 0x06054b50UL)
            break;
        if (eocd == 0 || n < 22 || n - eocd > 22 + 65535) {
            snprintf(err, errn, "%s is not a zip", path);
            free(b);
            return -1;
        }
    }
    entries = rd16(b + eocd + 10);
    p = rd32(b + eocd + 16);
    if (entries == 0xffff || p == 0xffffffffUL) {
        snprintf(err, errn, "%s is a Zip64 archive - not read", path);
        free(b);
        return -1;
    }
    for (i = 0; i < entries; i++) {
        unsigned method, flags, nl, xl, cl, lnl, lxl;
        unsigned long csize, usize, crc, local;
        char name[1024];
        const unsigned char *data;
        unsigned char *owned = 0;
        size_t got;
        if (p + 46 > n || rd32(b + p) != 0x02014b50UL) {
            snprintf(err, errn, "%s: its directory is damaged", path);
            break;
        }
        flags = rd16(b + p + 8);
        method = rd16(b + p + 10);
        crc = rd32(b + p + 16);
        csize = rd32(b + p + 20);
        usize = rd32(b + p + 24);
        nl = rd16(b + p + 28);
        xl = rd16(b + p + 30);
        cl = rd16(b + p + 32);
        local = rd32(b + p + 42);
        if (p + 46 + nl > n) {
            snprintf(err, errn, "%s: its directory is damaged", path);
            break;
        }
        snprintf(name, sizeof name, "%.*s", (int)nl, (const char *)b + p + 46);
        p += 46 + nl + xl + cl;
        if (nl == 0 || name[nl - 1] == '/')
            continue;
        if (flags & 1) {
            snprintf(err, errn, "%s: %s is encrypted", path, name);
            break;
        }
        if (local + 30 > n || rd32(b + local) != 0x04034b50UL) {
            snprintf(err, errn, "%s: %s is damaged", path, name);
            break;
        }
        lnl = rd16(b + local + 26);
        lxl = rd16(b + local + 28);
        if (local + 30 + lnl + lxl + csize > n) {
            snprintf(err, errn, "%s: %s is cut short", path, name);
            break;
        }
        data = b + local + 30 + lnl + lxl;
        if (method == 0) {
            got = csize;
        } else if (method == 8) {
            owned = ez2_inflate(data, csize, &got);
            if (!owned) {
                snprintf(err, errn, "%s: %s does not inflate", path, name);
                break;
            }
            data = owned;
        } else {
            snprintf(err, errn, "%s: %s is packed with method %u (only stored and deflate are read)",
                     path, name, method);
            break;
        }
        if (got != usize || ez2_crc32(data, got) != crc) {
            snprintf(err, errn, "%s: %s fails its check", path, name);
            free(owned);
            break;
        }
        handed++;
        if (!fn(name, data, got, ctx)) {
            free(owned);
            break;
        }
        free(owned);
    }
    free(b);
    if (err[0])
        return -1;
    return handed;
}

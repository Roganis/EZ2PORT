/* espflash - see espflash.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "espflash.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum { FLASH_BEGIN = 0x02, FLASH_DATA = 0x03, SYNC = 0x08, WRITE_REG = 0x09, READ_REG = 0x0a,
       SPI_SET_PARAMS = 0x0b, SPI_ATTACH = 0x0d, READ_FLASH = 0x0e, FLASH_MD5 = 0x13 };
#define BLOCK  0x400                    /* what the ROM takes at a time */
#define SECTOR 0x1000u

/* the chip's registers (esptool's targets/esp32s3.py) */
#define WDT_CONFIG0  0x60008098u
#define WDT_PROTECT  0x600080b0u
#define WDT_KEY      0x50d83aa1u
#define SWD_CONF     0x600080b4u
#define SWD_PROTECT  0x600080b8u
#define SWD_KEY      0x8f1d312au
#define SWD_FEED     (1u << 31)
#define OPTION1      0x6000812cu        /* bit 0: stay in the loader */

static void put32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

static uint32_t get32(const unsigned char *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* ---- MD5, which is what the loader sums the flash with -------------------------- */

static void md5_block(uint32_t s[4], const unsigned char *p)
{
    static const unsigned char turn[4][4] = { { 7, 12, 17, 22 }, { 5, 9, 14, 20 }, { 4, 11, 16, 23 }, { 6, 10, 15, 21 } };
    static uint32_t k[64];
    uint32_t a = s[0], b = s[1], c = s[2], d = s[3];
    int i;

    if (!k[0])
        for (i = 0; i < 64; i++)
            k[i] = (uint32_t)(fabs(sin(i + 1.0)) * 4294967296.0);
    for (i = 0; i < 64; i++) {
        uint32_t f = i < 16 ? (b & c) | (~b & d) : i < 32 ? (d & b) | (~d & c) : i < 48 ? b ^ c ^ d : c ^ (b | ~d);
        int g = i < 16 ? i : i < 32 ? (5 * i + 1) & 15 : i < 48 ? (3 * i + 5) & 15 : (7 * i) & 15;
        int r = turn[i / 16][i & 3];

        f += a + k[i] + get32(p + g * 4);
        a = d;
        d = c;
        c = b;
        b += f << r | f >> (32 - r);
    }
    s[0] += a;
    s[1] += b;
    s[2] += c;
    s[3] += d;
}

void esp_md5_hex(const unsigned char *p, size_t n, char out[33])
{
    uint32_t s[4] = { 0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u };
    unsigned char end[128] = { 0 };
    size_t left = n % 64, i, tail = left < 56 ? 64 : 128;

    for (i = 0; i + 64 <= n; i += 64)
        md5_block(s, p + i);
    memcpy(end, p + n - left, left);
    end[left] = 0x80;
    put32(end + tail - 8, (uint32_t)(n << 3));
    put32(end + tail - 4, (uint32_t)((uint64_t)n >> 29));
    for (i = 0; i < tail; i += 64)
        md5_block(s, end + i);
    for (i = 0; i < 16; i++) {
        unsigned v = s[i / 4] >> (i % 4 * 8) & 0xff;

        out[i * 2] = "0123456789abcdef"[v >> 4];
        out[i * 2 + 1] = "0123456789abcdef"[v & 15];
    }
    out[32] = 0;
}

/* ---- the file ------------------------------------------------------------------- */

int esp_image_version(const unsigned char *b, size_t n, const char *name, const char **why)
{
    size_t at = 24, k;
    unsigned char sum = 0xef;
    char version[33];
    int i, v;

    *why = "it is not a program for the reader's chip";
    if (n < 0x120 || b[0] != 0xe9 || b[12] != 9 || b[13] != 0 || get32(b + 0x20) != 0xabcd5432u)
        return 0;
    *why = "it is another program";
    if (strncmp((const char *)b + 0x50, name, 32) != 0)
        return 0;
    *why = "it is damaged or cut short";
    for (i = 0; i < b[1]; i++) {
        size_t len;

        if (at + 8 > n)
            return 0;
        len = get32(b + at + 4);
        at += 8;
        if (len > n - at)
            return 0;
        for (k = 0; k < len; k++)
            sum ^= b[at + k];
        at += len;
    }
    at |= 15;                           /* the sum ends a line of 16 */
    if (at >= n || b[at] != sum || n != at + 1 + (b[23] ? 32 : 0))
        return 0;
    memcpy(version, b + 0x30, 32);
    version[32] = 0;
    v = atoi(version);
    *why = "it has no version";
    return v > 0 ? v : 0;
}

/* ---- the loader ------------------------------------------------------------------ */

typedef struct Loader {
    const esp_wire *w;
    unsigned char in[512];
    int have, at;
    int gone;
} Loader;

static int next_byte(Loader *l, double until)
{
    while (l->at >= l->have) {
        l->at = 0;
        l->have = l->w->read(l->w->ctx, l->in, sizeof l->in);
        if (l->have < 0) {
            l->have = 0;
            l->gone = 1;
            return -1;
        }
        if (!l->have && l->w->now() > until)
            return -1;
    }
    return l->in[l->at++];
}

/* A packet's length, -1 when none came. What is between packets is the log. */
static int packet(Loader *l, unsigned char *p, int max, double until)
{
    int n = 0, c, open = 0;

    while ((c = next_byte(l, until)) >= 0) {
        if (c == 0xc0) {
            if (open && n)
                return n;
            open = 1;
            n = 0;
            continue;
        }
        if (!open)
            continue;
        if (c == 0xdb) {
            c = next_byte(l, until);
            c = c == 0xdc ? 0xc0 : c == 0xdd ? 0xdb : -1;
            if (c < 0) {
                open = 0;
                continue;
            }
        }
        if (n < max)
            p[n++] = (unsigned char)c;
        else
            open = 0;
    }
    return -1;
}

/* One command. `out` gets `want` bytes of answer before its status, `value` the
 * number in its head. 1 = done. */
static int command(Loader *l, int op, const unsigned char *data, int n, uint32_t check,
                   double seconds, unsigned char *out, int want, uint32_t *value)
{
    unsigned char head[8], p[160], wire[2 * (BLOCK + 32) + 2];
    double until;
    int i, k, m = 0;

    head[0] = 0;
    head[1] = (unsigned char)op;
    head[2] = (unsigned char)n;
    head[3] = (unsigned char)(n >> 8);
    put32(head + 4, check);
    wire[m++] = 0xc0;
    for (i = 0; i < n + 8; i++) {
        unsigned char c = i < 8 ? head[i] : data[i - 8];

        if (c == 0xc0 || c == 0xdb) {
            wire[m++] = 0xdb;
            c = c == 0xc0 ? 0xdc : 0xdd;
        }
        wire[m++] = c;
    }
    wire[m++] = 0xc0;
    if (!l->w->write(l->w->ctx, wire, m))
        return 0;
    until = l->w->now() + seconds;
    while ((k = packet(l, p, sizeof p, until)) >= 0) {
        if (k < 10 || p[0] != 1 || p[1] != op)
            continue;
        if (k < 8 + want + 2 || p[8 + want] != 0)
            return 0;
        if (out)
            memcpy(out, p + 8, (size_t)want);
        if (value)
            *value = get32(p + 4);
        return 1;
    }
    return 0;
}

static int ask(Loader *l, int op, const uint32_t *v, int n, double seconds)
{
    unsigned char d[32];
    int i;

    for (i = 0; i < n; i++)
        put32(d + i * 4, v[i]);
    return command(l, op, d, n * 4, 0, seconds, 0, 0, 0);
}

static int set_reg(Loader *l, uint32_t reg, uint32_t value, uint32_t mask)
{
    const uint32_t v[4] = { reg, value, mask, 0 };

    return ask(l, WRITE_REG, v, 4, 3.0);
}

/* 64 bytes, the ROM's measure. */
static int read_flash(Loader *l, uint32_t at, unsigned char out[64])
{
    unsigned char d[8];

    put32(d, at);
    put32(d + 4, 64);
    return command(l, READ_FLASH, d, 8, 0, 3.0, out, 64, 0);
}

static int write_flash(Loader *l, uint32_t at, const unsigned char *p, size_t n, size_t done, size_t all)
{
    static unsigned char b[16 + BLOCK];
    const uint32_t blocks = (uint32_t)((n + BLOCK - 1) / BLOCK);
    const uint32_t begin[5] = { (uint32_t)n, blocks, BLOCK, at, 0 };
    uint32_t i;

    /* the ROM clears all of it before it answers */
    if (!ask(l, FLASH_BEGIN, begin, 5, 10.0 + 30.0 * (double)n / 1e6))
        return 0;
    for (i = 0; i < blocks; i++) {
        size_t from = (size_t)i * BLOCK, len = n - from < BLOCK ? n - from : BLOCK, k;
        uint32_t sum = 0xef;
        int tries = 3;

        put32(b, BLOCK);
        put32(b + 4, i);
        put32(b + 8, 0);
        put32(b + 12, 0);
        memset(b + 16, 0xff, BLOCK);
        memcpy(b + 16, p + from, len);
        for (k = 0; k < BLOCK; k++)
            sum ^= b[16 + k];
        while (!command(l, FLASH_DATA, b, 16 + BLOCK, sum, 3.0, 0, 0, 0))
            if (l->gone || --tries == 0)
                return 0;
        if (l->w->progress)
            l->w->progress((int)((done + from + len) * 99 / all));
    }
    return 1;
}

/* Into the loader, by esptool's sequence for this chip's own USB. */
static int enter(Loader *l)
{
    static const unsigned char hi[36] = { 7, 7, 0x12, 0x20 };
    const esp_wire *w = l->w;
    unsigned char d[36], drop[64];
    int round, i;
    double end;

    memset(d, 0x55, sizeof d);
    memcpy(d, hi, 4);
    for (round = 0; round < 4 && !l->gone; round++) {
        w->lines(w->ctx, 0, 0);
        w->nap(100);
        w->lines(w->ctx, 1, 0);
        w->nap(100);
        w->lines(w->ctx, 1, 1);         /* through 1,1 and not 0,0 */
        w->lines(w->ctx, 0, 1);
        w->nap(100);
        w->lines(w->ctx, 0, 0);
        w->nap(50 + 200 * round);
        for (i = 0; i < 5 && !l->gone; i++) {
            if (!command(l, SYNC, d, sizeof d, 0, 0.2, 0, 0, 0))
                continue;
            /* it answers that one eight times */
            for (end = w->now() + 0.2; w->now() < end;)
                if (w->read(w->ctx, drop, sizeof drop) < 0) {
                    l->gone = 1;
                    break;
                }
            l->have = l->at = 0;
            return !l->gone;
        }
    }
    return 0;
}

/* Out of it, and the reader's program starts. */
static void leave(Loader *l)
{
    const esp_wire *w = l->w;

    (void)set_reg(l, OPTION1, 0, 1);
    w->lines(w->ctx, 0, 1);
    w->nap(200);
    w->lines(w->ctx, 0, 0);
    w->nap(200);
}

int esp_write(const esp_wire *w, const unsigned char *image, size_t n, const char *name)
{
    static const uint32_t attach[2] = { 0, 0 };
    static const uint32_t chip[6] = { 0, 16u << 20, 0x10000, SECTOR, 256, 0xffff };
    Loader l;
    unsigned char b[64], sum[32], d[16];
    char want[33];
    uint32_t v = 0;
    int k, room = 0;

    memset(&l, 0, sizeof l);
    l.w = w;
    if (!enter(&l)) {
        w->lines(w->ctx, 0, 1);         /* whatever it is, as it was */
        w->nap(200);
        w->lines(w->ctx, 0, 0);
        return ESP_SILENT;
    }
    /* over USB the two watchdogs go on, and would stop it half way */
    put32(d, SWD_CONF);
    if (!set_reg(&l, WDT_PROTECT, WDT_KEY, ~0u) || !set_reg(&l, WDT_CONFIG0, 0, ~0u) ||
        !set_reg(&l, WDT_PROTECT, 0, ~0u) || !set_reg(&l, SWD_PROTECT, SWD_KEY, ~0u) ||
        !command(&l, READ_REG, d, 4, 0, 3.0, 0, 0, &v) || !set_reg(&l, SWD_CONF, v | SWD_FEED, ~0u) ||
        !set_reg(&l, SWD_PROTECT, 0, ~0u) || !ask(&l, SPI_ATTACH, attach, 2, 3.0) ||
        !ask(&l, SPI_SET_PARAMS, chip, 6, 3.0)) {
        leave(&l);
        return ESP_SILENT;
    }
    /* the table says there is room for a program there, and the one there is it */
    for (k = 0; k < 4; k++) {
        int i;

        if (!read_flash(&l, 0x8000 + (uint32_t)k * 64, b))
            break;
        for (i = 0; i < 64; i += 32)
            if (b[i] == 0xaa && b[i + 1] == 0x50 && b[i + 2] == 0 &&
                get32(b + i + 4) == ESP_APP_AT && get32(b + i + 8) >= n)
                room = 1;
    }
    if (!room || !read_flash(&l, ESP_APP_AT + 0x50, b) || strncmp((const char *)b, name, 32) != 0) {
        leave(&l);
        return ESP_STRANGER;
    }
    put32(d, ESP_APP_AT);
    put32(d + 4, (uint32_t)n);
    put32(d + 8, 0);
    put32(d + 12, 0);
    esp_md5_hex(image, n, want);
    if (n <= SECTOR ||
        !write_flash(&l, ESP_APP_AT + SECTOR, image + SECTOR, n - SECTOR, 0, n) ||
        !write_flash(&l, ESP_APP_AT, image, SECTOR, n - SECTOR, n) ||
        !command(&l, FLASH_MD5, d, 16, 0, 10.0 + 8.0 * (double)n / 1e6, sum, 32, 0) ||
        memcmp(sum, want, 32) != 0) {
        leave(&l);
        return ESP_FAILED;
    }
    leave(&l);
    return ESP_OK_;
}

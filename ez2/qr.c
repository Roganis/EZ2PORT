/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE, and qr.h. The card reader's has the same
 * (reader/main/qr.cpp): a program of its own, that nothing here is linked into. */
#include "qr.h"

#include <string.h>

#define QR_SIDE EZ2_QR_SIDE

#define DATA 108                             /* bytes: text and filling, */
#define ECC  26                              /* and what mends them */

static uint64_t s_set[QR_SIDE], s_fixed[QR_SIDE];        /* black; not for the text */

static void put(int x, int y, int black)
{
    if (x < 0 || y < 0 || x >= QR_SIDE || y >= QR_SIDE) return;
    s_fixed[y] |= 1ull << x;
    if (black) s_set[y] |= 1ull << x; else s_set[y] &= ~(1ull << x);
}

static uint8_t times(uint8_t a, uint8_t b)   /* in the field of 256, over 0x11D */
{
    int r = 0;
    for (int i = 7; i >= 0; i--) {
        r = r << 1 ^ (r >> 7) * 0x11D;
        r ^= (b >> i & 1) * a;
    }
    return (uint8_t)r;
}

static void mend(const uint8_t *d, uint8_t *ecc)
{
    uint8_t by[ECC] = { 0 }, root = 1;
    by[ECC - 1] = 1;
    for (int i = 0; i < ECC; i++) {          /* the product of (x - 2^i) */
        for (int k = 0; k < ECC; k++) {
            by[k] = times(by[k], root);
            if (k + 1 < ECC) by[k] ^= by[k + 1];
        }
        root = times(root, 2);
    }
    memset(ecc, 0, ECC);
    for (int i = 0; i < DATA; i++) {
        const uint8_t f = d[i] ^ ecc[0];
        memmove(ecc, ecc + 1, ECC - 1);
        ecc[ECC - 1] = 0;
        for (int k = 0; k < ECC; k++) ecc[k] ^= times(by[k], f);
    }
}

static void finder(int cx, int cy)
{
    for (int y = -4; y <= 4; y++) {
        for (int x = -4; x <= 4; x++) {
            const int ax = x < 0 ? -x : x, ay = y < 0 ? -y : y, d = ax > ay ? ax : ay;
            put(cx + x, cy + y, d != 2 && d != 4);
        }
    }
}

static void format(int mask)
{
    const int level = 1 << 3 | mask;         /* L */
    int rem = level;
    for (int i = 0; i < 10; i++) rem = rem << 1 ^ (rem >> 9) * 0x537;
    const int bits = (level << 10 | rem) ^ 0x5412;

    for (int i = 0; i <= 5; i++) put(8, i, bits >> (i) & 1);
    put(8, 7, bits >> (6) & 1); put(8, 8, bits >> (7) & 1); put(7, 8, bits >> (8) & 1);
    for (int i = 9; i < 15; i++) put(14 - i, 8, bits >> (i) & 1);
    for (int i = 0; i < 8; i++) put(QR_SIDE - 1 - i, 8, bits >> (i) & 1);
    for (int i = 8; i < 15; i++) put(8, QR_SIDE - 15 + i, bits >> (i) & 1);
    put(8, QR_SIDE - 8, 1);
}

static int flips(int mask, int x, int y)
{
    switch (mask) {
    case 0: return (x + y) % 2 == 0;
    case 1: return y % 2 == 0;
    case 2: return x % 3 == 0;
    case 3: return (x + y) % 3 == 0;
    case 4: return (x / 3 + y / 2) % 2 == 0;
    case 5: return x * y % 2 + x * y % 3 == 0;
    case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
    default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
    }
}

static int at(int x, int y) { return (int)(s_set[y] >> x & 1); }

static void mask_with(int mask)
{
    for (int y = 0; y < QR_SIDE; y++)
        for (int x = 0; x < QR_SIDE; x++)
            if (!(s_fixed[y] >> x & 1) && flips(mask, x, y)) s_set[y] ^= 1ull << x;
}

/* Long runs, squares, and too much of one colour make it hard to read. */
static int ugly(void)
{
    int sum = 0, black = 0;
    for (int way = 0; way < 2; way++) {
        for (int a = 0; a < QR_SIDE; a++) {
            int run = 0, was = -1;
            for (int b = 0; b < QR_SIDE; b++) {
                const int v = way ? at(a, b) : at(b, a);
                run = v == was ? run + 1 : 1;
                was = v;
                sum += run == 5 ? 3 : run > 5;
            }
        }
    }
    for (int y = 0; y < QR_SIDE; y++) {
        for (int x = 0; x < QR_SIDE; x++) {
            black += at(x, y);
            if (x && y && at(x, y) == at(x - 1, y) && at(x, y) == at(x, y - 1) && at(x, y) == at(x - 1, y - 1)) sum += 3;
        }
    }
    const int off = black * 20 - QR_SIDE * QR_SIDE * 10;
    return sum + (off < 0 ? -off : off) / (QR_SIDE * QR_SIDE) * 10;
}

int ez2_qr_make(const char *text, uint64_t rows[QR_SIDE])
{
    const size_t n = strlen(text);
    uint8_t all[DATA + ECC];
    int k = 0;

    if (n > EZ2_QR_TEXT) return 0;
    /* bytes (4), how many, the text, an end (0): all half a byte late */
    all[k++] = (uint8_t)(0x40 | n >> 4);
    uint8_t half = (uint8_t)(n << 4);
    for (size_t i = 0; i < n; i++) {
        all[k++] = (uint8_t)(half | (uint8_t)text[i] >> 4);
        half = (uint8_t)(text[i] << 4);
    }
    all[k++] = half;
    for (uint8_t fill = 0xEC; k < DATA; fill ^= 0xEC ^ 0x11) all[k++] = fill;
    mend(all, all + DATA);

    memset(s_set, 0, sizeof s_set);
    memset(s_fixed, 0, sizeof s_fixed);
    for (int i = 0; i < QR_SIDE; i++) { put(6, i, i % 2 == 0); put(i, 6, i % 2 == 0); }
    finder(3, 3); finder(QR_SIDE - 4, 3); finder(3, QR_SIDE - 4);
    for (int y = -2; y <= 2; y++)
        for (int x = -2; x <= 2; x++) put(30 + x, 30 + y, x == -2 || x == 2 || y == -2 || y == 2 || (!x && !y));
    format(0);

    int i = 0;
    for (int right = QR_SIDE - 1; right >= 1; right -= 2) {          /* in pairs of columns, up and down */
        if (right == 6) right = 5;
        for (int v = 0; v < QR_SIDE; v++) {
            const int y = (right + 1) & 2 ? v : QR_SIDE - 1 - v;
            for (int k = 0; k < 2; k++) {
                const int x = right - k;
                if (s_fixed[y] >> x & 1 || i >= (int)sizeof all * 8) continue;
                if (all[i >> 3] >> (7 - (i & 7)) & 1) s_set[y] |= 1ull << x;
                i++;
            }
        }
    }
    int best = 0, least = 1 << 30;
    for (int m = 0; m < 8; m++) {
        format(m);
        mask_with(m);
        const int u = ugly();
        if (u < least) { least = u; best = m; }
        mask_with(m);
    }
    format(best);
    mask_with(best);
    memcpy(rows, s_set, sizeof s_set);
    return 1;
}

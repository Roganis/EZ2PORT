/* The phone code. See totp.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#ifdef _WIN32
#define _CRT_RAND_S
#endif
#include "totp.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char kLetters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";

/* SHA-1 (FIPS 180-4) of less than 120 bytes: two blocks at most. */
static void sha1(const uint8_t *p, size_t n, uint8_t out[20])
{
    uint32_t h[5] = { 0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u };
    uint8_t m[128] = { 0 };
    const size_t all = n + 9 <= 64 ? 64 : 128;
    size_t b;
    int i;

    memcpy(m, p, n);
    m[n] = 0x80;
    for (i = 0; i < 4; i++)
        m[all - 1 - (size_t)i] = (uint8_t)((n * 8) >> (8 * i));
    for (b = 0; b < all; b += 64) {
        uint32_t w[80], v[5];

        for (i = 0; i < 16; i++)
            w[i] = (uint32_t)m[b + 4 * (size_t)i] << 24 | (uint32_t)m[b + 4 * (size_t)i + 1] << 16 |
                   (uint32_t)m[b + 4 * (size_t)i + 2] << 8 | m[b + 4 * (size_t)i + 3];
        for (; i < 80; i++) {
            const uint32_t x = w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16];

            w[i] = x << 1 | x >> 31;
        }
        memcpy(v, h, sizeof v);
        for (i = 0; i < 80; i++) {
            const uint32_t f = i < 20 ? (v[1] & v[2]) | (~v[1] & v[3])
                             : i >= 40 && i < 60 ? (v[1] & v[2]) | (v[1] & v[3]) | (v[2] & v[3]) : v[1] ^ v[2] ^ v[3];
            const uint32_t k = i < 20 ? 0x5A827999u : i < 40 ? 0x6ED9EBA1u : i < 60 ? 0x8F1BBCDCu : 0xCA62C1D6u;
            const uint32_t t = (v[0] << 5 | v[0] >> 27) + f + v[4] + k + w[i];

            v[4] = v[3];
            v[3] = v[2];
            v[2] = v[1] << 30 | v[1] >> 2;
            v[1] = v[0];
            v[0] = t;
        }
        for (i = 0; i < 5; i++)
            h[i] += v[i];
    }
    for (i = 0; i < 20; i++)
        out[i] = (uint8_t)(h[i / 4] >> (24 - 8 * (i % 4)));
}

static int key_of(const char *secret, uint8_t key[20])
{
    uint32_t bits = 0;
    int have = 0, n = 0, i;

    if (strlen(secret) != EZ2_TOTP_SECRET)
        return 0;
    for (i = 0; i < EZ2_TOTP_SECRET; i++) {
        const char *at = strchr(kLetters, secret[i]);

        if (!at)
            return 0;
        bits = bits << 5 | (uint32_t)(at - kLetters);
        if ((have += 5) >= 8)
            key[n++] = (uint8_t)(bits >> (have -= 8));
    }
    return 1;
}

static long code_of(const uint8_t key[20], long long step)
{
    uint8_t m[64 + 20], h[20];
    int i, at;

    memset(m, 0x36, 64);
    for (i = 0; i < 20; i++)
        m[i] ^= key[i];
    for (i = 0; i < 8; i++)
        m[64 + i] = (uint8_t)((unsigned long long)step >> (56 - 8 * i));
    sha1(m, 72, h);
    memset(m, 0x5C, 64);
    for (i = 0; i < 20; i++)
        m[i] ^= key[i];
    memcpy(m + 64, h, 20);
    sha1(m, 84, h);
    at = h[19] & 15;
    return (long)(((uint32_t)(h[at] & 0x7F) << 24 | (uint32_t)h[at + 1] << 16 | (uint32_t)h[at + 2] << 8 | h[at + 3]) % 1000000u);
}

int ez2_totp_secret(char out[EZ2_TOTP_SECRET + 1])
{
    uint8_t b[EZ2_TOTP_SECRET];
    int i;

#ifdef _WIN32
    for (i = 0; i < EZ2_TOTP_SECRET; i++) {
        unsigned v;

        if (rand_s(&v) != 0)
            return 0;
        b[i] = (uint8_t)v;
    }
#else
    FILE *f = fopen("/dev/urandom", "rb");
    const size_t got = f ? fread(b, 1, sizeof b, f) : 0;

    if (f)
        fclose(f);
    if (got != sizeof b)
        return 0;
#endif
    for (i = 0; i < EZ2_TOTP_SECRET; i++)
        out[i] = kLetters[b[i] & 31];
    out[i] = 0;
    return 1;
}

int ez2_totp_code(const char *secret, long long step, char out[7])
{
    uint8_t key[20];

    out[0] = 0;
    if (!key_of(secret, key))
        return 0;
    snprintf(out, 7, "%06ld", code_of(key, step) % 1000000);
    return 1;
}

int ez2_totp_digits(const char *code)
{
    return code && strlen(code) == 6 && strspn(code, "0123456789") == 6;
}

int ez2_totp_near(const char *secret, const char *code, long long step, int skew, int *at)
{
    static const int kBy[3] = { 0, -1, 1 };
    uint8_t key[20];
    int i;

    if (!ez2_totp_digits(code) || !key_of(secret, key))
        return 0;
    for (i = 0; i < 3; i++)
        if (code_of(key, step + skew + kBy[i]) == atol(code)) {
            *at = skew + kBy[i];
            return 1;
        }
    return 0;
}

int ez2_totp_far(const char *secret, const char *code, long long step, int *at)
{
    uint8_t key[20];
    long want;
    int i, k;

    if (!ez2_totp_digits(code) || !key_of(secret, key))
        return 0;
    want = atol(code);
    for (i = 0; i <= 120; i++)                  /* an hour */
        for (k = -1; k <= 1; k += 2)
            if (code_of(key, step + k * i) == want) {
                *at = k * i;
                return 1;
            }
    for (i = -28; i <= 28; i++)                 /* the time zones, by their half hours, and two minutes */
        for (k = -4; k <= 4; k++)
            if (code_of(key, step + i * 60 + k) == want) {
                *at = i * 60 + k;
                return 1;
            }
    return 0;
}

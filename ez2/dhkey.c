/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE, and dhkey.h.
 *
 * Numbers are 64 words of 32 bits, the lowest first, multiplied as Montgomery has it. */
#include "dhkey.h"

#include <stdint.h>
#include <string.h>

#define N 64

static const char kPrime[] =
    "ffffffffffffffffc90fdaa22168c234c4c6628b80dc1cd129024e088a67cc74"
    "020bbea63b139b22514a08798e3404ddef9519b3cd3a431b302b0a6df25f1437"
    "4fe1356d6d51c245e485b576625e7ec6f44c42e9a637ed6b0bff5cb6f406b7ed"
    "ee386bfb5a899fa5ae9f24117c4b1fe649286651ece45b3dc2007cb8a163bf05"
    "98da48361c55d39a69163fa8fd24cf5f83655d23dca3ad961c62f356208552bb"
    "9ed529077096966d670c354e4abc9804f1746c08ca18217c32905e462e36ce3b"
    "e39e772c180e86039b2783a2ec07a28fb5c55df06f4c52c9de2bcbf695581718"
    "3995497cea956ae515d2261898fa051015728e5a8aacaa68ffffffffffffffff";

static int read_hex(const char *s, uint32_t a[N])
{
    int i;

    memset(a, 0, N * sizeof a[0]);
    if (strlen(s) != EZ2_DH_HEX || strspn(s, "0123456789abcdef") != EZ2_DH_HEX)
        return 0;
    for (i = 0; i < EZ2_DH_HEX; i++) {
        const int at = EZ2_DH_HEX - 1 - i;

        a[at / 8] |= (uint32_t)(s[i] <= '9' ? s[i] - '0' : s[i] - 'a' + 10) << (at % 8 * 4);
    }
    return 1;
}

static void write_hex(const uint32_t a[N], char out[EZ2_DH_HEX + 1])
{
    int i;

    for (i = 0; i < EZ2_DH_HEX; i++) {
        const int at = EZ2_DH_HEX - 1 - i;

        out[i] = "0123456789abcdef"[a[at / 8] >> (at % 8 * 4) & 15];
    }
    out[i] = 0;
}

static int below(const uint32_t a[N], const uint32_t b[N])
{
    int i;

    for (i = N - 1; i >= 0; i--)
        if (a[i] != b[i])
            return a[i] < b[i];
    return 0;
}

static void less(uint32_t a[N], const uint32_t b[N])
{
    uint64_t borrow = 0;
    int i;

    for (i = 0; i < N; i++) {
        const uint64_t v = (uint64_t)a[i] - b[i] - borrow;

        a[i] = (uint32_t)v;
        borrow = v >> 63;
    }
}

/* out = a b / 2^2048 mod p; `inv` is -1/p mod 2^32, which is 1: p ends in ones. */
static void times(const uint32_t a[N], const uint32_t b[N], const uint32_t p[N], uint32_t out[N])
{
    uint32_t t[N + 2] = { 0 };
    int i, k;

    for (i = 0; i < N; i++) {
        uint64_t c = 0;
        uint32_t m;

        for (k = 0; k < N; k++) {
            c += (uint64_t)a[k] * b[i] + t[k];
            t[k] = (uint32_t)c;
            c >>= 32;
        }
        c += t[N];
        t[N] = (uint32_t)c;
        t[N + 1] = (uint32_t)(c >> 32);
        m = t[0];
        c = ((uint64_t)m * p[0] + t[0]) >> 32;
        for (k = 1; k < N; k++) {
            c += (uint64_t)m * p[k] + t[k];
            t[k - 1] = (uint32_t)c;
            c >>= 32;
        }
        c += t[N];
        t[N - 1] = (uint32_t)c;
        t[N] = t[N + 1] + (uint32_t)(c >> 32);
    }
    if (t[N] || !below(t, p))
        less(t, p);
    memcpy(out, t, N * sizeof out[0]);
}

static void power(const uint32_t base[N], const unsigned char e[32], char out[EZ2_DH_HEX + 1])
{
    uint32_t p[N], r[N] = { 0 }, x[N], one[N] = { 1 };
    int i;

    read_hex(kPrime, p);
    /* 2^4096 mod p, by doubling */
    r[0] = 1;
    for (i = 0; i < 2 * 32 * N; i++) {
        const uint32_t high = r[N - 1] >> 31;
        int k;

        for (k = N - 1; k > 0; k--)
            r[k] = r[k] << 1 | r[k - 1] >> 31;
        r[0] <<= 1;
        if (high || !below(r, p))
            less(r, p);
    }
    times(base, r, p, x);
    times(one, r, p, r);
    for (i = 0; i < 256; i++) {
        times(r, r, p, r);
        if (e[i / 8] >> (7 - i % 8) & 1)
            times(r, x, p, r);
    }
    times(r, one, p, r);
    write_hex(r, out);
}

void ez2_dh_public(const unsigned char mine[32], char out[EZ2_DH_HEX + 1])
{
    const uint32_t two[N] = { 2 };

    power(two, mine, out);
}

int ez2_dh_shared(const unsigned char mine[32], const char *theirs, char out[EZ2_DH_HEX + 1])
{
    uint32_t a[N], p[N];
    const uint32_t two[N] = { 2 }, one[N] = { 1 };

    out[0] = 0;
    read_hex(kPrime, p);
    less(p, one);
    if (!read_hex(theirs, a) || below(a, two) || !below(a, p))
        return 0;
    power(a, mine, out);
    return 1;
}

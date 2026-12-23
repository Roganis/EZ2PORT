/* A newer release. See update.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "update.h"

#include "file.h"
#include "json.h"
#include "zip.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- the release ----------------------------------------------------------- */

int ez2_update_parse(const char *json, size_t n, const char *ending,
                     const char *from, ez2_update *u, char *err, size_t errn)
{
    const char *why = 0, *tag;
    ez2_json *root = ez2_json_parse(json, n, &why);
    const ez2_json *a;
    char want[96];
    int ok = 0, i;

    memset(u, 0, sizeof *u);
    snprintf(err, errn, "GitHub's answer makes no sense");
    tag = root ? ez2_json_str(root, "tag_name", 0) : 0;
    if (!tag || tag[0] != 'b' || strlen(tag) > 8 || (u->build = atoi(tag + 1)) <= 0)
        goto out;
    snprintf(want, sizeof want, "EZ2PORT-b%d%s", u->build, ending);
    snprintf(err, errn, "b%d has no download for this system", u->build);
    a = ez2_json_get(root, "assets");
    for (a = a ? a->first : 0; a; a = a->next) {
        const char *name = ez2_json_str(a, "name", ""), *url, *sum;

        if (strcmp(name, want) != 0)
            continue;
        url = ez2_json_str(a, "browser_download_url", "");
        sum = ez2_json_str(a, "digest", "");
        u->size = ez2_json_num(a, "size", 0.0);
        if (strncmp(url, from, strlen(from)) != 0 || strlen(url) >= sizeof u->url) {
            snprintf(err, errn, "b%d's download is not where it should be", u->build);
            break;
        }
        if (strncmp(sum, "sha256:", 7) != 0 || strlen(sum) != 7 + 64) {
            snprintf(err, errn, "b%d's download has no checksum", u->build);
            break;
        }
        snprintf(u->url, sizeof u->url, "%s", url);
        for (i = 0; i < 64; i++)
            u->sha256[i] = (char)tolower((unsigned char)sum[7 + i]);
        err[0] = 0;
        ok = 1;
        break;
    }
out:
    ez2_json_free(root);
    return ok;
}

int ez2_update_name_ok(const char *name)
{
    static const char *const kNot[] = { "ez2port", "sound", "system", "bg", "video" };
    char low[256];
    size_t i, k, n = strlen(name);
    const char *p;

    if (n == 0 || n >= sizeof low || name[0] == '/')
        return 0;
    for (i = 0; i <= n; i++) {
        unsigned char c = (unsigned char)name[i];

        if (i < n && (c < 0x20 || strchr("\\:*?\"<>|", c)))
            return 0;
        low[i] = (char)tolower(c);
    }
    for (p = low; p; p = strchr(p, '/')) {      /* no empty, "." or ".." part */
        if (*p == '/')
            p++;
        if (*p == 0 || *p == '/' || *p == '.')
            return 0;
    }
    if (strncmp(low, "ez2ac", 5) == 0)
        return 0;
    for (i = 0; i < sizeof kNot / sizeof kNot[0]; i++) {
        k = strlen(kNot[i]);
        if (strncmp(low, kNot[i], k) == 0 && (low[k] == '/' || low[k] == 0))
            return 0;
    }
    return 1;
}

/* ---- .tar.gz --------------------------------------------------------------- */

static size_t octal(const unsigned char *p, int n)
{
    size_t v = 0;

    while (n > 0 && *p == ' ')
        p++, n--;
    for (; n > 0 && *p >= '0' && *p <= '7'; p++, n--)
        v = v * 8 + (size_t)(*p - '0');
    return v;
}

static int tar_each(const unsigned char *b, size_t n,
                    int (*fn)(const char *, const unsigned char *, size_t, void *),
                    void *ctx, char *err, size_t errn)
{
    size_t at = 0;
    int handed = 0;

    while (at + 512 <= n && b[at]) {
        const unsigned char *h = b + at;
        size_t size = octal(h + 124, 12);
        char name[260];

        if (memcmp(h + 257, "ustar", 5) != 0 || size > n - at - 512) {
            snprintf(err, errn, "the archive is damaged");
            return -1;
        }
        if (h[345])
            snprintf(name, sizeof name, "%.155s/%.100s", (const char *)h + 345, (const char *)h);
        else
            snprintf(name, sizeof name, "%.100s", (const char *)h);
        /* a file; not a folder, a link or a pax record of its times */
        if (h[156] == '0' || h[156] == 0) {
            handed++;
            if (!fn(name, h + 512, size, ctx))
                break;
        }
        at += 512 + (size + 511) / 512 * 512;
    }
    return handed;
}

int ez2_update_each(const char *path,
                    int (*fn)(const char *name, const unsigned char *data,
                              size_t n, void *ctx),
                    void *ctx, char *err, size_t errn)
{
    size_t n = 0, at = 10, un = 0;
    unsigned char *b, *tar = 0;
    int flags, got = -1;

    err[0] = 0;
    b = ez2_file_read(path, &n);
    if (b && n > 4 && memcmp(b, "PK\3\4", 4) == 0) {
        free(b);
        return ez2_zip_each(path, fn, ctx, err, errn);
    }
    snprintf(err, errn, "the archive is damaged");
    if (b && n > 18 && b[0] == 0x1f && b[1] == 0x8b && b[2] == 8) {
        flags = b[3];
        if (flags & 4)
            at += 2 + (size_t)(b[10] | b[11] << 8);
        if (flags & 8) {                        /* the file's own name */
            while (at < n && b[at])
                at++;
            at++;
        }
        if (!(flags & ~(1 | 4 | 8)) && at + 8 < n)
            tar = ez2_inflate(b + at, n - at - 8, &un);
        if (tar && ez2_crc32(tar, un) ==
                       ((unsigned long)b[n - 8] | (unsigned long)b[n - 7] << 8 |
                        (unsigned long)b[n - 6] << 16 | (unsigned long)b[n - 5] << 24)) {
            err[0] = 0;
            got = tar_each(tar, un, fn, ctx, err, errn);
        }
    }
    free(tar);
    free(b);
    return got;
}

/* ---- SHA-256 (FIPS 180-4) --------------------------------------------------- */

static uint32_t ror(uint32_t v, int n) { return v >> n | v << (32 - n); }

static void block(uint32_t h[8], const unsigned char *p)
{
    static const uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1,
        0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
        0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
        0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
        0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
        0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
        0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
        0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
        0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };
    uint32_t w[64], v[8], a, b;
    int i;

    for (i = 0; i < 16; i++, p += 4)
        w[i] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
    for (; i < 64; i++)
        w[i] = w[i - 16] + w[i - 7] +
               (ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ w[i - 15] >> 3) +
               (ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ w[i - 2] >> 10);
    memcpy(v, h, sizeof v);
    for (i = 0; i < 64; i++) {
        a = v[7] + (ror(v[4], 6) ^ ror(v[4], 11) ^ ror(v[4], 25)) +
            ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
        b = (ror(v[0], 2) ^ ror(v[0], 13) ^ ror(v[0], 22)) +
            ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
        memmove(v + 1, v, 7 * sizeof v[0]);
        v[4] += a;
        v[0] = a + b;
    }
    for (i = 0; i < 8; i++)
        h[i] += v[i];
}

void ez2_sha256_hex(const void *data, size_t n, char out[65])
{
    uint32_t h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                      0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    const unsigned char *p = (const unsigned char *)data;
    unsigned char tail[128] = { 0 };
    size_t left = n, tn;
    int i;

    for (; left >= 64; left -= 64, p += 64)
        block(h, p);
    if (left)
        memcpy(tail, p, left);
    tail[left] = 0x80;
    tn = left < 56 ? 64 : 128;
    for (i = 0; i < 8; i++)
        tail[tn - 1 - (size_t)i] = (unsigned char)((uint64_t)n * 8 >> (8 * i));
    block(h, tail);
    if (tn == 128)
        block(h, tail + 64);
    for (i = 0; i < 8; i++)
        snprintf(out + 8 * i, 9, "%08x", (unsigned)h[i]);
}

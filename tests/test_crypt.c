/* Golden-file and round-trip tests for the EZ2AC cipher.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * This test uses a SYNTHETIC key table generated below, not the game's. That
 * keeps it self-contained and committable: no byte of the original executable
 * is needed to run it, and the golden file it checks against was produced from
 * inputs that live entirely in this repository.
 *
 * The game's real tables are exercised by test_oracle.c, which skips itself
 * when the game is not present.
 *
 *   test_crypt                 run the checks
 *   test_crypt --write-golden  regenerate tests/golden/synthetic.bin
 *                              (only ever legitimate when the CIPHER changed
 *                               on purpose - otherwise you are hiding a bug)
 */
#include "../ez2/crypt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PLAIN_LEN 1501   /* > 512 so the key counter wraps; odd so the tail is short */

static int failures = 0;

static void check(int cond, const char *what)
{
    if (!cond) {
        printf("FAIL: %s\n", what);
        failures++;
    } else {
        printf("ok:   %s\n", what);
    }
}

/* A documented LCG (Numerical Recipes' constants) so both the table and the
 * plaintext are reproducible anywhere, with no data from the game. */
static unsigned lcg_state;
static unsigned char lcg_byte(void)
{
    lcg_state = lcg_state * 1664525u + 1013904223u;
    return (unsigned char)(lcg_state >> 24);
}

static void make_table(ez2_keytable *k)
{
    int i;
    lcg_state = 0x45325541u;   /* "EZ2AC"-ish; any fixed seed would do */
    for (i = 0; i < EZ2_KEYTABLE_SIZE; i++)
        k->t[i] = lcg_byte();
}

static void make_plaintext(unsigned char *p, size_t n)
{
    /* A readable head so a hexdump of the golden is recognisable, then random
     * bytes covering 0x00 and 0xff. */
    static const char head[] =
        "\"Window Width\" = 640\r\n\"UseIOCard\" = 1\r\n\"TotalCoin\" = 147\r\n";
    size_t h = sizeof head - 1;
    size_t i;

    memcpy(p, head, h);
    lcg_state = 0x1a2b3c4du;
    for (i = h; i < n; i++)
        p[i] = lcg_byte();
}

/* The golden is stored as hex text, not a binary blob. Two reasons: the repo's
 * root .gitignore excludes *.bin (a decomp-side rule that stops raw .text
 * dumps being committed), and a reviewer can see at a glance that this file is
 * synthetic rather than something extracted from the game. */
static int hex_nibble(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static unsigned char *read_hex(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    unsigned char *b;
    size_t cap = 4096, len = 0;
    int c, hi = -1;

    if (!f)
        return 0;
    b = (unsigned char *)malloc(cap);
    if (!b) { fclose(f); return 0; }

    while ((c = fgetc(f)) != EOF) {
        int v;
        if (c == '#') {                       /* comment to end of line */
            while ((c = fgetc(f)) != EOF && c != '\n')
                ;
            continue;
        }
        v = hex_nibble(c);
        if (v < 0)
            continue;                         /* whitespace and separators */
        if (hi < 0) {
            hi = v;
            continue;
        }
        if (len == cap) {
            unsigned char *nb = (unsigned char *)realloc(b, cap * 2);
            if (!nb) { free(b); fclose(f); return 0; }
            b = nb;
            cap *= 2;
        }
        b[len++] = (unsigned char)((hi << 4) | v);
        hi = -1;
    }
    fclose(f);
    *n = len;
    return b;
}

static int write_hex(const char *path, const unsigned char *p, size_t n,
                     const char *banner)
{
    FILE *f = fopen(path, "wb");
    size_t i;

    if (!f)
        return -1;
    fputs(banner, f);
    for (i = 0; i < n; i++)
        fprintf(f, "%02x%s", p[i], (i % 32 == 31 || i + 1 == n) ? "\n" : "");
    return fclose(f);
}

/* Round-trip at every length that can hit a different branch of the block
 * splitter: the short tail, the 8-block, the 16-block, and a 16-block that is
 * itself truncated by EOF. */
static void test_roundtrip(const ez2_keytable *key)
{
    unsigned char plain[600], cipher[600], back[600];
    size_t n;
    int bad = 0;

    for (n = 0; n <= 600; n++) {
        size_t i;
        lcg_state = (unsigned)(0x9e3779b9u ^ n);
        for (i = 0; i < n; i++)
            plain[i] = lcg_byte();

        ez2_encrypt(plain, n, cipher, key);
        ez2_decrypt(cipher, n, back, key);
        if (n && memcmp(plain, back, n) != 0) {
            printf("      round-trip broken at length %zu\n", n);
            bad++;
            if (bad > 3)
                break;
        }
    }
    check(bad == 0, "encrypt/decrypt round-trip for every length 0..600");
}

/* The cipher must not be a pure XOR/stream: identical plaintext blocks at
 * different offsets must produce different ciphertext, or a regression that
 * dropped the block reversal would still round-trip and pass silently. */
static void test_positional(const ez2_keytable *key)
{
    unsigned char plain[64], cipher[64];
    size_t i;

    for (i = 0; i < sizeof plain; i++)
        plain[i] = 'A';
    ez2_encrypt(plain, sizeof plain, cipher, key);
    check(memcmp(cipher, cipher + 8, 8) != 0,
          "constant plaintext yields position-dependent ciphertext");
}

int main(int argc, char **argv)
{
    const char *golden_path = (argc > 2) ? argv[2] : "golden/synthetic.hex";
    ez2_keytable key;
    unsigned char plain[PLAIN_LEN];
    unsigned char cipher[PLAIN_LEN];
    unsigned char back[PLAIN_LEN];

    make_table(&key);
    make_plaintext(plain, PLAIN_LEN);
    ez2_encrypt(plain, PLAIN_LEN, cipher, &key);

    if (argc > 1 && strcmp(argv[1], "--write-golden") == 0) {
        static const char banner[] =
            "# EZ2AC cipher golden vector - SYNTHETIC, generated by test_crypt.c.\n"
            "# Nothing here comes from the game: the key table and the plaintext\n"
            "# are both produced by the LCG in that file. Regenerate only when the\n"
            "# cipher changes on purpose (test_crypt --write-golden).\n"
            "# ez2_encrypt(make_plaintext(1501), make_table()), hex, 32 bytes/line.\n";
        if (write_hex(golden_path, cipher, PLAIN_LEN, banner) != 0) {
            fprintf(stderr, "cannot write %s\n", golden_path);
            return 1;
        }
        fprintf(stderr, "wrote %s (%d bytes)\n", golden_path, PLAIN_LEN);
        return 0;
    }

    if (argc > 1)
        golden_path = argv[1];

    {
        size_t gn = 0;
        unsigned char *golden = read_hex(golden_path, &gn);
        if (!golden) {
            printf("FAIL: cannot read golden file %s\n", golden_path);
            return 1;
        }
        check(gn == PLAIN_LEN, "golden file has the expected length");
        if (gn == PLAIN_LEN)
            check(memcmp(cipher, golden, PLAIN_LEN) == 0,
                  "encrypt(known plaintext) == committed golden ciphertext");

        if (gn == PLAIN_LEN) {
            ez2_decrypt(golden, gn, back, &key);
            check(memcmp(back, plain, PLAIN_LEN) == 0,
                  "decrypt(committed golden) == known plaintext");
        }
        free(golden);
    }

    test_roundtrip(&key);
    test_positional(&key);

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}

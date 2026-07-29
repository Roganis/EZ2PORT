/* End-to-end validation against the real game: decrypt the actual EZ2AC.ini.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * SKIPS ITSELF (exit 77) when the game is not on this machine. Nothing it
 * reads is in this repository and nothing it reads may ever be committed.
 *
 *   EZ2_EXE   unpacked EZ2AC executable   (default: original/EZ2AC_Unpacked.exe)
 *   EZ2_INI   an encrypted EZ2AC.ini      (no default - the game dir is not
 *                                          in this repo, so it must be given)
 *
 * The assertions deliberately do NOT pin the plaintext's bytes: EZ2AC.ini is
 * live settings that change whenever the game runs. They pin the things that
 * prove the cipher works instead - length preservation, printability, the key
 * names the decomp's MATCHED readers ask for, and an exact re-encrypt.
 */
#include "../ez2/crypt.h"
#include "../ez2/keytable.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SKIP 77

static int failures = 0;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

static unsigned char *slurp(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    unsigned char *b;
    long sz;

    if (!f)
        return 0;
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return 0; }
    b = (unsigned char *)malloc((size_t)sz + 1);
    if (!b) { fclose(f); return 0; }
    if (fread(b, 1, (size_t)sz, f) != (size_t)sz) { free(b); fclose(f); return 0; }
    fclose(f);
    b[sz] = 0;
    *n = (size_t)sz;
    return b;
}

static int all_text(const unsigned char *p, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++)
        if (!((p[i] >= 0x20 && p[i] < 0x7f) || p[i] == '\r' || p[i] == '\n' ||
              p[i] == '\t'))
            return 0;
    return 1;
}

int main(void)
{
    const char *exe = getenv("EZ2_EXE");
    const char *ini = getenv("EZ2_INI");
    ez2_keytable key;
    unsigned char *cipher, *plain, *again;
    size_t n = 0;
    int rc;

    if (!exe)
        exe = "original/EZ2AC_Unpacked.exe";
    if (!ini) {
        printf("SKIP: EZ2_INI is not set (no encrypted EZ2AC.ini to test against)\n");
        return SKIP;
    }

    rc = ez2_keytable_from_exe(exe, EZ2_KEY_INI, &key);
    if (rc == EZ2_KT_ERR_OPEN) {
        printf("SKIP: %s: %s\n", exe, ez2_keytable_strerror(rc));
        return SKIP;
    }
    check(rc == EZ2_KT_OK, "extracted the .ini key table from the executable");
    if (rc != EZ2_KT_OK) {
        printf("      %s: %s\n", exe, ez2_keytable_strerror(rc));
        return 1;
    }

    cipher = slurp(ini, &n);
    if (!cipher) {
        printf("SKIP: cannot read %s\n", ini);
        return SKIP;
    }

    plain = (unsigned char *)malloc(n + 1);
    again = (unsigned char *)malloc(n);
    if (!plain || !again) {
        printf("FAIL: out of memory\n");
        return 1;
    }

    ez2_decrypt(cipher, n, plain, &key);
    plain[n] = 0;

    check(!all_text(cipher, n), "the input really was encrypted");
    check(all_text(plain, n), "the whole plaintext is printable text");

    /* Keys the decomp's matched readers ask for - see ../../src/moderunner.cpp
     * (loadCounters @0x4156c0 / readSettings @0x415a40). If the cipher were
     * subtly wrong these would not all appear. */
    check(strstr((char *)plain, "\"UseIOCard\"")   != 0, "found key UseIOCard");
    check(strstr((char *)plain, "\"TotalCoin\"")   != 0, "found key TotalCoin");
    check(strstr((char *)plain, "\"CreditCoins\"") != 0, "found key CreditCoins");
    check(strstr((char *)plain, "\"Evolution21\"") != 0, "found key Evolution21");
    check(strstr((char *)plain, "\"Window Width\"")!= 0, "found key Window Width");

    ez2_encrypt(plain, n, again, &key);
    check(memcmp(again, cipher, n) == 0,
          "re-encrypting reproduces the original file byte for byte");

    printf("--- %zu bytes, first line: ", n);
    {
        size_t i;
        for (i = 0; i < n && plain[i] != '\r' && plain[i] != '\n'; i++)
            putchar(plain[i]);
    }
    printf("\n%s\n", failures ? "FAILED" : "PASSED");

    free(cipher);
    free(plain);
    free(again);
    return failures ? 1 : 0;
}

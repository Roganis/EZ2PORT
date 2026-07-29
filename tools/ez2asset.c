/* ez2asset - inspect and convert EZ2AC assets.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 *   ez2asset info  FILE...            one line per file: kind, size, version
 *   ez2asset png   FILE OUT.png       decode a texture to PNG
 *   ez2asset sweep DIR                decode everything under DIR, report
 *
 * `sweep` is the bulk correctness test. The game ships 283 background folders,
 * 58 system trees and 487 sound folders; every asset in them is a test case
 * that costs nothing to run. A decoder that handles one file proves little,
 * one that handles two thousand proves the format.
 *
 * NOTHING THIS TOOL READS OR WRITES MAY BE COMMITTED. It operates on the
 * user's own game data; the outputs are that data in another wrapper.
 */
#include "../ez2/abm.h"
#include "../ez2/crypt.h"
#include "../ez2/keytable.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>

static int opt_key = 1;   /* apply the border colour key when writing PNGs */

static unsigned char *slurp(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    unsigned char *b;
    long sz;

    if (!f)
        return 0;
    if (fseek(f, 0, SEEK_END) != 0 || (sz = ftell(f)) < 0 ||
        fseek(f, 0, SEEK_SET) != 0) { fclose(f); return 0; }
    b = (unsigned char *)malloc((size_t)sz ? (size_t)sz : 1);
    if (!b) { fclose(f); return 0; }
    if (fread(b, 1, (size_t)sz, f) != (size_t)sz) { free(b); fclose(f); return 0; }
    fclose(f);
    *n = (size_t)sz;
    return b;
}

static const char *ext_of(const char *path)
{
    const char *dot = 0, *p;
    for (p = path; *p; p++) {
        if (*p == '.') dot = p;
        else if (*p == '/' || *p == '\\') dot = 0;
    }
    return dot ? dot + 1 : "";
}

static int ext_is(const char *path, const char *want)
{
    const char *e = ext_of(path);
    size_t i;
    for (i = 0; e[i] && want[i]; i++) {
        int a = e[i], b = want[i];
        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (a != b) return 0;
    }
    return e[i] == 0 && want[i] == 0;
}

/* ---- info --------------------------------------------------------------- */

static int cmd_info(const char *path)
{
    size_t n = 0;
    unsigned char *d = slurp(path, &n);
    int w, h, bpp, ver, rc;

    if (!d) {
        printf("%-60s  cannot read\n", path);
        return 1;
    }
    rc = ez2_abm_probe(d, n, &w, &h, &bpp, &ver);
    if (rc == EZ2_ABM_OK)
        printf("%-60s  abm %4dx%-4d %2dbpp  %s\n", path, w, h, bpp,
               ez2_abm_version_name(ver));
    else
        printf("%-60s  %zu bytes, not an .abm (%s)\n", path, n,
               ez2_abm_strerror(rc));
    free(d);
    return rc == EZ2_ABM_OK ? 0 : 1;
}

/* ---- png ---------------------------------------------------------------- */

static int cmd_png(const char *in, const char *out)
{
    size_t n = 0;
    unsigned char *d = slurp(in, &n);
    ez2_image img;
    int rc, keyed;

    if (!d) { fprintf(stderr, "ez2asset: cannot read %s\n", in); return 1; }

    rc = ez2_abm_decode(d, n, &img);
    free(d);
    if (rc != EZ2_ABM_OK) {
        fprintf(stderr, "ez2asset: %s: %s\n", in, ez2_abm_strerror(rc));
        return 1;
    }

    keyed = opt_key ? ez2_image_punch_key(&img, 1) : 0;
    if (!ez2_image_write_png(&img, out)) {
        fprintf(stderr, "ez2asset: cannot write %s\n", out);
        ez2_image_free(&img);
        return 1;
    }
    printf("%s -> %s (%dx%d, %d-bit %s%s)\n", in, out, img.width, img.height,
           img.bpp, ez2_abm_version_name(img.version),
           keyed ? ", colour-keyed" : (img.has_alpha ? ", alpha" : ""));
    ez2_image_free(&img);
    return 0;
}

/* ---- sweep -------------------------------------------------------------- */

typedef struct {
    long files, abm_ok, abm_fail, encrypted_ok, encrypted_fail, other;
    long by_bpp[33];
    long by_version[8];
    long widest, tallest, biggest_bytes;
    long keyed;
    char worst[2600];   /* a path (2048) plus the longest message, with slack */
    int  worst_err;
} Sweep;

static void sweep_file(const char *path, Sweep *s, const ez2_keytable *ini_key,
                       const ez2_keytable *ez_key, const ez2_keytable *ezi_key)
{
    size_t n = 0;
    unsigned char *d;

    s->files++;
    d = slurp(path, &n);
    if (!d)
        return;

    if (ext_is(path, "abm")) {
        ez2_image img;
        int rc = ez2_abm_decode(d, n, &img);
        if (rc == EZ2_ABM_OK) {
            s->abm_ok++;
            if (img.bpp >= 0 && img.bpp <= 32) s->by_bpp[img.bpp]++;
            if (img.version >= 1 && img.version <= 7) s->by_version[img.version]++;
            if (img.width  > s->widest)  s->widest  = img.width;
            if (img.height > s->tallest) s->tallest = img.height;
            if ((long)n > s->biggest_bytes) s->biggest_bytes = (long)n;
            if (ez2_image_punch_key(&img, 1)) s->keyed++;
            ez2_image_free(&img);
        } else {
            s->abm_fail++;
            if (rc < s->worst_err || s->worst[0] == 0) {
                s->worst_err = rc;
                snprintf(s->worst, sizeof s->worst, "%s: %s", path,
                         ez2_abm_strerror(rc));
            }
        }
    } else if (ext_is(path, "ez") || ext_is(path, "ezi") || ext_is(path, "ini")) {
        /* Decrypt and sanity-check: .ez must start with the EZFF magic, the
         * text kinds must come out printable. This is the cipher's bulk test,
         * riding along for free on the same directory walk. */
        const ez2_keytable *k = ext_is(path, "ez")  ? ez_key
                              : ext_is(path, "ezi") ? ezi_key : ini_key;
        unsigned char *out = (unsigned char *)malloc(n ? n : 1);
        int good = 0;

        if (out && k) {
            ez2_decrypt(d, n, out, k);
            /* Accept either shape regardless of the extension. The mapping of
             * extension to key table is NOT the mapping of extension to
             * content: sound/10harpe/5radiomix1p-10harpe-rd3.ezi is encrypted
             * with the .ezi table but holds an EZFF v7 chart. The engine picks
             * the table by CALL SITE (DecryptFile @0x410a40 vs DecryptFile2
             * @0x410c90 vs the profile slurps), not by looking at the name. */
            if (n >= 4 && memcmp(out, "EZFF", 4) == 0) {
                good = 1;
            } else if (!ext_is(path, "ez")) {
                size_t i;
                good = 1;
                for (i = 0; i < n && good; i++)
                    if (!((out[i] >= 0x20 && out[i] < 0x7f) || out[i] == '\r' ||
                          out[i] == '\n' || out[i] == '\t' || out[i] == 0))
                        good = 0;
            }
        }
        if (good) s->encrypted_ok++;
        else {
            s->encrypted_fail++;
            if (s->worst[0] == 0)
                snprintf(s->worst, sizeof s->worst, "%s: decrypt looks wrong", path);
        }
        free(out);
    } else {
        s->other++;
    }
    free(d);
}

static void sweep_dir(const char *dir, Sweep *s, const ez2_keytable *ini_key,
                      const ez2_keytable *ez_key, const ez2_keytable *ezi_key)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    char path[2048];

    if (!d)
        return;
    while ((e = readdir(d)) != 0) {
        struct stat st;
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
            continue;
        if ((size_t)snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >= sizeof path)
            continue;
        if (stat(path, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode))
            sweep_dir(path, s, ini_key, ez_key, ezi_key);
        else if (S_ISREG(st.st_mode))
            sweep_file(path, s, ini_key, ez_key, ezi_key);
    }
    closedir(d);
}

static int cmd_sweep(const char *dir, const char *exe)
{
    Sweep s;
    ez2_keytable kini, kez, kezi;
    int have_keys = 0;
    int i;

    memset(&s, 0, sizeof s);
    s.worst_err = 0;

    if (exe) {
        have_keys = ez2_keytable_from_exe(exe, EZ2_KEY_INI, &kini) == EZ2_KT_OK &&
                    ez2_keytable_from_exe(exe, EZ2_KEY_EZ,  &kez)  == EZ2_KT_OK &&
                    ez2_keytable_from_exe(exe, EZ2_KEY_EZI, &kezi) == EZ2_KT_OK;
        if (!have_keys)
            fprintf(stderr, "ez2asset: no key tables from %s - skipping"
                            " encrypted files\n", exe);
    }

    sweep_dir(dir, &s, have_keys ? &kini : 0, have_keys ? &kez : 0,
              have_keys ? &kezi : 0);

    printf("swept %ld files under %s\n", s.files, dir);
    printf("  .abm decoded      %ld\n", s.abm_ok);
    printf("  .abm failed       %ld\n", s.abm_fail);
    printf("  colour-keyed      %ld  (of the decoded ones)\n", s.keyed);
    if (have_keys) {
        printf("  .ez/.ezi/.ini ok  %ld\n", s.encrypted_ok);
        printf("  .. failed         %ld\n", s.encrypted_fail);
    }
    printf("  other files       %ld\n", s.other);

    printf("  bpp:");
    for (i = 0; i <= 32; i++)
        if (s.by_bpp[i]) printf(" %d-bit=%ld", i, s.by_bpp[i]);
    printf("\n  version:");
    for (i = 1; i <= 7; i++)
        if (s.by_version[i])
            printf(" %s=%ld", ez2_abm_version_name(i), s.by_version[i]);
    printf("\n  largest: %ldx%ld, biggest file %ld bytes\n",
           s.widest, s.tallest, s.biggest_bytes);
    if (s.worst[0])
        printf("  first failure: %s\n", s.worst);

    return (s.abm_fail || s.encrypted_fail) ? 1 : 0;
}

/* ---- main --------------------------------------------------------------- */

static int usage(void)
{
    fputs(
"usage: ez2asset info  FILE...\n"
"       ez2asset png   [--no-key] FILE OUT.png\n"
"       ez2asset sweep DIR [--exe UNPACKED_EXE]\n"
"\n"
"  info   one line per file: dimensions, depth, which game version's cipher\n"
"  png    decode a texture to RGBA PNG (border colour key applied by default)\n"
"  sweep  decode every asset under DIR and report - the bulk correctness test\n"
"         --exe additionally decrypts every .ez/.ezi/.ini it finds\n",
        stderr);
    return 2;
}

int main(int argc, char **argv)
{
    const char *exe = 0;
    int i, rc = 0;

    if (argc < 2)
        return usage();

    for (i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--no-key") == 0) {
            opt_key = 0;
            memmove(&argv[i], &argv[i + 1], (size_t)(argc - i - 1) * sizeof *argv);
            argc--; i--;
        } else if (strcmp(argv[i], "--exe") == 0 && i + 1 < argc) {
            exe = argv[i + 1];
            memmove(&argv[i], &argv[i + 2], (size_t)(argc - i - 2) * sizeof *argv);
            argc -= 2; i--;
        }
    }

    if (strcmp(argv[1], "info") == 0) {
        if (argc < 3) return usage();
        for (i = 2; i < argc; i++)
            rc |= cmd_info(argv[i]);
        return rc;
    }
    if (strcmp(argv[1], "png") == 0) {
        if (argc != 4) return usage();
        return cmd_png(argv[2], argv[3]);
    }
    if (strcmp(argv[1], "sweep") == 0) {
        if (argc != 3) return usage();
        return cmd_sweep(argv[2], exe);
    }
    return usage();
}

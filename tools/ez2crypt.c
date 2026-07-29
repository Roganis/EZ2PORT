/* ez2crypt - decrypt/encrypt EZ2AC .ini / .ez / .ezi files.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The key tables are not in this repository. Point --exe at your own unpacked
 * EZ2AC executable (or --key at a table you extracted earlier with --dump-key).
 */
#include "../ez2/crypt.h"
#include "../ez2/keytable.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int usage(void)
{
    fputs(
"usage: ez2crypt [-d|-e] [-k KIND] (--exe PATH | --key PATH) IN [OUT]\n"
"       ez2crypt --dump-key KIND --exe PATH OUT\n"
"\n"
"  -d, --decrypt      decrypt (default)\n"
"  -e, --encrypt      encrypt\n"
"  -k, --kind KIND    key table: ez | ezi | ini  (default: from IN's extension)\n"
"      --exe PATH     unpacked EZ2AC executable to read the table from\n"
"      --key PATH     512-byte table file (see --dump-key)\n"
"      --dump-key K   extract table K from --exe and write it to OUT\n"
"\n"
"With no OUT, writes to stdout.\n"
"The tables live in the game executable's .rdata and are deliberately not\n"
"shipped with this source. --dump-key caches one locally; keep it out of git.\n",
        stderr);
    return 2;
}

static ez2_keykind parse_kind(const char *s)
{
    if (strcmp(s, "ez") == 0)  return EZ2_KEY_EZ;
    if (strcmp(s, "ezi") == 0) return EZ2_KEY_EZI;
    if (strcmp(s, "ini") == 0) return EZ2_KEY_INI;
    return EZ2_KEY_COUNT;
}

static unsigned char *read_all(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    unsigned char *buf;
    long size;

    if (f == 0)
        return 0;
    if (fseek(f, 0, SEEK_END) != 0 || (size = ftell(f)) < 0 ||
        fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return 0;
    }
    buf = (unsigned char *)malloc((size_t)size ? (size_t)size : 1);
    if (buf == 0) {
        fclose(f);
        return 0;
    }
    if (fread(buf, 1, (size_t)size, f) != (size_t)size) {
        free(buf);
        fclose(f);
        return 0;
    }
    fclose(f);
    *n = (size_t)size;
    return buf;
}

static int write_all(const char *path, const unsigned char *p, size_t n)
{
    FILE *f = path ? fopen(path, "wb") : stdout;
    size_t put;

    if (f == 0)
        return -1;
    put = fwrite(p, 1, n, f);
    if (path) {
        if (fclose(f) != 0)
            return -1;
    } else {
        fflush(f);
    }
    return put == n ? 0 : -1;
}

int main(int argc, char **argv)
{
    const char *exe = 0, *keyfile = 0, *in_path = 0, *out_path = 0;
    const char *dump = 0;
    ez2_keykind kind = EZ2_KEY_COUNT;
    int decrypt = 1;
    ez2_keytable key;
    unsigned char *in, *out;
    size_t n;
    int i, rc;

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "-d") == 0 || strcmp(a, "--decrypt") == 0) {
            decrypt = 1;
        } else if (strcmp(a, "-e") == 0 || strcmp(a, "--encrypt") == 0) {
            decrypt = 0;
        } else if ((strcmp(a, "-k") == 0 || strcmp(a, "--kind") == 0) && i + 1 < argc) {
            kind = parse_kind(argv[++i]);
            if (kind == EZ2_KEY_COUNT) {
                fprintf(stderr, "ez2crypt: unknown kind '%s'\n", argv[i]);
                return 2;
            }
        } else if (strcmp(a, "--exe") == 0 && i + 1 < argc) {
            exe = argv[++i];
        } else if (strcmp(a, "--key") == 0 && i + 1 < argc) {
            keyfile = argv[++i];
        } else if (strcmp(a, "--dump-key") == 0 && i + 1 < argc) {
            dump = argv[++i];
        } else if (a[0] == '-' && a[1] != 0) {
            return usage();
        } else if (in_path == 0) {
            in_path = a;
        } else if (out_path == 0) {
            out_path = a;
        } else {
            return usage();
        }
    }

    if (dump) {
        kind = parse_kind(dump);
        if (kind == EZ2_KEY_COUNT || exe == 0 || in_path == 0)
            return usage();
        rc = ez2_keytable_from_exe(exe, kind, &key);
        if (rc != EZ2_KT_OK) {
            fprintf(stderr, "ez2crypt: %s: %s\n", exe, ez2_keytable_strerror(rc));
            return 1;
        }
        /* with --dump-key the single positional is the OUTPUT */
        rc = ez2_keytable_write(in_path, &key);
        if (rc != EZ2_KT_OK) {
            fprintf(stderr, "ez2crypt: %s: %s\n", in_path, ez2_keytable_strerror(rc));
            return 1;
        }
        fprintf(stderr, "ez2crypt: wrote %s table (%d bytes) to %s\n",
                ez2_keykind_name(kind), EZ2_KEYTABLE_SIZE, in_path);
        return 0;
    }

    if (in_path == 0 || (exe == 0 && keyfile == 0))
        return usage();

    if (kind == EZ2_KEY_COUNT) {
        kind = ez2_keykind_for_path(in_path);
        if (kind == EZ2_KEY_COUNT) {
            fprintf(stderr, "ez2crypt: cannot tell which key table '%s' wants;"
                            " pass -k ez|ezi|ini\n", in_path);
            return 2;
        }
    }

    if (keyfile) {
        rc = ez2_keytable_from_file(keyfile, &key);
        if (rc == EZ2_KT_OK && !ez2_keytable_verify(&key, kind))
            fprintf(stderr, "ez2crypt: warning: %s is not the known %s table\n",
                    keyfile, ez2_keykind_name(kind));
        if (rc != EZ2_KT_OK) {
            fprintf(stderr, "ez2crypt: %s: %s\n", keyfile, ez2_keytable_strerror(rc));
            return 1;
        }
    } else {
        rc = ez2_keytable_from_exe(exe, kind, &key);
        if (rc != EZ2_KT_OK) {
            fprintf(stderr, "ez2crypt: %s: %s\n", exe, ez2_keytable_strerror(rc));
            return 1;
        }
    }

    in = read_all(in_path, &n);
    if (in == 0) {
        fprintf(stderr, "ez2crypt: cannot read %s\n", in_path);
        return 1;
    }
    out = (unsigned char *)malloc(n ? n : 1);
    if (out == 0) {
        fprintf(stderr, "ez2crypt: out of memory\n");
        free(in);
        return 1;
    }

    if (decrypt)
        ez2_decrypt(in, n, out, &key);
    else
        ez2_encrypt(in, n, out, &key);

    rc = write_all(out_path, out, n);
    free(in);
    free(out);
    if (rc != 0) {
        fprintf(stderr, "ez2crypt: cannot write %s\n", out_path ? out_path : "<stdout>");
        return 1;
    }
    return 0;
}

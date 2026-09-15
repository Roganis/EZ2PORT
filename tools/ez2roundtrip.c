/* ez2roundtrip - the writers' acceptance test: parse, write, compare bytes.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 *   ez2roundtrip [--json] [ROOT]     ROOT defaults to $EZ2_ROOT
 *
 * Walks every `.str` and `.scr` under ROOT (extension compared ignoring
 * case), parses each with the reader in ez2/, encodes it again with the
 * writer beside that reader, and compares the bytes. With `--json` the
 * parsed file goes THROUGH THE TEXT FORM first - ez2_str_to_json then
 * ez2_str_from_json (ez2/clipjson.h), and likewise for a scene - and the
 * copy that comes back is what gets encoded, so the same identity check now
 * also proves that every float in the library survives its decimal spelling
 * and every name its quoting. The two modes share everything but that step. MODDING.md section 2.1
 * says why this is THE test for a writer: a clip that comes back
 * byte-identical is a clip the original engine reads exactly as it did, so
 * every mod that goes through the writer stays portable back to the cabinet.
 *
 * WHAT MAY DIFFER, BY DECISION (MODDING.md section 5, decision 4): the `.str`
 * writer writes v148 only, so the 13 legacy clips and the one ASCII-magic
 * clip are written as v148 and are NOT identical to their source; they are
 * listed by name and do not fail the run. The same holds for a headerless
 * `.scr` (the EZ2DJ 1st format, ez2/scr.h), which the writer refuses outright
 * - it has no SCR0 form. Everything else must match, and the tool exits 1 if
 * any v148 `.str` or any SCR0 `.scr` does not, or if any file fails to parse
 * at all, or if the walk finds nothing (a wrong root must not pass).
 *
 * It exits 77 - ctest's skip code - when no root is given and
 * EZ2_SKIP_IF_ABSENT is set, which is how the game-dependent tests are wired.
 *
 * NOTHING IT READS MAY BE COMMITTED - it is the user's game data. The output
 * names files, never their contents.
 */
#include "../ez2/clipjson.h"
#include "../ez2/file.h"
#include "../ez2/scr.h"
#include "../ez2/str.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* One row of the summary. `expected_diff` counts the files the decision above
 * says will not match; `diff` the ones that were supposed to. */
typedef struct tally {
    int total, parsed, identical, diff, expected_diff, unparsed;
} tally;

static struct {
    tally str_v148, str_ascii, str_legacy, str_vcmf;
    tally scr_scr0, scr_vcqf, scr_headerless;
    int   str_unparsed, scr_unparsed;
    int   json;                  /* --json: through the text form as well */
    long  json_bytes;            /* how much JSON was written, for the summary */
} g;

/* Compare the source bytes with the encoding and report a mismatch by NAME
 * and offset - the offset is what a writer bug needs, and it is all that is
 * printed of the file. */
static int same(const char *path, const unsigned char *a, size_t an,
                const unsigned char *b, size_t bn, int expected)
{
    size_t i, n = an < bn ? an : bn;

    for (i = 0; i < n; i++)
        if (a[i] != b[i])
            break;
    if (i == n && an == bn)
        return 1;
    printf("%s %s: differs at offset %lu (source %lu bytes, written %lu)\n",
           expected ? "note:" : "FAIL:", path, (unsigned long)i,
           (unsigned long)an, (unsigned long)bn);
    return 0;
}

static void account(tally *t, const char *path, const unsigned char *src,
                    size_t n, unsigned char *enc, size_t en, int rc,
                    int expected)
{
    t->total++;
    t->parsed++;
    if (rc != 0) {
        /* The writer refused what the reader accepted. For a headerless .scr
         * that is the documented answer; for anything else it is a defect. */
        if (expected) {
            /* named, because decision 4 says the exclusion "says so" */
            printf("note: %s: no SCR0 form - a headerless scene, not written\n",
                   path);
            t->expected_diff++;
        } else {
            t->diff++;
            printf("FAIL: %s: the writer refused a parsed file\n", path);
        }
        return;
    }
    if (same(path, src, n, enc, en, expected))
        t->identical++;
    else if (expected)
        t->expected_diff++;
    else
        t->diff++;
    free(enc);
}

/* The encode step. In --json mode the clip is serialised, parsed back into
 * a fresh ez2_str, and THAT is encoded, so a field the text form dropped or
 * a float it rounded shows up as a byte difference like any writer bug. A
 * failure in either text direction is reported here by name with the
 * library's own detail, and returns a non-zero code so account() counts it
 * as a refusal. */
static int encode_str(const char *path, const ez2_str *s, unsigned char **enc,
                      size_t *en)
{
    ez2_str copy;
    char *text = 0;
    size_t tn = 0;
    int rc;

    if (!g.json)
        return ez2_str_encode(s, enc, en);
    rc = ez2_str_to_json(s, &text, &tn);
    if (rc != 0) {
        printf("FAIL: %s: to-json: %s\n", path, ez2_clipjson_strerror(rc));
        return rc;
    }
    g.json_bytes += (long)tn;
    rc = ez2_str_from_json(text, tn, &copy);
    free(text);
    if (rc != 0) {
        printf("FAIL: %s: from-json: %s (%s)\n", path, ez2_clipjson_strerror(rc),
               ez2_clipjson_detail());
        return rc;
    }
    rc = ez2_str_encode(&copy, enc, en);
    ez2_str_free(&copy);
    return rc;
}

static int encode_scr(const char *path, const ez2_scr *s, unsigned char **enc,
                      size_t *en)
{
    ez2_scr copy;
    char *text = 0;
    size_t tn = 0;
    int rc;

    if (!g.json)
        return ez2_scr_encode(s, enc, en);
    rc = ez2_scr_to_json(s, &text, &tn);
    if (rc != 0) {
        /* the one expected refusal is the headerless scene, which has no
         * section structure to serialise - account() names it by decision;
         * anything else is printed here so the cause is not lost */
        if (rc != EZ2_CLIPJSON_ERR_UNWRITABLE)
            printf("FAIL: %s: to-json: %s\n", path, ez2_clipjson_strerror(rc));
        return rc;
    }
    g.json_bytes += (long)tn;
    rc = ez2_scr_from_json(text, tn, &copy);
    free(text);
    if (rc != 0) {
        printf("FAIL: %s: from-json: %s (%s)\n", path, ez2_clipjson_strerror(rc),
               ez2_clipjson_detail());
        return rc;
    }
    rc = ez2_scr_encode(&copy, enc, en);
    ez2_scr_free(&copy);
    return rc;
}

static void do_str(const char *path, const unsigned char *d, size_t n)
{
    ez2_str s;
    unsigned char *enc = 0;
    size_t en = 0;
    int rc = ez2_str_parse(d, n, &s);
    tally *t;
    int expected;

    if (rc != EZ2_STR_OK) {
        printf("FAIL: %s: .str does not parse: %s\n", path, ez2_str_strerror(rc));
        g.str_unparsed++;
        return;
    }
    switch (s.variant) {
    case EZ2_STR_V148:   t = &g.str_v148;   expected = 0; break;
    case EZ2_STR_ASCII:  t = &g.str_ascii;  expected = 1; break;
    case EZ2_STR_LEGACY: t = &g.str_legacy; expected = 1; break;
    default:             t = &g.str_vcmf;   expected = 1; break;
    }
    rc = encode_str(path, &s, &enc, &en);
    account(t, path, d, n, enc, en, rc, expected);
    ez2_str_free(&s);
}

static void do_scr(const char *path, const unsigned char *d, size_t n)
{
    ez2_scr s;
    unsigned char *enc = 0;
    size_t en = 0;
    int rc = ez2_scr_parse(d, n, &s);
    tally *t;
    int expected;

    if (rc != EZ2_SCR_OK) {
        printf("FAIL: %s: .scr does not parse: %s\n", path, ez2_scr_strerror(rc));
        g.scr_unparsed++;
        return;
    }
    if (s.is_vcqf)        { t = &g.scr_vcqf;       expected = 0; }
    else if (s.has_magic) { t = &g.scr_scr0;       expected = 0; }
    else                  { t = &g.scr_headerless; expected = 1; }
    rc = encode_scr(path, &s, &enc, &en);
    account(t, path, d, n, enc, en, rc, expected);
    ez2_scr_free(&s);
}

static int ext_is(const char *name, const char *ext)
{
    size_t ln = strlen(name), le = strlen(ext), i;

    if (ln < le)
        return 0;
    for (i = 0; i < le; i++) {
        int a = (unsigned char)name[ln - le + i], b = (unsigned char)ext[i];
        if (a >= 'A' && a <= 'Z')
            a += 'a' - 'A';
        if (a != b)
            return 0;
    }
    return 1;
}

static void walk(const char *dir)
{
    DIR *dp = opendir(dir);
    struct dirent *e;
    char path[4096];

    if (dp == 0)
        return;
    while ((e = readdir(dp)) != 0) {
        struct stat st;

        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
            continue;
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        if (stat(path, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode)) {
            walk(path);
            continue;
        }
        if (ext_is(e->d_name, ".str") || ext_is(e->d_name, ".scr")) {
            size_t n;
            unsigned char *d = ez2_file_read(path, &n);

            if (d == 0) {
                printf("FAIL: %s: cannot read\n", path);
                if (ext_is(e->d_name, ".str"))
                    g.str_unparsed++;
                else
                    g.scr_unparsed++;
                continue;
            }
            if (ext_is(e->d_name, ".str"))
                do_str(path, d, n);
            else
                do_scr(path, d, n);
            free(d);
        }
    }
    closedir(dp);
}

static void row(const char *label, const tally *t)
{
    if (t->total == 0)
        return;
    printf("  %-16s %6d parsed, %6d identical, %4d differ, %4d differ by "
           "decision\n", label, t->parsed, t->identical, t->diff,
           t->expected_diff);
}

int main(int argc, char **argv)
{
    const char *root;
    struct stat st;
    int str_total, scr_total, failures, a = 1;

    if (a < argc && strcmp(argv[a], "--json") == 0) {
        g.json = 1;
        a++;
    }
    root = a < argc ? argv[a] : getenv("EZ2_ROOT");
    if (root == 0 || *root == 0) {
        if (getenv("EZ2_SKIP_IF_ABSENT")) {
            fputs("SKIP: EZ2_ROOT is not set\n", stdout);
            return 77;
        }
        fputs("usage: ez2roundtrip [--json] [ROOT]   (or set EZ2_ROOT)\n", stderr);
        return 2;
    }
    if (stat(root, &st) != 0 || !S_ISDIR(st.st_mode)) {
        fprintf(stderr, "ez2roundtrip: %s: not a directory\n", root);
        return 2;
    }

    walk(root);

    str_total = g.str_v148.total + g.str_ascii.total + g.str_legacy.total +
                g.str_vcmf.total + g.str_unparsed;
    scr_total = g.scr_scr0.total + g.scr_vcqf.total + g.scr_headerless.total +
                g.scr_unparsed;

    printf("roundtrip: %s%s\n", root, g.json ? " (through JSON)" : "");
    printf(".str %d files, %d unparsed\n", str_total, g.str_unparsed);
    row("v148",       &g.str_v148);
    row("ascii",      &g.str_ascii);
    row("legacy",     &g.str_legacy);
    row("vcmf",       &g.str_vcmf);
    printf(".scr %d files, %d unparsed\n", scr_total, g.scr_unparsed);
    row("SCR0",       &g.scr_scr0);
    row("VCQF",       &g.scr_vcqf);
    row("headerless", &g.scr_headerless);

    /* What fails the run: a v148 .str or a SCR0/VCQF .scr that does not come
     * back identical, anything that does not parse, and an empty sweep. The
     * "by decision" rows are informational - decision 4 says so. */
    failures = g.str_v148.diff + g.scr_scr0.diff + g.scr_vcqf.diff +
               g.str_ascii.diff + g.str_legacy.diff + g.str_vcmf.diff +
               g.scr_headerless.diff + g.str_unparsed + g.scr_unparsed;
    if (str_total + scr_total == 0) {
        printf("roundtrip: FAIL - no .str or .scr under %s\n", root);
        return 1;
    }
    if (failures) {
        printf("roundtrip: FAIL - %d file(s) did not round-trip\n", failures);
        return 1;
    }
    printf("roundtrip: ok - %d v148 .str and %d SCR0 .scr byte-identical%s\n",
           g.str_v148.identical, g.scr_scr0.identical,
           g.json ? " through JSON" : "");
    if (g.json)
        printf("  %.1f MB of JSON written and read back\n", g.json_bytes / 1048576.0);
    return 0;
}

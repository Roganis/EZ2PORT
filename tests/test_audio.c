/* Tests for the .ssf sample and .ezi keysound-index parsers.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Self-contained - every fixture is built here. The .ezi cases follow
 * EziLoader::loadEZI @0x411090 (../../src/loadezi.cpp, MATCHED), whose parse
 * has three behaviours a "reasonable" reimplementation gets wrong; each has a
 * test below.
 */
#include "../ez2/ezi.h"
#include "../ez2/ssf.h"
#include "../ez2/file.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

/* ---- .ssf --------------------------------------------------------------- */

static unsigned char buf[512];

static void put_ssf_header(int ch, int rate, int bits, unsigned data_bytes)
{
    int align = ch * (bits / 8);
    int byte_rate = rate * align;

    buf[0] = (unsigned char)ch;         buf[1] = (unsigned char)(ch >> 8);
    buf[2] = (unsigned char)rate;       buf[3] = (unsigned char)(rate >> 8);
    buf[4] = (unsigned char)(rate >> 16); buf[5] = (unsigned char)(rate >> 24);
    buf[6] = (unsigned char)byte_rate;  buf[7] = (unsigned char)(byte_rate >> 8);
    buf[8] = (unsigned char)(byte_rate >> 16);
    buf[9] = (unsigned char)(byte_rate >> 24);
    buf[10] = (unsigned char)align;     buf[11] = (unsigned char)(align >> 8);
    buf[12] = (unsigned char)bits;      buf[13] = (unsigned char)(bits >> 8);
    buf[14] = (unsigned char)data_bytes;
    buf[15] = (unsigned char)(data_bytes >> 8);
    buf[16] = (unsigned char)(data_bytes >> 16);
    buf[17] = (unsigned char)(data_bytes >> 24);
}

static void test_ssf(void)
{
    ez2_ssf s;

    memset(buf, 0, sizeof buf);
    put_ssf_header(2, 44100, 16, 400);
    buf[18] = 0x11;
    buf[19] = 0x22;

    check(ez2_ssf_parse(buf, 18 + 400, &s) == EZ2_SSF_OK, "a 44.1k stereo .ssf parses");
    check(s.channels == 2 && s.sample_rate == 44100 && s.bits == 16,
          "channels, rate and depth");
    check(s.block_align == 4 && s.byte_rate == 176400,
          "block align and byte rate");
    check(s.data_bytes == 400 && ez2_ssf_frames(&s) == 100,
          "100 frames of 4 bytes");
    check(s.data == buf + 18,
          "the PCM pointer is into the caller's buffer, not a copy");
    check(s.data[0] == 0x11 && s.data[1] == 0x22, "the PCM starts at 0x12");
    check(ez2_ssf_seconds(&s) > 0.00226 && ez2_ssf_seconds(&s) < 0.00228,
          "duration is frames over sample rate");
}

/* There is no magic number, so the header validates itself through its two
 * REDUNDANT fields. Both are derivable from the other three, which turns a
 * range check into a real one. These are the shapes that must not pass. */
static void test_ssf_rejection(void)
{
    ez2_ssf s;

    memset(buf, 0, sizeof buf);
    put_ssf_header(2, 44100, 16, 400);
    buf[10] = 8;                          /* block align says 8, should be 4 */
    check(ez2_ssf_parse(buf, 18 + 400, &s) == EZ2_SSF_ERR_FORMAT,
          "a block align that disagrees with channels x depth is rejected");

    put_ssf_header(2, 44100, 16, 400);
    buf[6] = 0;                           /* byte rate no longer rate x align */
    check(ez2_ssf_parse(buf, 18 + 400, &s) == EZ2_SSF_ERR_FORMAT,
          "a byte rate that disagrees with rate x align is rejected");

    /* The real shape of the four broken files in the game: 3 channels at
     * 24-bit implies an align of 9, but the header stores 6. */
    put_ssf_header(2, 33389, 24, 400);
    buf[0] = 3;
    check(ez2_ssf_parse(buf, 18 + 400, &s) == EZ2_SSF_ERR_FORMAT,
          "the 7dolls/sl0*.ssf inconsistency is rejected, not guessed at");

    put_ssf_header(2, 44100, 16, 999999);
    check(ez2_ssf_parse(buf, 18 + 400, &s) == EZ2_SSF_ERR_TRUNC,
          "declaring more PCM than the file holds is rejected");

    check(ez2_ssf_parse(buf, 4, &s) == EZ2_SSF_ERR_SHORT,
          "a file shorter than the header is rejected");
}

/* ---- .ezi --------------------------------------------------------------- */

static void test_ezi_basic(void)
{
    static const char text[] =
        "1 1 00_dancewithme_mr.wav\n"
        "3 0 03_kick.wav\n"
        "4 0 04_scratch.wav\n";
    ez2_ezi e;

    check(ez2_ezi_parse(text, sizeof text - 1, &e) == EZ2_EZI_OK, ".ezi parses");
    check(e.count == 3, "three entries");
    if (e.count == 3) {
        check(e.entries[0].note == 1 && e.entries[0].mode == 1 &&
              strcmp(e.entries[0].name, "00_dancewithme_mr.wav") == 0,
              "note, mode and name");
        check(e.entries[1].mode == 0,
              "mode 0 is common and reads ONE filename - the switch has no "
              "default, so anything that is not 2 behaves like 1");
        check(ez2_ezi_lookup(&e, 4) == &e.entries[2], "lookup by note");
        check(ez2_ezi_lookup(&e, 2) == 0, "an unmapped note returns nothing");
    }
    ez2_ezi_free(&e);
}

/* Mode 2 carries a SECOND filename that the original reads and discards. Miss
 * it and every following line is off by one token - which is silent, because
 * the tokens still parse as a plausible entry. */
static void test_ezi_mode2(void)
{
    static const char text[] =
        "5 2 first.wav second.wav\n"
        "6 1 after.wav\n";
    ez2_ezi e;

    check(ez2_ezi_parse(text, sizeof text - 1, &e) == EZ2_EZI_OK, "mode 2 parses");
    check(e.count == 2, "mode 2 consumes both names, so the next line is intact");
    if (e.count == 2) {
        check(strcmp(e.entries[0].name, "first.wav") == 0 &&
              e.entries[0].has_name2 &&
              strcmp(e.entries[0].name2, "second.wav") == 0,
              "both of a mode-2 line's names are captured");
        check(e.entries[1].note == 6 &&
              strcmp(e.entries[1].name, "after.wav") == 0,
              "the line after a mode-2 line is not shifted");
    }
    ez2_ezi_free(&e);
}

/* The ';' comment branch, which is DEAD CODE in this release.
 *
 * The matched loader has one, but not a single .ezi in the game contains a
 * comment line - checked across all 12,359. So this pins OUR behaviour and
 * does not claim to mirror the original's, which could not be validated
 * against real data and is fragile anyway: the original's `fscanf("%s %d")`
 * needs a comment's second token to parse as an integer for its loop to stay
 * in step, so a prose comment would desynchronise it. Ours skips a token pair,
 * which is the same thing for a two-token comment and better for a longer one. */
static void test_ezi_comment(void)
{
    static const char text[] =
        "; 0\n"
        "7 1 real.wav\n";
    ez2_ezi e;

    check(ez2_ezi_parse(text, sizeof text - 1, &e) == EZ2_EZI_OK,
          "a commented .ezi parses");
    if (e.count >= 1) {
        const ez2_ezi_entry *x = ez2_ezi_lookup(&e, 7);
        check(x && strcmp(x->name, "real.wav") == 0,
              "the entry after a comment survives");
    } else {
        check(0, "comment fixture entries");
    }
    ez2_ezi_free(&e);
}

/* A bad note number abandons the WHOLE file in the original - it logs, unloads
 * every sample it had already created, and returns failure. Reproduced. */
static void test_ezi_bad_note(void)
{
    static const char text[] =
        "1 1 ok.wav\n"
        "9999 1 toobig.wav\n";
    ez2_ezi e;

    check(ez2_ezi_parse(text, sizeof text - 1, &e) == EZ2_EZI_ERR_NOTE,
          "a note number outside [0, 0x800) fails the whole file, as the "
          "original does - it does not skip the line");

    check(ez2_ezi_parse("", 0, &e) == EZ2_EZI_ERR_EMPTY, "an empty .ezi fails");
}

static void test_ezi_resolve(void)
{
    char out[EZ2_EZI_NAME];

    check(ez2_ezi_resolve("03_kick.wav", out, sizeof out) &&
          strcmp(out, "03_kick.ssf") == 0, ".wav is rewritten to .ssf");

    check(ez2_ezi_resolve("..\\..\\sound\\stay\\p_MR.wav", out, sizeof out) &&
          strcmp(out, "..\\..\\sound\\stay\\p_MR.ssf") == 0,
          "a RELATIVE reference keeps its path - 4,703 in the game have one");

    check(ez2_ezi_resolve("noextension", out, sizeof out) &&
          strcmp(out, "noextension") == 0,
          "a name with no extension is passed through");

    check(ez2_ezi_resolve("toolong.wav", out, 4) == 0,
          "a destination that is too small is refused, not truncated");
}

/* ---- every shipped sample ------------------------------------------------
 *
 * `.ssf` HAS NO MAGIC NUMBER - ez2_ssf_parse tells a sample from junk by
 * checking the header against itself (block_align == channels * bits/8,
 * byte_rate == rate * block_align, data_bytes against the file). A validator
 * of that shape can only be trusted if the real library agrees with it, and
 * the real library is 179,542 files.
 *
 * A full pass (2026-08-31): **179,538 parse, 4 do not**, and the four are the
 * ones `test_ssf_rejection` above already carries as a synthetic fixture -
 * `sound/7dolls/sl04.ssf`, `sl06.ssf` and the same two duplicated under
 * `7dolls2`. That fixture came from a hand-run sweep; this is the live one,
 * so the number can no longer drift from the tree without saying so.
 * 43.8 hours of audio in all; 164,207 stereo and 15,331 mono; 179,534 at 16
 * bits and 4 at 8; rates 44100 (167,909), 22050 (10,699) and 48000 (930).
 *
 * Two things the fixture did not settle, checked here. The four are NOT
 * truncated - their declared data length matches the file byte for byte - and
 * **no read offset makes them consistent**, so this is not a header variant
 * the parser is missing; the file really does say 3 channels, 24 bits,
 * 33389 Hz with a block_align of 6 where 3x24/8 is 9. And every 7dolls
 * chart`s .ezi references both, so these are not orphans: it is two silent
 * keysounds in one song. Whether the cabinet plays them is in NEEDS-OWNER.md.
 *
 * The full pass costs about three minutes, nearly all of it reading files, so
 * this decodes a cap by default:
 *
 *     EZ2_SSF_SWEEP=all   parse every .ssf
 *     EZ2_SSF_SWEEP=<n>   parse at most n (default 4000, about four seconds)
 */
typedef struct { long files, bad; } ssfsweep;

static void ssf_sweep_dir(const char *dir, ssfsweep *sw, long cap)
{
    DIR *d = opendir(dir);
    struct dirent *e;

    if (!d)
        return;
    while ((e = readdir(d)) != 0) {
        char path[4096];
        struct stat st;
        const char *dot;

        if (sw->files >= cap)
            break;
        if (e->d_name[0] == '.')
            continue;
        if ((size_t)snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >=
            sizeof path)
            continue;
        if (stat(path, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode)) {
            ssf_sweep_dir(path, sw, cap);
            continue;
        }
        dot = strrchr(e->d_name, '.');
        if (!dot || strcasecmp(dot, ".ssf") != 0)
            continue;
        {
            size_t n = 0;
            unsigned char *b = ez2_file_read(path, &n);
            ez2_ssf s;
            int rc;

            sw->files++;
            if (!b) { sw->bad++; continue; }
            rc = ez2_ssf_parse(b, n, &s);
            if (rc != 0) {
                sw->bad++;
                if (sw->bad <= 8)
                    printf("      BAD %s: %s\n", path, ez2_ssf_strerror(rc));
            }
            free(b);
        }
    }
    closedir(d);
}

static void test_shipped_samples(void)
{
    const char *root = getenv("EZ2_ROOT");
    const char *want = getenv("EZ2_SSF_SWEEP");
    ssfsweep sw;
    long cap = 4000;

    if (!root) {
        printf("skip: EZ2_ROOT unset - the shipped samples are not parsed\n");
        return;
    }
    if (want && strcmp(want, "all") == 0) cap = 1L << 30;
    else if (want)                        cap = atol(want);

    memset(&sw, 0, sizeof sw);
    ssf_sweep_dir(root, &sw, cap);
    if (sw.files == 0) {
        printf("skip: no .ssf under EZ2_ROOT\n");
        return;
    }
    printf("      .ssf %ld parsed, %ld rejected\n", sw.files, sw.bad);
    check(sw.files > 1000, "the sweep really did reach the sample tree");
    /* Four on the whole tree, and they are named above. The point of the
     * bound is that a parser whose consistency rule drifted would reject
     * thousands, not four. */
    check(sw.bad <= 4,
          "and the header-consistency rule accepts the shipped library - "
          "four known files aside, which are self-inconsistent in the tree");
}

int main(void)
{
    test_ssf();
    test_ssf_rejection();
    test_ezi_basic();
    test_ezi_mode2();
    test_ezi_comment();
    test_ezi_bad_note();
    test_ezi_resolve();
    test_shipped_samples();

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}

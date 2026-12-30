/* An added song's sounds in one file (ez2/soundpack.h): found by any spelling,
 * as long as lengths.txt says, and a damaged pack is no pack.
 *
 *     test_soundpack [DIR]              the checks, in DIR
 *     test_soundpack --dump SONG NAME OUT.ssf    one sound of a song, as the
 *                                       game hears it (test_packsounds.py)
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "../ez2/soundpack.h"
#include "../ez2/file.h"
#include "../ez2/ssf.h"
#include "../ez2/zip.h"
#ifdef EZ2_HAVE_VIDEO
#include "../media/audio.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

/* "OggS" and a count: that many frames of 7 */
static int fake(const unsigned char *in, size_t n, size_t lead, unsigned char **out,
                size_t *frames)
{
    if (n < 5)
        return 0;
    *frames = in[4];
    *out = (unsigned char *)malloc(lead + *frames * 4 + 4);
    memset(*out + lead, 7, *frames * 4);
    return 1;
}

static int frames_of(const ez2_soundpack *p, const char *name, int *last)
{
    size_t n = 0;
    unsigned char *b = ez2_soundpack_read(p, name, &n);
    ez2_ssf s;
    int f = -1;

    if (b && ez2_ssf_parse(b, n, &s) == EZ2_SSF_OK && s.channels == 2 && s.sample_rate == 44100) {
        f = (int)ez2_ssf_frames(&s);
        *last = f ? s.data[s.data_bytes - 1] : -1;
    }
    free(b);
    return f;
}

static int stop_now(void *arg)
{
    (void)arg;
    return 1;
}

static int dump(const char *dir, const char *name, const char *out)
{
    ez2_soundpack *p;
    unsigned char *b;
    size_t n = 0;
    FILE *f;

#ifdef EZ2_HAVE_VIDEO
    ez2_sound_set_decoder(ez2_audio_decode_mem);
#endif
    p = ez2_soundpack_open(dir, 0, 0);
    b = ez2_soundpack_read(p, name, &n);
    if (!b)                             /* a loose one: the preview */
        b = ez2_sound_image(ez2_file_read(name, &n), &n);
    f = b ? fopen(out, "wb") : 0;
    if (f) {
        fwrite(b, 1, n, f);
        fclose(f);
    }
    free(b);
    ez2_soundpack_free(p);
    return f ? 0 : 1;
}

int main(int argc, char **argv)
{
    static const unsigned char raw[18 + 8] = { 2, 0, 0x44, 0xac, 0, 0, 0x10, 0xb1, 2, 0, 4, 0, 16, 0,
                                               8, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 9 };
    static const char text[] = "5 kick.ogg\r\n20 long_One.ogg\n3 raw.ssf\n9 nobody.ogg\n\nrubbish";
    const char *dir = argc > 1 ? argv[1] : ".";
    char path[1024];
    ez2_soundpack *p;
    ez2_zip_w *z;
    unsigned char *whole, *img;
    size_t n = 0, cut;
    int last = 0, opened = 0;

    if (argc == 5 && strcmp(argv[1], "--dump") == 0)
        return dump(argv[2], argv[3], argv[4]);

    snprintf(path, sizeof path, "%s/%s", dir, EZ2_SOUNDPACK_FILE);
    remove(path);
    ez2_sound_set_decoder(fake);
    check(ez2_soundpack_open(dir, 0, 0) == 0, "a song with no pack has none");
    z = ez2_zip_create(path);
    ez2_zip_add(z, "raw.ssf", raw, sizeof raw);
    ez2_zip_add(z, "kick.ogg", "OggS\x0a", 5);
    ez2_zip_add(z, "long_One.ogg", "OggS\x0a", 5);
    ez2_zip_add(z, "free.1.ogg", "OggS\x0a", 5);
    ez2_zip_add(z, "broken.ogg", "OggS", 4);
    ez2_zip_add(z, "lengths.txt", text, sizeof text - 1);
    check(ez2_zip_close(z), "the zip is written");

    p = ez2_soundpack_open(dir, 0, 0);
    check(ez2_soundpack_count(p) == 5, "five sounds, and lengths.txt is not one");
    check(frames_of(p, "kick.ssf", &last) == 5 && last == 7, "cut to its length");
    check(frames_of(p, "LONG_one.SSF", &last) == 20 && last == 0,
          "any capitals; one that comes out short ends in silence");
    check(frames_of(p, "free.1.ssf", &last) == 10, "a name with a dot; no length: all of it");
    check(frames_of(p, "raw.ssf", &last) == 2 && last == 9, "an .ssf as it is");
    check(frames_of(p, "broken.ssf", &last) == -1, "one that cannot be decoded is no sound");
    check(frames_of(p, "free.ssf", &last) == -1 && frames_of(0, "kick.ssf", &last) == -1,
          "a name it does not have, and no pack");
    ez2_soundpack_free(p);
    check(ez2_soundpack_open(dir, stop_now, 0) == 0, "stopped while it is read");

    img = (unsigned char *)malloc(5);
    memcpy(img, "OggS\x0a", 5);
    n = 5;
    img = ez2_sound_image(img, &n);
    check(img && n == 18 + 40, "a loose Ogg becomes a sound");
    img = ez2_sound_image(img, &n);
    check(img && n == 18 + 40, "a sound stays one");
    free(img);

    /* cut anywhere, or any byte of its directory spoilt: no crash, and cut is no pack */
    whole = ez2_file_read(path, &n);
    freopen("/dev/null", "w", stderr);
    for (cut = 0; whole && cut < n; cut++) {
        FILE *f = fopen(path, "wb");

        fwrite(whole, 1, cut, f);
        fclose(f);
        p = ez2_soundpack_open(dir, 0, 0);
        opened += p != 0;
        ez2_soundpack_free(p);
    }
    check(whole && opened == 0, "a pack cut short is refused");
    for (cut = 0; whole && cut < n; cut++) {
        FILE *f = fopen(path, "wb");
        unsigned char was = whole[cut];

        whole[cut] ^= 0xff;
        fwrite(whole, 1, n, f);
        fclose(f);
        whole[cut] = was;
        p = ez2_soundpack_open(dir, 0, 0);
        frames_of(p, "kick.ssf", &last);
        frames_of(p, "raw.ssf", &last);
        ez2_soundpack_free(p);
    }
    check(1, "a spoilt byte anywhere does no harm");
    free(whole);
    remove(path);
    printf("%s\n", failures ? "FAILED" : "soundpack: all checks passed");
    return failures != 0;
}

/* A theme's sound as an author saved it (SKIN-EDITOR-ROADMAP.md D5): a real
 * RIFF/WAVE file loads - converted to the .ssf image the mixer plays - and
 * a WAV the mixer cannot play is refused, not played as noise.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "../platform/platform.h"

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

static void put16(unsigned char *p, unsigned v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); }
static void put32(unsigned char *p, unsigned v) { put16(p, v & 0xffff); put16(p + 2, v >> 16); }

/* a RIFF/WAVE of `frames` stereo 16-bit frames at 44.1 kHz, format `fmt` */
static void write_wav(const char *path, unsigned fmt, unsigned frames)
{
    unsigned data = frames * 4, i;
    unsigned char *b = (unsigned char *)calloc(44 + data, 1);
    FILE *f;

    memcpy(b, "RIFF", 4);
    put32(b + 4, 36 + data);
    memcpy(b + 8, "WAVEfmt ", 8);
    put32(b + 16, 16);
    put16(b + 20, fmt);
    put16(b + 22, 2);
    put32(b + 24, 44100);
    put32(b + 28, 44100 * 4);
    put16(b + 32, 4);
    put16(b + 34, 16);
    memcpy(b + 36, "data", 4);
    put32(b + 40, data);
    for (i = 0; i < frames * 2; i++)
        put16(b + 44 + i * 2, (unsigned)(short)((i * 37) % 2000));
    f = fopen(path, "wb");
    if (f) {
        fwrite(b, 1, 44 + data, f);
        fclose(f);
    }
    free(b);
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    char pcm[1024], adpcm[1024];
    EzSound *s;

    snprintf(pcm, sizeof pcm, "%s/test_soundwav_pcm.wav", dir);
    snprintf(adpcm, sizeof adpcm, "%s/test_soundwav_adpcm.wav", dir);
    write_wav(pcm, 1, 4410);
    write_wav(adpcm, 2, 4410);
    if (!ezAudioInit()) {
        puts("SKIP: no audio");
        return 77;
    }
    s = ezSoundLoad(pcm);
    check(s != 0, "a real PCM WAV loads (converted to the .ssf image)");
    if (s)
        ezSoundFree(s);
    s = ezSoundLoad(adpcm);
    check(s == 0, "a compressed WAV is refused");
    if (s)
        ezSoundFree(s);
    puts(failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}

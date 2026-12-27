/* The in-port bmson import (bmson.h) and the JSON reader under it: a
 * synthetic three-note chart with PCM .wav keysounds, converted with no
 * codec library, read back through the port's own parsers.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "../ez2/bmson.h"
#include "../ez2/abm.h"
#include "../ez2/json.h"
#include "../ez2/chart.h"
#include "../ez2/ezi.h"
#include "../ez2/ssf.h"
#include "../ez2/file.h"
#include "../ez2/keytable.h"
#include "../ez2/scroll.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <direct.h>
#define EZ2_TEST_MKDIR(p) _mkdir(p)
#else
#define EZ2_TEST_MKDIR(p) mkdir(p, 0755)
#endif

static int fails;
static void check(int ok, const char *what)
{
    printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) fails++;
}

static void put(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    if (f) { fputs(text, f); fclose(f); }
}

/* a stand-in picture decoder: "stage.png" is an 800x400 red picture, anything
 * else a 300x80 green banner */
static int fake_image(const char *path, unsigned char **rgba, int *w, int *h)
{
    int stage = strstr(path, "stage.png") != 0, i;
    *w = stage ? 800 : 300;
    *h = stage ? 400 : 80;
    *rgba = (unsigned char *)calloc((size_t)*w * *h, 4);
    if (!*rgba) return 0;
    for (i = 0; i < *w * *h; i++) {
        (*rgba)[i * 4 + (stage ? 0 : 1)] = 200;
        (*rgba)[i * 4 + 3] = 255;
    }
    return 1;
}

/* a mono 8-bit PCM wav of `n` frames at 8000 Hz: a short buzz */
static void put_wav(const char *path, int n)
{
    unsigned char hdr[44];
    FILE *f = fopen(path, "wb");
    int i;
    if (!f) return;
    memcpy(hdr, "RIFF", 4); memcpy(hdr + 8, "WAVEfmt ", 8);
    hdr[16] = 16; hdr[17] = hdr[18] = hdr[19] = 0;
    hdr[20] = 1; hdr[21] = 0; hdr[22] = 1; hdr[23] = 0;
    hdr[24] = 0x40; hdr[25] = 0x1f; hdr[26] = hdr[27] = 0;         /* 8000 Hz */
    hdr[28] = 0x40; hdr[29] = 0x1f; hdr[30] = hdr[31] = 0;
    hdr[32] = 1; hdr[33] = 0; hdr[34] = 8; hdr[35] = 0;
    memcpy(hdr + 36, "data", 4);
    hdr[40] = (unsigned char)n; hdr[41] = (unsigned char)(n >> 8); hdr[42] = hdr[43] = 0;
    hdr[4] = (unsigned char)(36 + n); hdr[5] = (unsigned char)((36 + n) >> 8); hdr[6] = hdr[7] = 0;
    fwrite(hdr, 1, 44, f);
    for (i = 0; i < n; i++)
        fputc(128 + (i % 20 < 10 ? 60 : -60), f);
    fclose(f);
}

static void logline(const char *line, void *user)
{
    (void)user;
    printf("    | %s\n", line);
}

int main(void)
{
    const char *tmp = getenv("TMPDIR");
    const char *root = getenv("EZ2_ROOT");
    char base[512], src[600], out[600], path[800], key[16];
    ez2_json *j;
    const char *err;

    /* ---- the JSON reader ---- */
    j = ez2_json_parse("{\"a\": [1, 2.5, \"x\\u00e9\"], \"b\": {\"c\": true, \"d\": null}, \"e\": \"s\"}",
                       strlen("{\"a\": [1, 2.5, \"x\\u00e9\"], \"b\": {\"c\": true, \"d\": null}, \"e\": \"s\"}"), &err);
    check(j != 0, "a document parses");
    if (j) {
        const ez2_json *a = ez2_json_get(j, "a");
        check(a && a->type == EZ2_JSON_ARRAY && a->count == 3, "  an array with three elements");
        check(ez2_json_at(a, 1) && ez2_json_at(a, 1)->number == 2.5, "  a number element");
        check(ez2_json_text(ez2_json_at(a, 2)) && strcmp(ez2_json_text(ez2_json_at(a, 2)), "x\xc3\xa9") == 0,
              "  a \\u escape becomes UTF-8");
        check(ez2_json_bool(ez2_json_get(j, "b"), "c", 0) == 1, "  a nested bool");
        check(strcmp(ez2_json_str(j, "e", ""), "s") == 0, "  a string member");
        check(ez2_json_str(j, "zzz", "dflt") && strcmp(ez2_json_str(j, "zzz", "dflt"), "dflt") == 0,
              "  a missing member gives the default");
        ez2_json_free(j);
    }
    check(ez2_json_parse("{\"a\": ", 6, &err) == 0 && err, "a truncated document fails with a reason");

    if (!root) {
        printf("skip: EZ2_ROOT unset - the import needs the mode's .gds\n");
        printf("%s\n", fails ? "FAILED" : "PASSED");
        return fails ? 1 : 0;
    }

    /* ---- a synthetic bmson folder ---- */
    snprintf(base, sizeof base, "%s/ez2_bmson_test", tmp ? tmp : "/tmp");
    snprintf(src, sizeof src, "%s/My Test Song!", base);
    snprintf(out, sizeof out, "%s/songs", base);
    EZ2_TEST_MKDIR(base); EZ2_TEST_MKDIR(src); EZ2_TEST_MKDIR(out);
    snprintf(path, sizeof path, "%s/kick.wav", src);  put_wav(path, 4000);
    snprintf(path, sizeof path, "%s/bgm.wav", src);   put_wav(path, 24000);
    snprintf(path, sizeof path, "%s/5k-HD.bmson", src);
    put(path,
        "{\"version\":\"1.0.0\",\"info\":{\"title\":\"Test\",\"artist\":\"me\",\"level\":7,"
        "\"init_bpm\":120,\"resolution\":240,\"mode_hint\":\"ez2-5k\",\"judge_rank\":100},"
        "\"lines\":[{\"y\":0},{\"y\":960}],\"bpm_events\":[{\"y\":960,\"bpm\":150}],"
        "\"stop_events\":[{\"y\":480,\"duration\":240}],"
        "\"sound_channels\":["
        "{\"name\":\"kick.wav\",\"notes\":[{\"x\":11,\"y\":0,\"l\":0,\"c\":false},"
                                          "{\"x\":13,\"y\":240,\"l\":480,\"c\":false},"
                                          "{\"x\":1,\"y\":720,\"l\":0,\"c\":true}]},"
        "{\"name\":\"bgm.wav\",\"notes\":[{\"x\":0,\"y\":0,\"l\":0,\"c\":false}]}"
        "],\"bga\":{\"bga_header\":[],\"bga_events\":[]}}");

    {
        int n = ez2_bmson_import(src, root, out, 0, 0, logline, 0, key, sizeof key);
        check(n == 1, "one chart imported without a codec library");
        check(strcmp(key, "mytestsong") == 0, "the key is the folder name reduced");
    }
    snprintf(path, sizeof path, "%s/mytestsong/streetmix1p-mytestsong-hd.ez", out);
    {
        size_t n;
        unsigned char *bytes = ez2_file_read_decrypted(path, 0, EZ2_KEY_EZ, &n);
        ez2_chart c;
        int notes = 0, holds = 0, bpms = 0, t, k;
        unsigned last_tick = 0, end_tick = 0, hold = 0;
        float end_bpm = 0.0f;

        check(bytes && ez2_chart_parse(bytes, n, &c) == EZ2_CHART_OK, "the chart parses through chart.c");
        if (bytes && c.track_count == 64) {
            for (t = 0; t < c.track_count; t++)
                for (k = 0; k < c.tracks[t].note_count; k++) {
                    const ez2_note *e = &c.tracks[t].notes[k];
                    if (e->type == EZ2_NOTE_NOTE) { notes++; holds += ez2_note_hold_ticks(e) > 0; hold += ez2_note_hold_ticks(e); if (e->tick > last_tick) last_tick = e->tick; }
                    if (e->type == EZ2_NOTE_BPM) {
                        bpms++;
                        if (e->tick > end_tick) { end_tick = e->tick; end_bpm = e->bpm; }
                    }
                }
            check(notes == 4 && holds == 1, "  four notes, one of them a hold");
            /* the backing rings to 3.0 s and the last record is the change at
             * 2.5 s, tick 240: a repeat of the 150 BPM follows at 3.25 s */
            check(bpms == 2, "  one BPM change, and the record at the music's end");
            check(end_tick >= 329 && end_tick <= 331 && end_bpm == 150.0f,
                  "  ...a quarter second after the backing falls silent, the tempo unchanged");
            /* the stop at pulse 480 (240 long) shifts pulse 720 to 960: 192 ticks */
            check(last_tick == 192, "  the stop became a gap: the last note sits at tick 192");
            check(hold == 144, "  and the hold it falls in is that much longer, to end on its beat");
            check(c.tracks[3].note_count == 1 && c.tracks[5].note_count == 1 && c.tracks[10].note_count == 1,
                  "  keys 1 and 3 and the scratch landed on the .gds tracks 3, 5 and 10");
            ez2_chart_free(&c);
        }
        free(bytes);
    }
    snprintf(path, sizeof path, "%s/mytestsong/streetmix1p-mytestsong-hd.ini", out);
    {
        size_t n = 0;
        unsigned char *bytes = ez2_file_read_decrypted(path, 0, EZ2_KEY_INI, &n);
        ez2_stops st;

        check(bytes && ez2_stops_parse((const char *)bytes, n, &st) == 1 &&
              st.at[0].tick == 96 && st.at[0].length == 48,
              "  its .ini says where the notes stand still: from tick 96, 48 long");
        if (bytes) ez2_stops_free(&st);
        free(bytes);
    }
    snprintf(path, sizeof path, "%s/mytestsong/streetmix1p-mytestsong-hd.ezi", out);
    {
        size_t n;
        unsigned char *bytes = ez2_file_read_decrypted(path, 0, EZ2_KEY_EZI, &n);
        ez2_ezi e;
        check(bytes && ez2_ezi_parse((const char *)bytes, n, &e) == EZ2_EZI_OK, "the index parses through ezi.c");
        if (bytes) {
            /* kick whole (the first hit), kick cut for the continuation, the slice, bgm */
            check(e.count == 4, "  four keysound slots: the kick, its cut, its slice, the backing");
            ez2_ezi_free(&e);
        }
        free(bytes);
    }
    snprintf(path, sizeof path, "%s/mytestsong/kick.ssf", out);
    {
        size_t n;
        unsigned char *bytes = ez2_file_read(path, &n);
        ez2_ssf s;
        check(bytes && ez2_ssf_parse(bytes, n, &s) == EZ2_SSF_OK && s.sample_rate == 44100 && s.channels == 2,
              "the kick is a 44.1 kHz stereo .ssf (resampled from 8 kHz mono)");
        if (bytes && ez2_ssf_parse(bytes, n, &s) == EZ2_SSF_OK)
            check(ez2_ssf_frames(&s) > 20000 && ez2_ssf_frames(&s) < 24000, "  ...of half a second");
        free(bytes);
    }
    snprintf(path, sizeof path, "%s/mytestsong/song.ini", out);
    {
        size_t n;
        unsigned char *t = ez2_file_read(path, &n);
        check(t && strstr((char *)t, "StreetMix.HD = 7") && strstr((char *)t, "Title = Test") &&
              strstr((char *)t, "Songname = songname.abm") && strstr((char *)t, "Preview = preview.ssf"),
              "song.ini names the chart, the title, the plate and the preview");
        free(t);
    }
    snprintf(path, sizeof path, "%s/mytestsong/streetmix1p-mytestsong-hd.ini", out);
    {
        size_t n;
        unsigned char *t = ez2_file_read(path, &n);
        check(t && strstr((char *)t, "Kool = 9") && strstr((char *)t, "Miss = 73") && strstr((char *)t, "Level = 7"),
              "the chart ini carries the windows and the level");
        free(t);
    }

    /* ---- three charts of one mode, none with the game's tags ---- */
    {
        static const struct { const char *file; int level; } c[] = {
            { "ANOTHER", 12 }, { "HYPER", 8 }, { "NORMAL", 4 }, { "5k-EX", 15 },
            { "one too many", 20 }
        };
        char text[600], songs[600];
        size_t n;
        unsigned char *t;
        int i, got;

        snprintf(src, sizeof src, "%s/words", base);      EZ2_TEST_MKDIR(src);
        for (i = 0; i < 5; i++) {
            snprintf(text, sizeof text,
                     "{\"info\":{\"title\":\"W\",\"level\":%d,\"init_bpm\":120,\"resolution\":240,"
                     "\"mode_hint\":\"ez2-5k\"},\"sound_channels\":[{\"name\":\"k.wav\","
                     "\"notes\":[{\"x\":11,\"y\":0,\"l\":0,\"c\":false}]}],"
                     "\"bga\":{\"bga_header\":[{\"id\":1,\"name\":\"clip.mp4\"}],"
                     "\"bga_events\":[{\"id\":1,\"y\":0}]}}", c[i].level);
            snprintf(path, sizeof path, "%s/%s.bmson", src, c[i].file);
            put(path, text);
        }
        snprintf(path, sizeof path, "%s/clip.mp4", src);  put(path, "a movie's bytes");
        got = ez2_bmson_import(src, root, out, 0, 0, logline, 0, key, sizeof key);
        check(got == 4, "four charts of one mode import, the fifth is left out");
        snprintf(path, sizeof path, "%s/words/song.ini", out);
        t = ez2_file_read(path, &n);
        check(t && strstr((char *)t, "StreetMix.NM = 4") && strstr((char *)t, "StreetMix.HD = 8") &&
              strstr((char *)t, "StreetMix.SHD = 12") && strstr((char *)t, "StreetMix.EX = 15"),
              "NORMAL, HYPER, ANOTHER and EX each keep a difficulty of their own");
        free(t);

        /* ---- a folder imported into itself keeps its movie ---- */
        snprintf(songs, sizeof songs, "%s", base);
        got = ez2_bmson_import(src, root, songs, 0, 0, logline, 0, key, sizeof key);
        snprintf(path, sizeof path, "%s/clip.mp4", src);
        t = ez2_file_read(path, &n);
        check(got == 4 && t && n == strlen("a movie's bytes") &&
              memcmp(t, "a movie's bytes", n) == 0,
              "a folder named as its key does not empty its own movie");
        free(t);
    }

    /* ---- a background of pictures, a layer and miss pictures ---- */
    {
        unsigned char *t, *u;
        size_t n, m;
        int got;

        snprintf(src, sizeof src, "%s/pics", base);        EZ2_TEST_MKDIR(src);
        snprintf(path, sizeof path, "%s/art", src);        EZ2_TEST_MKDIR(path);
        snprintf(path, sizeof path, "%s/One.PNG", src);    put(path, "one");
        snprintf(path, sizeof path, "%s/art/two.bmp", src); put(path, "two");
        snprintf(path, sizeof path, "%s/clip.mp4", src);   put(path, "clip");
        snprintf(path, sizeof path, "%s/a.bmson", src);
        put(path, "{\"info\":{\"title\":\"P\",\"level\":4,\"init_bpm\":120,\"resolution\":240,"
                  "\"mode_hint\":\"ez2-5k\"},\"stop_events\":[{\"y\":240,\"duration\":240}],"
                  "\"sound_channels\":[{\"name\":\"k.wav\","
                  "\"notes\":[{\"x\":11,\"y\":0,\"l\":0,\"c\":false}]}],"
                  "\"bga\":{\"bga_header\":[{\"id\":0,\"name\":\"one.png\"},{\"id\":5,\"name\":\"art/two.bmp\"},"
                  "{\"id\":6,\"name\":\"clip.mp4\"},{\"id\":7,\"name\":\"gone.png\"},"
                  "{\"id\":8,\"name\":\"../clip.mp4\"},{\"id\":9,\"name\":\"unused.png\"}],"
                  "\"bga_events\":[{\"id\":6,\"y\":0},{\"id\":7,\"y\":480},{\"id\":8,\"y\":480}],"
                  "\"layer_events\":[{\"id\":5,\"y\":240}],\"poor_events\":[{\"id\":0,\"y\":0}]}}");
        got = ez2_bmson_import(src, root, out, 0, 0, logline, 0, key, sizeof key);
        snprintf(path, sizeof path, "%s/pics/song.ini", out);
        t = ez2_file_read(path, &n);
        check(got == 1 && t && strstr((char *)t, "File = clip.mp4\nStartMs = 0\nPictures = ez2bga.txt\n"),
              "pictures import, and the movie is still named for an older port");
        free(t);
        snprintf(path, sizeof path, "%s/pics/ez2bga.txt", out);
        t = ez2_file_read(path, &n);
        check(t && n == strlen("picture 1 ez2bga0001.png\npicture 2 ez2bga0002.bmp\npicture 3 clip.mp4\n"
                               "base 0 3\nbase 1500 0\nbase 1500 0\nlayer 500 2\nmiss 0 1\n") &&
              strncmp((char *)t, "picture 1 ez2bga0001.png\npicture 2 ez2bga0002.bmp\npicture 3 clip.mp4\n"
                                 "base 0 3\nbase 1500 0\nbase 1500 0\nlayer 500 2\nmiss 0 1\n", n) == 0,
              "  the changes in milliseconds, a stop counted, a lost file and one outside the folder shown as nothing");
        free(t);
        snprintf(path, sizeof path, "%s/pics/ez2bga0001.png", out);
        t = ez2_file_read(path, &n);
        snprintf(path, sizeof path, "%s/pics/ez2bga0002.bmp", out);
        u = ez2_file_read(path, &m);
        check(t && u && n == 3 && m == 3 && memcmp(t, "one", 3) == 0 && memcmp(u, "two", 3) == 0,
              "  the files copied under numbers");
        free(t);
        free(u);
        snprintf(path, sizeof path, "%s/words/ez2bga.txt", out);
        t = ez2_file_read(path, &n);
        check(!t, "  and a song that is one movie has no such list");
        free(t);
    }

    /* ---- the splash is fitted inside the screen, from the loading picture ---- */
    {
        ez2_bmson_decoders dec = { 0, fake_image };
        ez2_image img;
        unsigned char *t;
        size_t n;
        int got;

        snprintf(src, sizeof src, "%s/splash", base);     EZ2_TEST_MKDIR(src);
        snprintf(path, sizeof path, "%s/stage.png", src);  put(path, "x");
        snprintf(path, sizeof path, "%s/banner.png", src); put(path, "x");
        snprintf(path, sizeof path, "%s/a.bmson", src);
        put(path, "{\"info\":{\"title\":\"S\",\"level\":4,\"init_bpm\":120,\"resolution\":240,"
                  "\"mode_hint\":\"ez2-5k\",\"title_image\":\"banner.png\","
                  "\"eyecatch_image\":\"stage.png\"},\"sound_channels\":[{\"name\":\"k.wav\","
                  "\"notes\":[{\"x\":11,\"y\":0,\"l\":0,\"c\":false}]}]}");
        got = ez2_bmson_import(src, root, out, 0, &dec, logline, 0, key, sizeof key);
        snprintf(path, sizeof path, "%s/splash/eyecatch.abm", out);
        t = ez2_file_read(path, &n);
        memset(&img, 0, sizeof img);
        if (got == 1 && t && ez2_abm_decode(t, n, &img) == 0) {
            /* 800x400 fits as 640x320, 80 rows of black above and below */
#define PX(x, y) (img.rgba + ((size_t)(y) * img.width + (x)) * 4)
            check(img.width == 1024 && img.height == 512, "the splash is a 1024x512 page");
            check(PX(2, 82)[0] > 150 && PX(637, 397)[0] > 150 && PX(320, 240)[1] < 50,
                  "  the loading picture, whole, fills the screen's width");
            check(PX(320, 77)[0] < 10 && PX(320, 402)[0] < 10 && PX(642, 240)[0] < 10,
                  "  with black above, below and off the screen");
#undef PX
            ez2_image_free(&img);
        } else
            check(0, "the splash imports and decodes");
        free(t);
    }
    printf("%s\n", fails ? "FAILED" : "PASSED");
    return fails ? 1 : 0;
}

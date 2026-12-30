/* The port's own settings file. See ../ez2/portcfg.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "../ez2/portcfg.h"
#include "../ez2/loudness.h"
#include "../ez2/master.h"
#include "../ez2/layout.h"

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

static const char *tmp_path(void)
{
    static char p[512];
    const char *dir = getenv("TMPDIR");

    snprintf(p, sizeof p, "%s/ez2port-portcfg-test.ini",
             dir && dir[0] ? dir : "/tmp");
    return p;
}

static void write_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");

    if (f) {
        fputs(text, f);
        fclose(f);
    }
}

static void test_defaults(void)
{
    ez2_portcfg c;

    memset(&c, 0xa5, sizeof c);
    ez2_portcfg_defaults(&c);
    check(c.wide == 0, "the default is 4:3 - the port's behaviour before any of this");
    check(c.fullscreen == 0, "...in a window; the display is never grabbed unasked");
    check(c.bga_mode == EZ2_BGA_COVER, "the play background covers by default");
    check(c.ui_mode == EZ2_UI_BG, "menu screens scale their backdrop only");
    check(c.volume == 100, "the master gain is unity by default");
    check(c.audio == EZ2_AUDIO_SHARED,
          "audio is SHARED by default - the card is never taken unasked");
    check(c.audio_device[0] == 0, "and no device is named");
}

static void test_round_trip(void)
{
    const char *p = tmp_path();
    ez2_portcfg a, b;

    ez2_portcfg_defaults(&a);
    a.wide     = 1;
    a.fullscreen = 1;
    a.bga_mode = EZ2_BGA_BACKDROP;
    a.ui_mode  = EZ2_UI_COVER;
    a.audio    = EZ2_AUDIO_EXCLUSIVE;
    snprintf(a.audio_device, sizeof a.audio_device, "hw:1,0");
    check(strcmp(a.card_reader, "off") == 0, "no card reader is looked for unasked");
    snprintf(a.card_reader, sizeof a.card_reader, "COM3");

    check(ez2_portcfg_save(p, &a) == 1, "it writes");

    ez2_portcfg_defaults(&b);
    check(ez2_portcfg_load(p, &b) == 1, "and reads back");
    check(b.wide == a.wide && b.fullscreen == a.fullscreen &&
          b.bga_mode == a.bga_mode && b.ui_mode == a.ui_mode &&
          b.audio == a.audio,
          "every value survives the trip");
    check(strcmp(b.card_reader, "COM3") == 0, "...the card reader's port too");
    check(strcmp(b.audio_device, "hw:1,0") == 0, "so does the device name");
    remove(p);
}

static void test_partial_and_junk(void)
{
    const char *p = tmp_path();
    ez2_portcfg c;

    /* A FILE NAMING ONE KEY CHANGES ONE KEY. That is what makes it safe to
     * hand-edit and what lets an older build read a newer file. */
    write_text(p,
        "; a comment\n"
        "[Port]\n"
        "Wide = 1      ; trailing comment\n"
        "SomeKeyFromTheFuture = 42\n"
        "  UI   =   COVER  \n");
    ez2_portcfg_defaults(&c);
    check(ez2_portcfg_load(p, &c) == 1, "a hand-written file loads");
    check(c.wide == 1, "Wide is read");
    check(c.ui_mode == EZ2_UI_COVER, "a value is case- and space-insensitive");
    check(c.bga_mode == EZ2_BGA_COVER,
          "a key the file does not name keeps its default");
    check(c.audio == EZ2_AUDIO_SHARED, "...including audio");

    /* Nonsense is ignored, not guessed at: a bad value leaves the field. */
    write_text(p, "Wide = 9\nAudio = maybe\nBGA = sideways\n"
                  "Fullscreen = sometimes\n");
    ez2_portcfg_defaults(&c);
    ez2_portcfg_load(p, &c);
    check(c.wide == 0 && c.audio == EZ2_AUDIO_SHARED &&
          c.bga_mode == EZ2_BGA_COVER && c.fullscreen == 0,
          "an out-of-range or unknown value is ignored, not guessed");

    /* FULLSCREEN takes a word or the obvious digit. */
    write_text(p, "Fullscreen = ON\n");
    ez2_portcfg_defaults(&c);
    ez2_portcfg_load(p, &c);
    check(c.fullscreen == 1, "Fullscreen = ON");
    write_text(p, "Fullscreen = 1\n");
    ez2_portcfg_defaults(&c);
    ez2_portcfg_load(p, &c);
    check(c.fullscreen == 1, "...and Fullscreen = 1 means the same thing");
    write_text(p, "Fullscreen = off\n");
    ez2_portcfg_defaults(&c);
    c.fullscreen = 1;
    ez2_portcfg_load(p, &c);
    check(c.fullscreen == 0, "...and off turns it back off");
    remove(p);
}

static void test_missing(void)
{
    ez2_portcfg c;

    ez2_portcfg_defaults(&c);
    c.wide = 1;
    check(ez2_portcfg_load("/nonexistent/ez2port/settings.ini", &c) == 0,
          "a missing file reports 0");
    check(c.wide == 1, "...and changes nothing - it is not an error");
}

static void test_names(void)
{
    check(strcmp(ez2_portcfg_onoff_name(1), "on") == 0 &&
          strcmp(ez2_portcfg_onoff_name(0), "off") == 0,
          "on and off are spelled the way the file spells them");
    check(strcmp(ez2_portcfg_bga_name(EZ2_BGA_NATIVE), "native") == 0 &&
          strcmp(ez2_portcfg_ui_name(EZ2_UI_BG), "bg") == 0 &&
          strcmp(ez2_portcfg_audio_name(EZ2_AUDIO_EXCLUSIVE), "exclusive") == 0,
          "the names the file uses are the names the code reports");
    check(strcmp(ez2_portcfg_bga_name(999), "cover") == 0,
          "an out-of-range mode still names something");

    /* THE THIRD AUDIO BACKEND. A settings file written by a Windows cabinet
     * has to survive a trip through a Linux build and back - the parser and
     * the writer are the same code on both - so `asio` must round-trip
     * everywhere, even where it cannot run. */
    check(strcmp(ez2_portcfg_audio_name(EZ2_AUDIO_ASIO), "asio") == 0 &&
          strcmp(ez2_portcfg_audio_name(EZ2_AUDIO_SHARED), "shared") == 0,
          "asio is spelled the way the file spells it");
    {
        char path[1024];
        ez2_portcfg a, b;
        const char *dir = getenv("TMPDIR");

        snprintf(path, sizeof path, "%s/ez2_portcfg_asio.ini",
                 dir && dir[0] ? dir : "/tmp");
        ez2_portcfg_defaults(&a);
        a.audio = EZ2_AUDIO_ASIO;
        snprintf(a.audio_device, sizeof a.audio_device, "Focusrite");
        check(ez2_portcfg_save(path, &a), "a file naming asio writes");

        ez2_portcfg_defaults(&b);
        check(ez2_portcfg_load(path, &b) && b.audio == EZ2_AUDIO_ASIO &&
              strcmp(b.audio_device, "Focusrite") == 0,
              "and reads back as asio with its driver name intact - the "
              "device is a NAME here, not an ALSA id, and nothing along the "
              "way is allowed to reinterpret it");
        remove(path);
    }
}

static void test_volume(void)
{
    ez2_portcfg c;
    const char *path = tmp_path();
    FILE *f;
    char text[4096];
    size_t n;

    ez2_portcfg_defaults(&c);
    write_text(path, "[Port]\nVolume = 80\n");
    check(ez2_portcfg_load(path, &c) == 1 && c.volume == 80, "Volume = 80 reads as 80");
    write_text(path, "[Port]\nVolume = 250\n");
    ez2_portcfg_defaults(&c);
    ez2_portcfg_load(path, &c);
    check(c.volume == 100, "a Volume outside 0..100 is ignored");
    c.volume = 65;
    check(ez2_portcfg_save(path, &c) == 1, "a settings file with Volume writes");
    f = fopen(path, "rb");
    n = f ? fread(text, 1, sizeof text - 1, f) : 0;
    if (f) fclose(f);
    text[n] = 0;
    check(strstr(text, "Volume      = 65") != 0, "  ...and carries the value");
    ez2_portcfg_defaults(&c);
    ez2_portcfg_load(path, &c);
    check(c.volume == 65, "  ...which reads back");
    remove(path);
}

/* HardSync and ReleaseDebounce (the cabinet, 2026-10-03): on / 30 by default,
 * read, written, read back. */
static void test_cabinet_2026_10_03(void)
{
    const char *path = tmp_path();
    ez2_portcfg c;
    char text[8192];
    FILE *f;
    size_t n;

    ez2_portcfg_defaults(&c);
    check(c.hard_sync == 1 && c.release_debounce == 30,
          "hard sync is on and the release debounce 30 ms by default");
    write_text(path, "[Port]\nHardSync = off\nReleaseDebounce = 45\n");
    check(ez2_portcfg_load(path, &c) == 1 && c.hard_sync == 0 && c.release_debounce == 45,
          "HardSync = off and ReleaseDebounce = 45 read");
    write_text(path, "[Port]\nReleaseDebounce = 900\n");
    ez2_portcfg_defaults(&c);
    ez2_portcfg_load(path, &c);
    check(c.release_debounce == 30, "a ReleaseDebounce past 200 is ignored");
    c.hard_sync = 0;
    c.release_debounce = 40;
    check(ez2_portcfg_save(path, &c) == 1, "a settings file with both writes");
    f = fopen(path, "rb");
    n = f ? fread(text, 1, sizeof text - 1, f) : 0;
    if (f) fclose(f);
    text[n] = 0;
    check(strstr(text, "HardSync    = off") != 0 && strstr(text, "ReleaseDebounce = 40") != 0,
          "  ...and carries both");
    ez2_portcfg_defaults(&c);
    ez2_portcfg_load(path, &c);
    check(c.hard_sync == 0 && c.release_debounce == 40, "  ...which read back");
    remove(path);
}

/* ToneGain and ToneSteep - the FX1/FX2 boosts' strength and slope
 * (ez2/tone.h): 100 / off by default, read, written, read back. */
static void test_tone(void)
{
    const char *path = tmp_path();
    ez2_portcfg c;
    char text[8192];
    FILE *f;
    size_t n;

    ez2_portcfg_defaults(&c);
    check(c.tone_gain == 100 && c.tone_steep == 0,
          "the boosts are 2EZConfig's 1.0x on 6 dB/oct shelves by default");
    write_text(path, "[Port]\nToneGain = 150\nToneSteep = on\n");
    check(ez2_portcfg_load(path, &c) == 1 && c.tone_gain == 150 && c.tone_steep == 1,
          "ToneGain = 150 and ToneSteep = on read");
    write_text(path, "[Port]\nToneGain = 301\n");
    ez2_portcfg_defaults(&c);
    ez2_portcfg_load(path, &c);
    check(c.tone_gain == 100, "a ToneGain past 300 is ignored");
    c.tone_gain = 0;
    c.tone_steep = 1;
    check(ez2_portcfg_save(path, &c) == 1, "a settings file with both writes");
    f = fopen(path, "rb");
    n = f ? fread(text, 1, sizeof text - 1, f) : 0;
    if (f) fclose(f);
    text[n] = 0;
    check(strstr(text, "ToneGain    = 0") != 0 && strstr(text, "ToneSteep   = on") != 0,
          "  ...and carries both");
    ez2_portcfg_defaults(&c);
    ez2_portcfg_load(path, &c);
    check(c.tone_gain == 0 && c.tone_steep == 1, "  ...which read back");
    remove(path);
}

/* Loudness, LoudnessTarget and LoudnessMaxBoost (ez2/loudness.h): imported /
 * game / 10 by default, read, written, read back; nonsense ignored. */
static void test_loudness(void)
{
    const char *path = tmp_path();
    ez2_portcfg c;
    char text[8192];
    FILE *f;
    size_t n;

    ez2_portcfg_defaults(&c);
    check(c.loudness == EZ2_LOUD_IMPORTED && c.loudness_target_game == 1 &&
          c.loudness_max_boost == 10,
          "user songs are levelled to the game's own level by default");
    write_text(path, "[Port]\nLoudness = ALL\nLoudnessTarget = -6.5\n"
                     "LoudnessMaxBoost = 6\n");
    check(ez2_portcfg_load(path, &c) == 1 && c.loudness == EZ2_LOUD_ALL &&
          c.loudness_target_game == 0 && c.loudness_target == -6.5 &&
          c.loudness_max_boost == 6,
          "Loudness = all, LoudnessTarget = -6.5, LoudnessMaxBoost = 6 read");
    write_text(path, "[Port]\nLoudness = loud\nLoudnessTarget = -6dB\n"
                     "LoudnessMaxBoost = 25\n");
    ez2_portcfg_defaults(&c);
    ez2_portcfg_load(path, &c);
    check(c.loudness == EZ2_LOUD_IMPORTED && c.loudness_target_game == 1 &&
          c.loudness_max_boost == 10, "an unknown mode, a target with a unit "
          "and a boost past 24 are ignored");
    c.loudness = EZ2_LOUD_OFF;
    c.loudness_target_game = 0;
    c.loudness_target = -9.0;
    c.loudness_max_boost = 0;
    check(ez2_portcfg_save(path, &c) == 1, "a settings file with all three writes");
    f = fopen(path, "rb");
    n = f ? fread(text, 1, sizeof text - 1, f) : 0;
    if (f) fclose(f);
    text[n] = 0;
    check(strstr(text, "Loudness    = off") != 0 &&
          strstr(text, "LoudnessTarget = -9.0") != 0 &&
          strstr(text, "LoudnessMaxBoost = 0") != 0, "  ...and carries them");
    ez2_portcfg_defaults(&c);
    ez2_portcfg_load(path, &c);
    check(c.loudness == EZ2_LOUD_OFF && !c.loudness_target_game &&
          c.loudness_target == -9.0 && c.loudness_max_boost == 0,
          "  ...which read back");
    c.loudness_target_game = 1;
    ez2_portcfg_save(path, &c);
    ez2_portcfg_defaults(&c);
    c.loudness_target_game = 0;
    ez2_portcfg_load(path, &c);
    check(c.loudness_target_game == 1, "LoudnessTarget = game round-trips");

    ez2_portcfg_defaults(&c);
    check(c.compressor == EZ2_COMP_OFF, "the compressor is off by default");
    write_text(path, "[Port]\nCompressor = Firm\n");
    check(ez2_portcfg_load(path, &c) == 1 && c.compressor == EZ2_COMP_FIRM,
          "Compressor = firm read");
    check(!c.warmth && !c.air && !c.width && !c.limiter, "and so is the rest of the chain");
    write_text(path, "[Port]\nWarmth = low\nAir = Medium\nWidth = high\nLimiter = loud\n");
    ez2_portcfg_load(path, &c);
    check(c.warmth == 1 && c.air == 2 && c.width == 3 && c.limiter == EZ2_LIMIT_LOUD, "its settings read");
    write_text(path, "[Port]\nCompressor = hard\n");
    ez2_portcfg_load(path, &c);
    check(c.compressor == EZ2_COMP_FIRM, "an unknown preset is ignored");
    c.compressor = EZ2_COMP_LIGHT;
    ez2_portcfg_save(path, &c);
    ez2_portcfg_defaults(&c);
    ez2_portcfg_load(path, &c);
    check(c.compressor == EZ2_COMP_LIGHT, "Compressor = light round-trips");
    check(c.warmth == 1 && c.air == 2 && c.width == 3 && c.limiter == EZ2_LIMIT_LOUD,
          "and the chain with it");

    ez2_portcfg_defaults(&c);
    check(c.attract_volume == 100, "the attract volume is the game's by default");
    check(c.attract_song == 1, "a song plays between titles by default");
    write_text(path, "[Port]\nAttractSong = off\n");
    check(ez2_portcfg_load(path, &c) == 1 && c.attract_song == 0 && ez2_portcfg_save(path, &c) &&
          ez2_portcfg_load(path, &c) == 1 && c.attract_song == 0, "...and it is kept off");
    check(c.song_tabs == 0, "the song select's tabs are short with a reader by default");
    write_text(path, "[Port]\nSongTabs = short\n");
    check(ez2_portcfg_load(path, &c) == 1 && c.song_tabs == 1 && ez2_portcfg_save(path, &c) &&
          ez2_portcfg_load(path, &c) == 1 && c.song_tabs == 1, "...and are kept short");
    write_text(path, "[Port]\nAttractVolume = 40\n");
    check(ez2_portcfg_load(path, &c) == 1 && c.attract_volume == 40,
          "AttractVolume = 40 read");
    write_text(path, "[Port]\nAttractVolume = 140\n");
    ez2_portcfg_load(path, &c);
    check(c.attract_volume == 40, "an AttractVolume past 100 is ignored");
    ez2_portcfg_save(path, &c);
    ez2_portcfg_defaults(&c);
    ez2_portcfg_load(path, &c);
    check(c.attract_volume == 40, "AttractVolume round-trips");

    ez2_portcfg_defaults(&c);
    check(c.perf_overlay == 0, "the performance overlay is off by default");
    write_text(path, "[Port]\nPerfOverlay = FULL\n");
    check(ez2_portcfg_load(path, &c) == 1 && c.perf_overlay == 2, "PerfOverlay = full read");
    c.perf_overlay = 1;
    ez2_portcfg_save(path, &c);
    ez2_portcfg_defaults(&c);
    ez2_portcfg_load(path, &c);
    check(c.perf_overlay == 1, "PerfOverlay = fps round-trips");
    remove(path);
}

int main(void)
{
    test_volume();
    test_cabinet_2026_10_03();
    test_tone();
    test_loudness();
    test_defaults();
    test_round_trip();
    test_partial_and_junk();
    test_missing();
    test_names();
    printf("%s\n", failures ? "FAILURES" : "all portcfg checks passed");
    return failures ? 1 : 0;
}

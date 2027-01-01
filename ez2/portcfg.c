/* The port's own settings file. See portcfg.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "portcfg.h"
#include "savefile.h"
#include "util.h"

#include "cfgdir.h"
#include "layout.h"
#include "loudness.h"
#include "master.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ez2_portcfg_defaults(ez2_portcfg *c)
{
    if (!c)
        return;
    c->wide     = 0;                 /* 640x480 - what the port did before */
    c->volume   = 100;               /* unity - what the mixer did before */
    c->vsync    = 1;
    c->hard_sync = 1;
    c->scenes   = 0;
    c->debounce = 8;
    c->release_debounce = 30;
    c->tone_gain = 100;              /* 2EZConfig's own default, 1.0x */
    c->tone_steep = 0;
    c->loudness = EZ2_LOUD_IMPORTED;
    c->loudness_target_game = 1;
    c->loudness_target = -6.0;
    c->loudness_max_boost = 10;
    c->compressor = EZ2_COMP_OFF;
    c->attract_volume = 100;
    c->attract_song = 1;
    c->perf_overlay = 0;
    c->update_check = 1;
    c->fullscreen = 0;               /* a window; the port has never grabbed
                                        the display without being asked */
    c->bga_mode = EZ2_BGA_COVER;
    c->ui_mode  = EZ2_UI_BG;
    c->audio    = EZ2_AUDIO_SHARED;  /* never take the card without being asked */
    c->audio_device[0] = 0;
    snprintf(c->card_reader, sizeof c->card_reader, "off");
    c->language[0] = 0;
    c->themes[0] = 0;
    c->adv_sound = -1;
    c->coins = -1;
}

int ez2_portcfg_path(char *out, size_t n)
{
    return ez2_cfgfile("settings.ini", out, n);
}

const char *ez2_portcfg_onoff_name(int on)
{
    return on ? "on" : "off";
}

const char *ez2_portcfg_fullscreen_name(int v)
{
    return v >= 2 ? "exclusive" : v ? "on" : "off";
}

const char *ez2_portcfg_bga_name(int m)
{
    return m == EZ2_BGA_NATIVE   ? "native"
         : m == EZ2_BGA_BACKDROP ? "backdrop"
                                 : "cover";
}

const char *ez2_portcfg_ui_name(int m)
{
    return m == EZ2_UI_CENTER ? "center"
         : m == EZ2_UI_COVER  ? "cover"
                              : "bg";
}

const char *ez2_portcfg_loudness_name(int m)
{
    return m == EZ2_LOUD_ALL      ? "all"
         : m == EZ2_LOUD_IMPORTED ? "imported"
                                  : "off";
}

const char *ez2_portcfg_comp_name(int m)
{
    return m == EZ2_COMP_HEAVY ? "heavy"
         : m == EZ2_COMP_PUNCH ? "punch"
         : m == EZ2_COMP_FIRM  ? "firm"
         : m == EZ2_COMP_LIGHT ? "light"
                               : "off";
}

const char *ez2_portcfg_tabs_name(int m)
{
    return m == 2 ? "full" : m == 1 ? "short" : "auto";
}

const char *ez2_portcfg_overlay_name(int m)
{
    return m == 2 ? "full" : m == 1 ? "fps" : "off";
}

const char *ez2_portcfg_audio_name(int m)
{
    return m == EZ2_AUDIO_ASIO      ? "asio"
         : m == EZ2_AUDIO_EXCLUSIVE ? "exclusive"
                                    : "shared";
}

/* ---- reading ------------------------------------------------------------ */

static int match(const char *key, const char *want)
{
    size_t i;

    for (i = 0; key[i] && want[i]; i++) {
        int a = key[i], b = want[i];
        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (a != b)
            return 0;
    }
    return key[i] == 0 && want[i] == 0;
}

/* A value that names one of a list, case-insensitively; -1 when it names
 * none of them, which leaves the field as it was. */
static int pick(const char *v, const char *const *names, int count)
{
    int i;

    for (i = 0; i < count; i++)
        if (match(v, names[i]))
            return i;
    return -1;
}

int ez2_portcfg_load(const char *path, ez2_portcfg *c)
{
    static const char *const kOnOff[] = { "off", "on" };
    static const char *const kBga[]   = { "cover", "native", "backdrop" };
    static const char *const kUi[]    = { "bg", "center", "cover" };
    static const char *const kAudio[] = { "shared", "exclusive", "asio" };
    static const char *const kLoud[]  = { "off", "imported", "all" };
    static const char *const kComp[]  = { "off", "light", "firm", "punch", "heavy" };
    static const char *const kAmount[] = { "off", "low", "medium", "high" };
    static const char *const kLimit[] = { "off", "clean", "loud" };
    static const char *const kPerf[]  = { "off", "fps", "full" };
    char line[256];
    FILE *f;

    if (!path || !c)
        return 0;
    f = fopen(path, "rb");
    if (!f)
        return 0;

    while (fgets(line, sizeof line, f)) {
        char *eq, *key, *val;
        int v;

        /* A comment runs to the end of the line, and a section header is
         * ignored - there is only one section and naming it is courtesy. */
        eq = strchr(line, ';');
        if (eq)
            *eq = 0;
        ez2_trim(line);
        if (line[0] == 0 || line[0] == '[' || line[0] == '#')
            continue;
        eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = 0;
        key = line;
        val = eq + 1;
        ez2_trim(key);
        ez2_trim(val);

        if (match(key, "Wide")) {
            v = atoi(val);
            if (v >= 0 && v <= 2)
                c->wide = v;
        } else if (match(key, "Fullscreen")) {
            /* Words, like every other value here - but a person writing 1 or
             * 0 by hand means the obvious thing and is not made to look it
             * up. Anything else is ignored, as everywhere else. */
            static const char *const kFull[] = { "off", "on", "exclusive" };

            v = pick(val, kFull, 3);
            if (v < 0 && (val[0] == '0' || val[0] == '1') && val[1] == 0)
                v = val[0] - '0';
            if (v >= 0)
                c->fullscreen = v;
        } else if (match(key, "BGA")) {
            v = pick(val, kBga, 3);
            if (v >= 0)
                c->bga_mode = v;
        } else if (match(key, "UI")) {
            v = pick(val, kUi, 3);
            if (v >= 0)
                c->ui_mode = v;
        } else if (match(key, "Audio")) {
            v = pick(val, kAudio, EZ2_AUDIO_COUNT);
            if (v >= 0)
                c->audio = v;
        } else if (match(key, "AudioDevice")) {
            snprintf(c->audio_device, sizeof c->audio_device, "%s", val);
        } else if (match(key, "CardReader")) {
            snprintf(c->card_reader, sizeof c->card_reader, "%s", val[0] ? val : "off");
        } else if (match(key, "Phones")) {
            v = pick(val, kOnOff, 2);
            if (v >= 0)
                c->phones = v;
        } else if (match(key, "Language")) {
            snprintf(c->language, sizeof c->language, "%s", val);
        } else if (match(key, "Themes")) {
            snprintf(c->themes, sizeof c->themes, "%s", val);
        } else if (match(key, "Volume")) {
            v = atoi(val);
            if (v >= 0 && v <= 100)
                c->volume = v;
        } else if (match(key, "ToneGain")) {
            v = atoi(val);
            if (v >= 0 && v <= 300)
                c->tone_gain = v;
        } else if (match(key, "ToneSteep")) {
            v = pick(val, kOnOff, 2);
            if (v < 0 && (val[0] == '0' || val[0] == '1') && val[1] == 0)
                v = val[0] - '0';
            if (v >= 0)
                c->tone_steep = v;
        } else if (match(key, "Loudness")) {
            v = pick(val, kLoud, EZ2_LOUD_MODES);
            if (v >= 0)
                c->loudness = v;
        } else if (match(key, "LoudnessTarget")) {
            char *end;
            double t = strtod(val, &end);

            if (match(val, "game"))
                c->loudness_target_game = 1;
            else if (end != val && *end == 0 && t >= -40.0 && t <= 0.0) {
                c->loudness_target_game = 0;
                c->loudness_target = t;
            }
        } else if (match(key, "LoudnessMaxBoost")) {
            v = atoi(val);
            if (v >= 0 && v <= 24)
                c->loudness_max_boost = v;
        } else if (match(key, "SongTabs")) {
            static const char *const kTabs[] = { "auto", "short", "full" };

            v = pick(val, kTabs, 3);
            if (v >= 0)
                c->song_tabs = v;
        } else if (match(key, "PerfOverlay")) {
            v = pick(val, kPerf, 3);
            if (v >= 0)
                c->perf_overlay = v;
        } else if (match(key, "UpdateCheck")) {
            v = pick(val, kOnOff, 2);
            if (v >= 0)
                c->update_check = v;
        } else if (match(key, "AttractSong")) {
            v = pick(val, kOnOff, 2);
            if (v >= 0)
                c->attract_song = v;
        } else if (match(key, "AttractVolume")) {
            v = atoi(val);
            if (v >= 0 && v <= 100)
                c->attract_volume = v;
        } else if (match(key, "Compressor")) {
            v = pick(val, kComp, EZ2_COMP_PRESETS);
            if (v >= 0)
                c->compressor = v;
        } else if (match(key, "Warmth") || match(key, "Air") || match(key, "Width")) {
            v = pick(val, kAmount, EZ2_MASTER_AMOUNTS);
            if (v >= 0)
                *(match(key, "Warmth") ? &c->warmth : match(key, "Air") ? &c->air : &c->width) = v;
        } else if (match(key, "Limiter")) {
            v = pick(val, kLimit, EZ2_LIMIT_MODES);
            if (v >= 0)
                c->limiter = v;
        } else if (match(key, "Debounce")) {
            v = atoi(val);
            if (v >= 0 && v <= 100)
                c->debounce = v;
        } else if (match(key, "ReleaseDebounce")) {
            v = atoi(val);
            if (v >= 0 && v <= 200)
                c->release_debounce = v;
        } else if (match(key, "Scenes")) {
            v = pick(val, kOnOff, 2);
            if (v < 0 && (val[0] == '0' || val[0] == '1') && val[1] == 0)
                v = val[0] - '0';
            if (v >= 0)
                c->scenes = v;
        } else if (match(key, "Vsync")) {
            v = pick(val, kOnOff, 2);
            if (v < 0 && (val[0] == '0' || val[0] == '1') && val[1] == 0)
                v = val[0] - '0';
            if (v >= 0)
                c->vsync = v;
        } else if (match(key, "HardSync")) {
            v = pick(val, kOnOff, 2);
            if (v < 0 && (val[0] == '0' || val[0] == '1') && val[1] == 0)
                v = val[0] - '0';
            if (v >= 0)
                c->hard_sync = v;
        } else if (match(key, "AttractSound")) {
            v = pick(val, kOnOff, 2);
            if (v < 0 && (val[0] == '0' || val[0] == '1') && val[1] == 0)
                v = val[0] - '0';
            if (v >= 0)
                c->adv_sound = v;
        } else if (match(key, "CreditCoins")) {
            v = atoi(val);
            if (v >= 0 && v <= 9)
                c->coins = v;
        }
        /* anything else: a key from a newer build, left alone */
    }
    fclose(f);
    return 1;
}

int ez2_portcfg_save(const char *path, const ez2_portcfg *c)
{
    ez2_savefile s;
    FILE *f;
    char target[16];

    if (!path || !c)
        return 0;
    if (c->loudness_target_game)
        snprintf(target, sizeof target, "game");
    else
        snprintf(target, sizeof target, "%.1f", c->loudness_target);
    f = ez2_savefile_open(&s, path);
    if (!f)
        return 0;

    fprintf(f,
        "; EZ2PORT settings - the port's own, not the game's.\n"
        "; Written by the TEST MENU's PORT SETTINGS page; safe to edit by hand.\n"
        "; The game's tree is never touched by any of this.\n"
        "\n"
        "[Port]\n"
        "; 0 = 640x480 (4:3), 1 = 854x480 (16:9, panels anchored to the\n"
        ";     edges, background fills the width), 2 = 4:3 in a big window\n"
        "Wide        = %d\n"
        "; off = a window the size Wide asks for, on = the whole display,\n"
        "; exclusive = the whole display in a mode of the window's size (a\n"
        "; CRT at 640x480: the swap goes to the screen, not a compositor)\n"
        "Fullscreen  = %s\n"
        "; what the PLAY screen's background does with the extra width:\n"
        ";   cover    fill it, cropping 60 rows top and bottom\n"
        ";   native   640x480 in the middle, black behind the panels\n"
        ";   backdrop the gutters filled, the middle untouched\n"
        "BGA         = %s\n"
        "; and what every OTHER screen does:\n"
        ";   bg       scale the backdrop only - the UI keeps its size (default)\n"
        ";   center   scale nothing; the 640 design, pillarboxed\n"
        ";   cover    scale the whole screen, which crops its headers\n"
        "UI          = %s\n"
        "; shared    the system mixer, like any other application\n"
        "; exclusive take the device outright - about 2.9 ms less output\n"
        ";           latency, and nothing else on the machine can make a sound\n"
        "; asio      an ASIO driver, Windows only. Needs one installed; falls\n"
        ";           back to shared if there is none\n"
        "Audio       = %s\n"
        "; which device, and what it looks like depends on Audio above:\n"
        ";   exclusive  Linux   an ALSA name - hw:1,0. Empty tries hw:0,0\n"
        ";   exclusive  Windows an endpoint number or part of its name\n"
        ";   asio               a driver number or part of its name\n"
        "; empty always means \"let the backend choose\"\n"
        "AudioDevice = %s\n"
        "; the native text's strings (text/strings.<lang>.ini beside the\n"
        "; executable; see TEXT.md). Empty = the game's own words\n"
        "Language    = %s\n"
        "; the enabled themes, in order (earlier wins), each a folder under\n"
        "; the config directory's themes/ - see MODDING.md. Empty = none\n"
        "Themes      = %s\n"
        "; the mixer's master gain, 0..100 percent. Every voice is summed\n"
        "; and the sum runs past full scale on a dense chart, where the\n"
        "; port rounds the peak off; this backs the whole mix down first\n"
        "Volume      = %d\n"
        "; how strong FX1's bass boost and FX2's treble boost are in play,\n"
        "; percent (2EZConfig's EQ gain): 100 = bass +3.9 dB, treble +3.4 dB;\n"
        "; 0 = the boosts make no sound\n"
        "ToneGain    = %d\n"
        "; on = the boosts use 12 dB/oct shelves (closer to the cabinet's\n"
        "; SoundBlaster Live!), off = the gentler 6 dB/oct\n"
        "ToneSteep   = %s\n"
        "; songs levelled by the loudness MEASURE LOUDNESS (test menu) put in\n"
        "; the songs folder's loudness.ini - a gain at playback, no file is\n"
        "; changed: off, imported (user songs to the game's level - the\n"
        "; game as shipped) or all (the game's own songs evened out too)\n"
        "Loudness    = %s\n"
        "; what level: game (the game's own median) or a LUFS figure for\n"
        "; play such as -6; previews keep the game's gap below play\n"
        "LoudnessTarget = %s\n"
        "; the most a quiet song is raised, dB (0..24)\n"
        "LoudnessMaxBoost = %d\n"
        "; the master chain, heard and set in the test menu (PORT SETTINGS >\n"
        "; SOUND > MASTER SOUND); none of it adds latency. A three-band\n"
        "; compressor, which evens out a song's quiet and loud stretches:\n"
        "; off, light, firm, punch (the hits stand out) or heavy\n"
        "Compressor  = %s\n"
        "; the bass's overtones, the treble and the stereo sides brought up:\n"
        "; off, low, medium or high\n"
        "Warmth      = %s\n"
        "Air         = %s\n"
        "Width       = %s\n"
        "; loud peaks turned down instead of cut: off, clean, or loud (keeps\n"
        "; more of the volume)\n"
        "Limiter     = %s\n"
        "; the volume before a START is taken - the title and the attract\n"
        "; cycle - as a percent of Volume; 100 = as loud as a game\n"
        "AttractVolume = %d\n"
        "; after a minute of the title with nobody there, one of the game's\n"
        "; easy 5K Standard songs plays itself for half a minute\n"
        "AttractSong = %s\n"
        "; the song select's categories: full is the game's own; short has no\n"
        "; levels, no letters and none that is empty, and a tab a player with\n"
        "; the songs they played last; auto is short with a card reader\n"
        "SongTabs    = %s\n"
        "; frame rate and pacing in a corner of every screen, play included:\n"
        "; off, fps (the last second) or full (and the swap, the play\n"
        "; clock, the audio path) - the test menu's BENCHMARK page measures\n"
        "PerfOverlay = %s\n"
        "; at launch, ask GitHub whether a newer release is out and say so on\n"
        "; the title; nothing is installed without the UPDATES page's button\n"
        "UpdateCheck = %s\n"
        "; the NFC card reader: off, auto (find it), or its serial port\n"
        "; (COM3, /dev/ttyACM0), or two, one a player (COM3, COM4). auto finds\n"
        "; both. A card brings its player's options\n"
        "CardReader  = %s\n"
        "; phones on this machine's network, with the EZ2PORT Card app, see the\n"
        "; scores, the players and the song being played, and a player their own\n"
        "; settings, and sign in without a card reader. A phone without the app,\n"
        "; an iPhone too: hold START on the mode select and scan the code.\n"
        "; Windows asks once whether ez2phones may use the network\n"
        "Phones      = %s\n"
        "; the swap waits for the screen's refresh: one whole frame per\n"
        "; refresh on the cabinet's 60 Hz screen, no tearing\n"
        "Vsync       = %s\n"
        "; after each presented frame in play, wait for the graphics card to\n"
        "; finish it, so the frame lands on the refresh (\"hard GPU sync\")\n"
        "HardSync    = %s\n"
        "; a theme's scenes (EZ2SKIN projects its screens name) may draw;\n"
        "; off by default: they run on the graphics card inside the game\n"
        "Scenes      = %s\n"
        "; milliseconds after a press or release during which a second edge\n"
        "; on the same input is a worn switch's chatter, not a hit; 0 = off\n"
        "Debounce    = %d\n"
        "; milliseconds after a release during which a new press of the same\n"
        "; input is its switch springing back (a pedal), not a hit; 0 = off\n"
        "ReleaseDebounce = %d\n"
        "; the TEST MENU's GAME OPTION page, kept here since the game's own\n"
        "; EZ2AC.ini is never written. Delete a line to fall back to that ini\n"
        "; on = Title.wav plays on the attract screen with no coin in\n"
        "%s%s%s"
        "; coins per credit, 0 = free play\n"
        "%s%s%s",
        c->wide,
        ez2_portcfg_fullscreen_name(c->fullscreen),
        ez2_portcfg_bga_name(c->bga_mode),
        ez2_portcfg_ui_name(c->ui_mode),
        ez2_portcfg_audio_name(c->audio),
        c->audio_device,
        c->language,
        c->themes,
        c->volume,
        c->tone_gain,
        ez2_portcfg_onoff_name(c->tone_steep),
        ez2_portcfg_loudness_name(c->loudness),
        target,
        c->loudness_max_boost,
        ez2_portcfg_comp_name(c->compressor),
        ez2_amount_name(c->warmth),
        ez2_amount_name(c->air),
        ez2_amount_name(c->width),
        ez2_limit_name(c->limiter),
        c->attract_volume,
        ez2_portcfg_onoff_name(c->attract_song),
        ez2_portcfg_tabs_name(c->song_tabs),
        ez2_portcfg_overlay_name(c->perf_overlay),
        ez2_portcfg_onoff_name(c->update_check),
        c->card_reader,
        ez2_portcfg_onoff_name(c->phones),
        ez2_portcfg_onoff_name(c->vsync),
        ez2_portcfg_onoff_name(c->hard_sync),
        ez2_portcfg_onoff_name(c->scenes),
        c->debounce,
        c->release_debounce,
        c->adv_sound >= 0 ? "AttractSound = " : "; AttractSound = on",
        c->adv_sound >= 0 ? ez2_portcfg_onoff_name(c->adv_sound) : "",
        "\n",
        c->coins >= 0 ? "CreditCoins = " : "; CreditCoins = 0",
        c->coins >= 0 ? (const char *[]){"0","1","2","3","4","5","6","7","8","9"}[c->coins] : "",
        "\n");

    return ez2_savefile_commit(&s);
}

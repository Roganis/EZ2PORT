/* Keysound playback on SDL3 audio.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * The seam's sound API is shaped like the original's, and for the case that
 * occurs the original's shape is: playing a sample again RESTARTS it rather
 * than layering a second copy. Precisely (REQUESTS.md, 2026-09-03, read from
 * the bytes): a channel is `entries[lane]` (../../src/kezplayerslots.cpp:248),
 * one per lane; a retrigger of the same sample id on the same lane hits
 * m40fbf0 @0x40fbf0's early `if (w == a->field_0x0c) return 1`, keeps its
 * voice, and m40f520 @0x40f520 then STOPS, REWINDS and PLAYS that voice
 * (KSample slots 5 then 4: buffer Stop + SetCurrentPosition(0), then Play).
 * That is a cut and restart, which is what this file does.
 *
 * Where the original differs - and this file does NOT model it - is a STATIC
 * sample bound on TWO lanes at once: a static sample owns two DirectSound
 * buffers (the loader's and a duplicate), each lane's bind steps a
 * round-robin over them, so two lanes firing one sample overlap on two
 * voices and a third cuts the first. A streamed sample has one voice and is
 * always cut. Single-lane retriggers, the common case, are identical.
 *
 * So an EzSound is one voice. Mixing happens in the audio callback; the game
 * thread only ever flips a voice's cursor back to zero.
 *
 * WHY THE AUDIO CLOCK MATTERS HERE. A rhythm game's notion of "now" has to be
 * what the player HEARS, not what the game loop believes. ezAudioTimeMs counts
 * frames the device has actually consumed, so a stall in the render loop moves
 * the picture and never the music. Using ezTimeMs instead would let a dropped
 * frame silently shift every judgement.
 *
 * BACKEND-INDEPENDENT, and here for the same reason the input layer is: there
 * is not one GL call in it. It was gl_audio.c, which meant the SDL_Renderer
 * fallback had no sound and so could not run the player at all.
 */
#include "../platform.h"
#include "../../ez2/scenetrace.h"
#include "ezinspect.h"
#include "../../ez2/ssf.h"
#include "../../ez2/soundpack.h"
#include "../../ez2/tone.h"
#include "../../ez2/master.h"
#include "../../ez2/framestats.h"
#include "../../ez2/alsadev.h"
#include "ezwasapi.h"
#include "ezasio.h"

#include <SDL3/SDL.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define OUT_RATE     44100
/* HOW MANY FRAMES THE DEVICE BUFFERS. Every sound the game starts is heard one
 * buffer later at worst, and on a rhythm game that is felt directly - the key
 * goes down and the note answers late. SDL's default is chosen for
 * glitch-resistance, not latency.
 *
 * **128 frames = 2.90 ms at 44.1 kHz**, measured 2026-08-31 rather than
 * guessed. The three candidates were run through a real chart with the BGA
 * while every core was saturated, and `pw-top` watched for xruns:
 *
 *     256 frames  5.80 ms   ERR 0   mixer 17.0us of its budget
 *     128 frames  2.90 ms   ERR 0   mixer  6.4us, wait ratio 0.07
 *      64 frames  1.45 ms   ERR 6   <- glitches
 *
 * So 128 halves the latency of the 256 this started at and still holds under
 * full CPU load, with the failure a clear factor of two below it. If a slower
 * machine crackles, RAISE this back to 256 - that is the whole fix.
 *
 * It does not affect JUDGEMENT, which reads ezAudioTimeMs and already
 * subtracts what is still queued - only what the player hears. */
#define OUT_FRAMES   "128"
/* THE VOICE REGISTRY GROWS. It was a fixed 256, and a sound that did not fit
 * still loaded and still set `playing` - the mixer simply never walked it, so
 * it was silent for the rest of the session with nothing to show for it.
 * 3010 of the 12,358 shipped charts name more than 256 samples in their .ezi
 * and the worst names 2014, so a QUARTER of the library lost keysounds, and
 * lost more of them the denser the chart. There is no good ceiling here; the
 * array grows instead. */
#define VOICES_MIN   256

struct EzSound {
    /* The whole .ssf file - OWNED by a loaded sound, and NULL on a CHANNEL,
     * which borrows the sound it is bound to (see ezSoundChannel). */
    unsigned char *bytes;
    ez2_ssf        ssf;
    size_t         frames;
    /* Playback state, touched by both threads under g_lock. */
    size_t         cursor;     /* next frame to mix; frames == stopped */
    int            playing;
    int            loop;
    int            held;       /* started, and waiting for a picture: ezSoundHold */
    float          gain_l, gain_r;   /* the level and pan, trim included */
    float          trim;             /* ezSoundTrim's, linear; 1 = none */
    /* Where it sits in g_voices, and in g_active (-1: not there) - so a
     * free and a stop never search (PERF-REVIEW.md P7, M5). */
    int            slot;
    int            active;
    /* The paths, only on a sound that read a file (a channel has none):
     * 1.5 KB that every channel used to carry inline, and the mixer walked
     * across. */
    struct EzSoundPaths *paths;
};

struct EzSoundPaths {
    /* the scene tracer's (ez2/scenetrace.h): the game path, for the play
     * event */
    char tpath[512];
    /* the file it was read from, for the inspector's hot reload */
    char file[1024];
};

static const char *tpath_of(const EzSound *s)
{
    return s->paths ? s->paths->tpath : "";
}

static SDL_AudioStream *g_stream;
/* "AUDIO IS UP", which is not the same as "g_stream exists" any more. The
 * Windows exclusive path never opens an SDL stream at all - ezwasapi.c owns
 * the device - so a `!g_stream` guard would have made every sound load call
 * ezAudioInit again, leaking a mutex per keysound. One flag, set by whichever
 * path succeeded. */
static int              g_audio_up;
static SDL_Mutex       *g_lock;
static EzSound        **g_voices;
static int              g_voice_count;
static int              g_voice_cap;
/* THE VOICES SOUNDING. The mixer walks only these; a chart registers two
 * thousand samples and their channels, a frame sounds a few dozen. Room is
 * reserved as sounds register (never past g_voice_cap), so starting one is
 * never an allocation. All under g_lock. */
static EzSound        **g_active;
static int              g_active_count;
static int              g_hold;

static void activate(EzSound *s)
{
    if (s->active < 0) {
        s->active = g_active_count;
        g_active[g_active_count++] = s;
    }
}

static void deactivate(EzSound *s)
{
    if (s->active >= 0) {
        EzSound *last = g_active[--g_active_count];

        g_active[s->active] = last;
        last->active = s->active;
        s->active = -1;
    }
}

/* Register `s` (under g_lock): 1 if it fits. The registry and the active
 * list grow together, here, at load. */
static int voice_register(EzSound *s)
{
    if (g_voice_count == g_voice_cap) {
        int cap = g_voice_cap ? g_voice_cap * 2 : VOICES_MIN;
        EzSound **grown = (EzSound **)realloc(g_voices, (size_t)cap * sizeof *grown);
        EzSound **act;

        if (!grown)
            return 0;
        g_voices = grown;
        act = (EzSound **)realloc(g_active, (size_t)cap * sizeof *act);
        if (!act)
            return 0;
        g_active = act;
        g_voice_cap = cap;
    }
    s->slot = g_voice_count;
    s->active = -1;
    g_voices[g_voice_count++] = s;
    return 1;
}

static void voice_unregister(EzSound *s)
{
    deactivate(s);
    if (s->slot >= 0 && s->slot < g_voice_count && g_voices[s->slot] == s) {
        EzSound *last = g_voices[--g_voice_count];

        g_voices[s->slot] = last;
        last->slot = s->slot;
    }
    s->slot = -1;
}

static float s16(const unsigned char *p)
{
    return (float)(short)(unsigned short)(p[0] | (p[1] << 8)) / 32768.0f;
}
static Uint64           g_frames_mixed;
/* The master gain (ezAudioMasterVolume), read by the mixer thread; a float
 * store is atomic enough for a knob. */
static float            g_master = 1.0f;
static int              g_master_pct = 100;

void ezAudioMasterVolume(int percent)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    g_master_pct = percent;
    g_master = (float)percent / 100.0f;
}

int ezAudioMasterVolumeGet(void)
{
    return g_master_pct;
}

/* The effector's tone shelves (ez2/tone.h). The game thread writes what it
 * wants under the voice lock; mix_into copies it across while it holds that
 * lock anyway, and the filter state itself is only ever the mixer's. */
static ez2_tone         g_tone;
static double           g_tone_bass, g_tone_treble;
static int              g_tone_steep;

void ezAudioTone(double bass_db, double treble_db)
{
    if (g_lock) SDL_LockMutex(g_lock);
    g_tone_bass = bass_db;
    g_tone_treble = treble_db;
    if (g_lock) SDL_UnlockMutex(g_lock);
}

void ezAudioToneSteep(int steep)
{
    if (g_lock) SDL_LockMutex(g_lock);
    g_tone_steep = steep ? 1 : 0;
    if (g_lock) SDL_UnlockMutex(g_lock);
}

/* The master chain (ez2/master.h), the same arrangement: the game thread says
 * what it wants under the lock, the mixer changes over to it there, and the
 * state is only ever the mixer's. A page that shows meters gets them the other
 * way: gathered by the mixer, added up here under the lock, taken by the page. */
static ez2_master        g_chain;
static ez2_master_set    g_chain_want;
static int               g_metering;
static ez2_master_meters g_meters;

void ezAudioMaster(const ez2_master_set *set)
{
    if (g_lock) SDL_LockMutex(g_lock);
    g_chain_want = *set;
    if (g_lock) SDL_UnlockMutex(g_lock);
}

void ezAudioMasterMeter(int on)
{
    if (g_lock) SDL_LockMutex(g_lock);
    g_metering = on != 0;
    ez2_master_meters_reset(&g_meters);
    if (g_lock) SDL_UnlockMutex(g_lock);
}

void ezAudioMasterRead(ez2_master_meters *out)
{
    if (g_lock) SDL_LockMutex(g_lock);
    *out = g_meters;
    ez2_master_meters_reset(&g_meters);
    if (g_lock) SDL_UnlockMutex(g_lock);
}

static void meters_add(ez2_master_meters *to, const ez2_master_meters *m)
{
    int b;

    if (m->in_peak > to->in_peak) to->in_peak = m->in_peak;
    if (m->out_peak > to->out_peak) to->out_peak = m->out_peak;
    to->in_sum += m->in_sum;
    to->out_sum += m->out_sum;
    to->frames += m->frames;
    for (b = 0; b < EZ2_COMP_BANDS; b++)
        if (m->band_gr[b] < to->band_gr[b]) to->band_gr[b] = m->band_gr[b];
    if (m->limit_gr < to->limit_gr) to->limit_gr = m->limit_gr;
}

static void meter_level(const float *lr, int frames, float gain, double *peak, double *sum)
{
    int i;

    for (i = 0; i < frames * 2; i++) {
        double v = lr[i] * gain, a = v < 0.0 ? -v : v;

        if (a > *peak)
            *peak = a;
        *sum += v * v;
    }
}

/* THE OUTPUT STAGE. A dense chart puts dozens of voices on one frame and the
 * sum runs past full scale; a hard clamp there is a flat top on every such
 * peak, heard as a crackle on the loud bars (the owner, 2026-09-05). The
 * master gain is the operator's way to keep the sum in range, the chain's
 * limiter another; what still goes over is rounded with a soft knee
 * (ez2_master_knee). Below the knee nothing is touched, which is why it is
 * safe to leave on. */

/* DirectSound works in hundredths of a decibel, and the engine hands the seam
 * those units unchanged (see platform.h). */
static float db100_to_gain(int db100)
{
    if (db100 <= -10000)
        return 0.0f;
    return SDL_powf(10.0f, (float)db100 / 2000.0f);
}

/* THE MIXER, lifted out of the SDL callback so a second output path can use
 * it. The Windows exclusive backend runs its own render thread against its own
 * IAudioClient (../common/ezwasapi.h explains why it has to), and a mixer that
 * only existed inside an SDL callback would have meant two of them - which on
 * this codebase's own evidence means two that drift: ez2render's offline mixer
 * and this one disagreed about where a sample ends until the rule moved into
 * ez2/ssf.h, and that bug cut every 22.05 kHz sample in half.
 *
 * `out` is want_frames * 2 floats and is assumed already zeroed. Takes the
 * voice lock itself, so either thread may call it. */
/* THE MIXER'S OWN TIMING (BENCHMARK-ROADMAP.md P5), under the voice lock:
 * when each mix call came and how many frames it was asked for. Every
 * backend asks through mix_into, so this is the device's period as it
 * really arrives, whichever path is live. A call that came more than two
 * periods after the last one is LATE - the device ran on what it had queued,
 * or ran dry; the port cannot tell those apart from here on every backend,
 * so it counts lateness, not underruns. */
#define MIXCALL_RING 512
static double g_mc_int[MIXCALL_RING];
static unsigned g_mc_head, g_mc_count, g_mc_late, g_mc_calls;
static Uint64 g_mc_last_ns;
static int    g_mc_frames;
/* the drift window: the device clock and the wall clock at its start */
static double g_drift_dev0 = -1.0, g_drift_wall0;

static void mixcall_note(int want_frames)
{
    Uint64 now = SDL_GetTicksNS();

    if (g_mc_last_ns && now > g_mc_last_ns) {
        double d = (double)(now - g_mc_last_ns) / 1e6;
        double per = g_mc_frames > 0 ? g_mc_frames * 1000.0 / OUT_RATE : 0.0;

        g_mc_int[g_mc_head] = d;
        g_mc_head = (g_mc_head + 1) % MIXCALL_RING;
        if (g_mc_count < MIXCALL_RING)
            g_mc_count++;
        if (per > 0.0 && d > per * 2.0)
            g_mc_late++;
    }
    g_mc_last_ns = now;
    g_mc_frames = want_frames;
    g_mc_calls++;
}

static void mix_into(float *mix, int want_frames)
{
    int i, v, metering;

    SDL_LockMutex(g_lock);
    mixcall_note(want_frames);
    for (v = 0; v < g_active_count; ) {
        EzSound *s = g_active[v];

        if (!s->playing || !s->ssf.data) {
            deactivate(s);               /* the last one moved into `v` */
            continue;
        }
        if (s->held) {
            v++;
            continue;
        }
        /* THE COMMON CASE, DIRECT: 16-bit PCM at the output's own rate -
         * 93 % of the shipped samples - read a run at a time, with the very
         * arithmetic ez2_ssf_sample does (so the mix is the same to the
         * bit), and no per-frame calls. Everything else takes the general
         * path below. */
        if (s->ssf.bits == 16 && s->ssf.sample_rate == OUT_RATE &&
            s->ssf.channels >= 1) {
            const size_t ba = (size_t)s->ssf.block_align;
            const int stereo = s->ssf.channels >= 2;

            i = 0;
            while (i < want_frames) {
                const unsigned char *p;
                size_t n, k;

                if (s->cursor >= s->frames) {
                    if (!s->loop || s->frames == 0) { s->playing = 0; break; }
                    s->cursor = 0;
                }
                n = s->frames - s->cursor;
                if (n > (size_t)(want_frames - i))
                    n = (size_t)(want_frames - i);
                p = s->ssf.data + s->cursor * ba;
                for (k = 0; k < n; k++, p += ba) {
                    float l = s16(p), r = stereo ? s16(p + 2) : l;

                    mix[(i + (int)k) * 2]     += l * s->gain_l;
                    mix[(i + (int)k) * 2 + 1] += r * s->gain_r;
                }
                s->cursor += n;
                i += (int)n;
            }
            if (s->playing)
                v++;
            else
                deactivate(s);
            continue;
        }

        for (i = 0; i < want_frames; i++) {
            size_t src;
            float l, r;

            /* WHERE IN THE SOURCE this output frame reads from, and
             * whether the sample has run out - ez2/ssf.h, which both
             * mixers now share.
             *
             * This used to stop at `cursor >= s->frames`, testing an
             * OUTPUT position against a SOURCE length. Right at 44.1 kHz
             * and wrong for everything else: a 22.05 kHz sample was cut at
             * exactly half its length. 8% of the library is 22.05 kHz -
             * but m-police is 48%, and its pads and guitar stopped
             * mid-hold, which is how it was found. ez2render's offline
             * mixer always tested the source position, so a rendered WAV
             * was right and the game was wrong; sharing the rule is what
             * stops the two drifting again. */
            src = ez2_ssf_src_frame(s->cursor, s->ssf.sample_rate,
                                    OUT_RATE);
            if (src >= s->frames) {
                if (!s->loop) { s->playing = 0; break; }
                s->cursor = 0;
                src = 0;
            }

            /* Any width the parser takes (ez2_ssf_sample); a mono sample
             * reads channel 0 for both sides. */
            l = ez2_ssf_sample(&s->ssf, src, 0);
            r = ez2_ssf_sample(&s->ssf, src, 1);
            mix[i * 2]     += l * s->gain_l;
            mix[i * 2 + 1] += r * s->gain_r;
            s->cursor++;
        }
        if (s->playing)
            v++;
        else
            deactivate(s);
    }
    g_frames_mixed += (Uint64)want_frames;
    if (g_tone.rate == 0.0 || g_tone.steep != g_tone_steep)
        ez2_tone_init(&g_tone, OUT_RATE, g_tone_steep);
    ez2_tone_set(&g_tone, g_tone_bass, g_tone_treble);
    if (g_chain.rate == 0.0)
        ez2_master_init(&g_chain, OUT_RATE, &g_chain_want);
    else
        ez2_master_change(&g_chain, &g_chain_want);
    metering = g_chain.metering = g_metering;
    SDL_UnlockMutex(g_lock);

    /* The chain on the voices' sum - each already carrying its loudness trim -
     * and BEFORE the tone shelves, so the compressor never pushes back a boost
     * the player pressed for. Off costs nothing. */
    if (metering) {
        ez2_master_meters_reset(&g_chain.m);
        meter_level(mix, want_frames, g_master, &g_chain.m.in_peak, &g_chain.m.in_sum);
    }
    ez2_master_effects(&g_chain, mix, want_frames);

    /* The tone shelves on the whole sum, where the cabinet's card had its
     * tone controls - after every voice, before the output stage. A boost
     * can lift a peak past full scale; the limiter and the knee have it. */
    ez2_tone_process(&g_tone, mix, want_frames);

    /* The master gain, the limiter, then the knee; a wrapped sample is a
     * click, so the range is still enforced after it. */
    {
        float g = g_master;

        for (i = 0; i < want_frames * 2; i++)
            mix[i] *= g;
        ez2_master_limit(&g_chain, mix, want_frames);
        for (i = 0; i < want_frames * 2; i++) {
            float v = ez2_master_knee(mix[i]);

            if (v >  1.0f) v =  1.0f;
            if (v < -1.0f) v = -1.0f;
            mix[i] = v;
        }
    }
    if (metering) {
        meter_level(mix, want_frames, 1.0f, &g_chain.m.out_peak, &g_chain.m.out_sum);
        g_chain.m.frames = want_frames;
        SDL_LockMutex(g_lock);
        meters_add(&g_meters, &g_chain.m);
        SDL_UnlockMutex(g_lock);
    }
}

static void SDLCALL feed(void *userdata, SDL_AudioStream *stream,
                         int additional, int total)
{
    static float mix[4096 * 2];
    int want_frames;
    (void)userdata; (void)total;

    while (additional > 0) {
        want_frames = additional / (int)(sizeof(float) * 2);
        if (want_frames <= 0)
            break;
        if (want_frames > 4096)
            want_frames = 4096;

        memset(mix, 0, (size_t)want_frames * 2 * sizeof(float));
        mix_into(mix, want_frames);

        SDL_PutAudioStreamData(stream, mix,
                               want_frames * (int)(sizeof(float) * 2));
        additional -= want_frames * (int)(sizeof(float) * 2);
    }
}

/* WHICH PATH, chosen before ezAudioInit. `g_want` is what was asked for and
 * `g_live` is what actually happened - they differ whenever a fallback fired,
 * and the settings page reports the second. */
static char g_excl_dev[64];
static int  g_want = EZ_AUDIO_SHARED;
static int  g_live = EZ_AUDIO_SHARED;

void ezAudioBackend(int backend, const char *device)
{
    if (backend < EZ_AUDIO_SHARED || backend > EZ_AUDIO_ASIO)
        backend = EZ_AUDIO_SHARED;
#ifndef _WIN32
    if (backend == EZ_AUDIO_ASIO) {
        /* ASIO IS A WINDOWS THING AND SAYING SO IS THE POINT. A settings file
         * carried from a cabinet to a Linux box will name it; silently
         * playing shared would leave someone wondering why it sounds the
         * same, so it is one line and then the honest fallback. */
        SDL_Log("ezAudio: Audio = asio is Windows-only; using the shared "
                "device");
        backend = EZ_AUDIO_SHARED;
    }
#endif
    g_want = backend;
    if (device && device[0])
        SDL_strlcpy(g_excl_dev, device, sizeof g_excl_dev);
    else
        g_excl_dev[0] = 0;
}

void ezAudioExclusiveDevice(const char *device)
{
    ezAudioBackend(device && device[0] ? EZ_AUDIO_EXCLUSIVE : EZ_AUDIO_SHARED,
                   device);
}

/* The two files, into ez2/alsadev.c's parser. Reading them here and parsing
 * there is the project's usual split: the I/O needs a machine, the format does
 * not, so the format is tested on a build box (tests/test_audiodev.c). */
static char *slurp(const char *path)
{
    SDL_IOStream *io = SDL_IOFromFile(path, "r");
    char *buf;
    size_t n;

    if (!io)
        return 0;
    buf = (char *)SDL_malloc(8192);
    if (!buf) {
        SDL_CloseIO(io);
        return 0;
    }
    n = SDL_ReadIO(io, buf, 8191);
    buf[n] = 0;
    SDL_CloseIO(io);
    return buf;
}

int ezAudioDevicesFor(int backend, EzAudioDevice *out, int max)
{
    ez2_alsadev list[EZ2_ALSA_MAX];
    char *pcm, *cards;
    int n, i;

    if (!out || max <= 0)
        return 0;
#ifdef _WIN32
    if (backend == EZ_AUDIO_ASIO)
        return ezAsioDevices(out, max);
    /* A Windows endpoint has no /proc and no `hw:` name - it has a GUID and a
     * friendly name, and ezwasapi.h says how one is asked for. */
    return ezWasapiDevices(out, max);
#else
    if (backend == EZ_AUDIO_ASIO)
        return 0;              /* there are none here, which is the answer */
#endif
    pcm = slurp("/proc/asound/pcm");
    if (!pcm)
        return 0;                 /* no ALSA here, which is a real answer */
    cards = slurp("/proc/asound/cards");

    n = ez2_alsadev_parse(pcm, cards, list, EZ2_ALSA_MAX);
    SDL_free(pcm);
    if (cards)
        SDL_free(cards);

    if (n > max)
        n = max;
    for (i = 0; i < n; i++) {
        SDL_strlcpy(out[i].id, list[i].id, sizeof out[i].id);
        SDL_strlcpy(out[i].name, list[i].name, sizeof out[i].name);
    }
    return n;
}

/* The list for whichever backend was SELECTED - which is what a settings page
 * showing "AUDIO DEVICE" under an "AUDIO" row wants. */
int ezAudioDevices(EzAudioDevice *out, int max)
{
    return ezAudioDevicesFor(g_want, out, max);
}

int ezAudioActiveBackend(void)
{
    return g_live;
}

int ezAudioAcquiredExclusive(void)
{
    return g_live == EZ_AUDIO_EXCLUSIVE || g_live == EZ_AUDIO_ASIO;
}

static int audio_open(int exclusive)
{
    SDL_AudioSpec spec;

    spec.format   = SDL_AUDIO_F32;
    spec.channels = 2;
    spec.freq     = OUT_RATE;
    /* Ask for a small device buffer BEFORE opening - see OUT_FRAMES. The
     * hint is advisory; a backend free to ignore it simply keeps its own. */
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, OUT_FRAMES);
    if (exclusive) {
        /* Empty means "the backend chooses", and on ALSA that is card zero -
         * the historical default. It used to be substituted by the caller;
         * now that a backend can be selected without naming a device, the
         * default belongs here, where the backend is. */
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "alsa");
        SDL_SetHint(SDL_HINT_AUDIO_ALSA_DEFAULT_PLAYBACK_DEVICE,
                    g_excl_dev[0] ? g_excl_dev : "hw:0,0");
    } else {
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, NULL);
        SDL_SetHint(SDL_HINT_AUDIO_ALSA_DEFAULT_PLAYBACK_DEVICE, NULL);
    }
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        SDL_Log("ezAudioInit: %s", SDL_GetError());
        return 0;
    }
    g_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,
                                         &spec, feed, 0);
    if (!g_stream) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return 0;
    }
    return 1;
}

/* WHAT THE MACHINE ACTUALLY HAS, printed after a failure. It was three
 * near-identical blocks - two of them reading /proc by hand - and the useful
 * part is the same every time: the id a person types, and the name they
 * recognise it by. */
static void log_devices(int backend, const char *what)
{
    EzAudioDevice devs[16];
    int n = ezAudioDevicesFor(backend, devs, 16), i;

    if (n == 0) {
        SDL_Log("ezAudioInit: this machine has no %s at all", what);
        return;
    }
    SDL_Log("ezAudioInit: %s on this machine:", what);
    for (i = 0; i < n; i++)
        SDL_Log("ezAudioInit:   [%s] %s", devs[i].id, devs[i].name);
}

/* The output, opened by the chosen path or the shared fallback; g_live says
 * which. 0 = no output at all. */
static int open_output(void)
{
    /* THE CHOSEN PATH FIRST, SHARED AS THE FALLBACK - always, and for every
     * backend. The device is genuinely taken: if anything else already holds
     * it, or the driver is not installed, or the card will not do 44.1 kHz,
     * the open fails - and a game that refused to START over that would be
     * worse than one a few milliseconds slower. Every failure says what it
     * was and lists what the machine actually has, because "it is quieter
     * than I expected" is not a diagnosis anyone can act on. */
#ifdef _WIN32
    if (g_want == EZ_AUDIO_ASIO) {
        if (ezAsioOpen(g_excl_dev, OUT_RATE, mix_into)) {
            g_live = EZ_AUDIO_ASIO;
            return 1;
        }
        SDL_Log("ezAudioInit: ASIO unavailable (%s) - falling back to the "
                "shared device", ezAsioError());
        log_devices(EZ_AUDIO_ASIO, "ASIO drivers");
    }
#endif
    if (g_want == EZ_AUDIO_EXCLUSIVE) {
#ifdef _WIN32
        /* WASAPI EXCLUSIVE, which is a whole second output path rather than a
         * hint - SDL's WASAPI backend has no exclusive mode at all. On success
         * SDL's audio subsystem is never started: the render thread in
         * ezwasapi.c owns the device and pulls straight from mix_into. */
        if (ezWasapiOpen(g_excl_dev, OUT_RATE, mix_into)) {
            SDL_Log("ezAudioInit: exclusive - %s taken outright, no system "
                    "mixer in the path",
                    g_excl_dev[0] ? g_excl_dev : "the default endpoint");
            g_live = EZ_AUDIO_EXCLUSIVE;
            return 1;
        }
        SDL_Log("ezAudioInit: exclusive %s unavailable (%s) - "
                "falling back to the shared device",
                g_excl_dev[0] ? g_excl_dev : "default", ezWasapiError());
        log_devices(EZ_AUDIO_EXCLUSIVE, "playback endpoints");
#else
        if (audio_open(1)) {
            SDL_ResumeAudioStreamDevice(g_stream);
            g_live = EZ_AUDIO_EXCLUSIVE;
            return 1;
        }
        SDL_Log("ezAudioInit: exclusive %s unavailable (%s) - "
                "falling back to the shared device", g_excl_dev, SDL_GetError());
        /* And say WHICH cards there are, because the usual cause is naming
         * the wrong one - hw:0,0 is HDMI on a lot of machines - and the
         * second is something else holding it. */
        log_devices(EZ_AUDIO_EXCLUSIVE, "sound cards");
#endif
    }
    if (!audio_open(0)) {
        SDL_Log("ezAudioInit: OpenAudioDeviceStream: %s", SDL_GetError());
        return 0;
    }
    SDL_ResumeAudioStreamDevice(g_stream);
    g_live = EZ_AUDIO_SHARED;
    return 1;
}

static void close_output(void)
{
#ifdef _WIN32
    ezAsioClose();
    ezWasapiClose();
#endif
    if (g_stream) {
        SDL_DestroyAudioStream(g_stream);
        g_stream = 0;
    }
}

int ezAudioInit(void)
{
    if (g_audio_up)
        return 1;

    g_lock = SDL_CreateMutex();
    if (!g_lock)
        return 0;
    if (!open_output()) {
        SDL_DestroyMutex(g_lock);
        g_lock = 0;
        return 0;
    }
    g_audio_up = 1;
    return 1;
}

void ezAudioShutdown(void)
{
    if (ezPlatformEmbedded()) {
        /* a session inside a host (platform.h ezPlatformEmbed): the device
         * is the host's - the session's voices stop, the device stays */
        int v;
        if (g_lock) {
            SDL_LockMutex(g_lock);
            for (v = 0; v < g_voice_count; v++)
                if (g_voices[v])
                    g_voices[v]->playing = 0;
            while (g_active_count > 0)
                deactivate(g_active[0]);
            SDL_UnlockMutex(g_lock);
        }
        return;
    }
    g_audio_up = 0;
    g_live = EZ_AUDIO_SHARED;
    close_output();
    if (g_lock) {
        SDL_DestroyMutex(g_lock);
        g_lock = 0;
    }
    free(g_voices);
    g_voices = 0;
    g_voice_count = 0;
    g_voice_cap = 0;
    free(g_active);
    g_active = 0;
    g_active_count = 0;
}

/* Milliseconds of audio the device has actually consumed.
 *
 * Frames mixed, minus what is still sitting in the stream waiting to be
 * played. That subtraction is the difference between "the game asked for this
 * sound" and "the player heard it", and at a 20 ms buffer it is 20 ms of
 * judgement error if you skip it. */
/* THE RAW CLOCK STEPS, THE SMOOTHED ONE DOES NOT. What the device has
 * consumed is known once per callback - 2.9 ms apart on PipeWire at 128
 * frames, but the shared WASAPI path pulls a device period at a time, ten
 * milliseconds, and a note drawn where a clock that moves in 10 ms steps
 * says it is lands on a 16.7 ms frame grid unevenly: "the scrolling isn't
 * as smooth as the original on the CRT" (the owner, 2026-09-05; the
 * original steps its field a fixed amount per vblank). So between two
 * device steps the wall clock carries the time forward, never further
 * than the size of the step it is inside, and never backwards. */
static double audio_time_raw_ms(void);

double ezAudioTimeMsF(void)
{
    static double last_raw = -1.0, last_raw_wall = 0.0, step = 0.0, last_out = 0.0;
    double raw = audio_time_raw_ms();
    double wall = (double)SDL_GetTicksNS() / 1e6, out;

    if (raw <= 0.0) {
        last_raw = -1.0;
        last_out = 0.0;
        return raw;
    }
    if (raw != last_raw) {
        if (last_raw >= 0.0 && raw > last_raw) {
            double d = raw - last_raw;
            step = step > 0.0 ? step * 0.8 + d * 0.2 : d;
        }
        last_raw = raw;
        last_raw_wall = wall;
    }
    /* Until a step has been seen there is nothing to interpolate inside,
     * and a device that never steps (the stalled-clock probe in play_chart)
     * must read as exactly what it says. */
    if (step > 0.0) {
        out = raw + (wall - last_raw_wall);
        if (out > raw + step)
            out = raw + step;
    } else
        out = raw;
    if (out < last_out)
        out = last_out;
    last_out = out;
    return out;
}

unsigned int ezAudioTimeMs(void)
{
    double t = ezAudioTimeMsF();
    return t > 0.0 ? (unsigned int)t : 0u;
}

void ezAudioStatsReset(void)
{
    if (g_lock) SDL_LockMutex(g_lock);
    g_mc_head = g_mc_count = g_mc_late = g_mc_calls = 0;
    g_mc_last_ns = 0;
    if (g_lock) SDL_UnlockMutex(g_lock);
    g_drift_dev0 = -1.0;
}

void ezAudioStats(EzAudioStats *out)
{
    double iv[MIXCALL_RING], dev, wall;
    int n, k;
    ez2_frame_summary sum;

    if (!out)
        return;
    memset(out, 0, sizeof *out);
    out->backend = ezAudioActiveBackend();
    out->exclusive = ezAudioAcquiredExclusive();
    out->rate = OUT_RATE;
    if (g_lock) SDL_LockMutex(g_lock);
    n = (int)g_mc_count;
    for (k = 0; k < n; k++)
        iv[k] = g_mc_int[(g_mc_head + MIXCALL_RING - (unsigned)n + (unsigned)k) %
                         MIXCALL_RING];
    out->period_frames = g_mc_frames;
    out->late_calls = (int)g_mc_late;
    out->calls = (int)g_mc_calls;
    if (g_lock) SDL_UnlockMutex(g_lock);
    out->period_ms = out->period_frames * 1000.0 / OUT_RATE;
    ez2_frame_summarize(iv, 0, 0, n, 0.0, &sum);
    out->call_mean_ms = sum.mean_ms;
    out->call_spread_ms = sum.spread_ms;
    out->call_worst_ms = sum.worst_ms;

    /* THE DRIFT: the device's clock against the wall's over the window -
     * parts per million, positive when the card runs fast. The raw device
     * position (not the smoothed play clock), from the first read on. */
    dev = audio_time_raw_ms();
    wall = (double)SDL_GetTicksNS() / 1e6;
    if (dev <= 0.0)
        return;
    if (g_drift_dev0 < 0.0) {
        g_drift_dev0 = dev;
        g_drift_wall0 = wall;
        return;
    }
    out->window_s = (wall - g_drift_wall0) / 1000.0;
    if (out->window_s >= 5.0)
        out->drift_ppm = ((dev - g_drift_dev0) - (wall - g_drift_wall0)) /
                         (wall - g_drift_wall0) * 1e6;
}

/* THE CLOCK SURVIVES ITS DEVICE (PERF-REVIEW.md P11). Judgement and the
 * scroll run on what the device says it played, so a device that stopped -
 * unplugged, an exclusive endpoint invalidated, an ASIO driver asking for a
 * reset it cannot get from inside its own callback - stopped the stage dead
 * with the music. A device position that has not moved for STALL_MS - a
 * second: a busy machine's hiccup is far shorter - is taken as gone: the
 * clock carries on from the wall clock (the stage plays on, silent). When a
 * position moves again:
 *   - FROM BEHIND where it stopped (reopened by ezAudioRecover, counting from
 *     zero), the clock goes on from where the wall clock got to;
 *   - FORWARD from where it stopped (the device came back by itself), the
 *     clock rejoins it, so judgement is against the music again - the
 *     caller holds a clock that would go back until the music catches up. */
#define STALL_MS 1000.0
static double g_dev_last = -1.0;  /* the device's last reading, ms */
static double g_dev_moved_at;     /* the wall clock when it last moved */
static double g_clock_last;       /* what was said then */
static double g_dev_offset;       /* the clock minus the device */
static int    g_dev_stalled;

static double continuous(double dev)
{
    double now = (double)SDL_GetTicksNS() / 1e6;

    if (g_dev_last < 0.0) {
        if (dev <= 0.0)
            return dev;               /* not started yet: as it says */
        g_dev_last = dev;
        g_dev_moved_at = now;
        g_clock_last = dev;
        return dev;
    }
    if (dev != g_dev_last && dev > 0.0) {
        if (g_dev_stalled) {
            if (dev < g_dev_last)       /* a new count: on from the wall clock */
                g_dev_offset = g_clock_last + (now - g_dev_moved_at) - dev;
            g_dev_stalled = 0;
            SDL_Log("ezaudio: the output is back - its clock takes over again");
        }
        g_dev_last = dev;
        g_dev_moved_at = now;
        g_clock_last = dev + g_dev_offset;
        return g_clock_last;
    }
    if (now - g_dev_moved_at > STALL_MS) {
        if (!g_dev_stalled) {
            g_dev_stalled = 1;
            SDL_Log("ezaudio: the output stopped - the wall clock carries the "
                    "stage until it is reopened");
        }
        return g_clock_last + (now - g_dev_moved_at);
    }
    return g_clock_last;
}

int ezAudioRecover(void)
{
    if (!g_audio_up || !g_dev_stalled || ezPlatformEmbedded())
        return 0;
    SDL_Log("ezaudio: reopening the output after it stopped");
    close_output();
    if (!open_output()) {
        SDL_Log("ezaudio: no output could be opened - silent until it can");
        return 0;
    }
    return 1;
}

static double device_time_ms(void);

static double audio_time_raw_ms(void)
{
    return continuous(device_time_ms());
}

static double device_time_ms(void)
{
    Uint64 mixed;
    int queued_bytes;
    double queued_frames;

#ifdef _WIN32
    /* THE TAKEN-DEVICE PATHS HAVE THEIR OWN CLOCKS, and both are better than
     * the shared one: IAudioClock and ASIO's getSamplePosition each report
     * what the DEVICE has played, where the shared path has to infer it by
     * subtracting what is still queued. Judgement reads this, so it has to be
     * what the player has heard whichever backend is live. */
    if (ezAsioActive())
        return (double)ezAsioFramesPlayed() * 1000.0 / OUT_RATE;
    if (ezWasapiActive())
        return (double)ezWasapiFramesPlayed() * 1000.0 / OUT_RATE;
#endif
    if (!g_stream)
        return 0.0;
    /* BOTH UNDER THE STREAM'S LOCK, which SDL holds around `feed`: read
     * apart, a read could land inside a feed - the old count of frames
     * mixed and the new count queued - and come out one chunk (~10 ms)
     * early; the clock then stood still a frame and jumped (PERF-REVIEW.md
     * P6). Same order as the device thread: the stream's lock, then ours. */
    SDL_LockAudioStream(g_stream);
    SDL_LockMutex(g_lock);
    mixed = g_frames_mixed;
    SDL_UnlockMutex(g_lock);
    queued_bytes  = SDL_GetAudioStreamQueued(g_stream);
    SDL_UnlockAudioStream(g_stream);
    queued_frames = (queued_bytes > 0)
                  ? (double)queued_bytes / (double)(sizeof(float) * 2) : 0.0;
    if ((double)mixed <= queued_frames)
        return 0.0;
    return ((double)mixed - queued_frames) * 1000.0 / OUT_RATE;
}

/* THE HOT RELOAD (ezinspect.h): the sound's file read and parsed again -
 * or another file, when a manifest re-pointed its role - and the sample
 * data swapped under the mixer's lock into the same handle. A looping song
 * starts over, a one-shot keeps its state with its cursor clamped; a CHANNEL
 * that borrowed the old data (ezSoundChannel) is unbound rather than left
 * pointing into freed memory. 1 on success, the old data on failure. */
static int sound_reload_from(EzSound *s, const char *file)
{
    unsigned char *bytes, *old;
    ez2_ssf ssf;
    size_t n, oldsize, i;
    FILE *f;
    long sz;

    if (!s || !s->bytes || !file || !file[0])
        return 0;
    f = fopen(file, "rb");
    if (!f)
        return 0;
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return 0; }
    bytes = (unsigned char *)malloc((size_t)sz);
    if (!bytes) { fclose(f); return 0; }
    n = fread(bytes, 1, (size_t)sz, f);
    fclose(f);
    if (ez2_ssf_parse(bytes, n, &ssf) != EZ2_SSF_OK) {
        free(bytes);
        return 0;
    }
    SDL_LockMutex(g_lock);
    old = s->bytes;
    oldsize = s->ssf.data ? (size_t)(s->ssf.data - old) + s->ssf.data_bytes : 0;
    for (i = 0; i < (size_t)g_voice_count; i++) {
        EzSound *ch = g_voices[i];
        if (ch != s && ch->bytes == 0 && ch->ssf.data &&
            ch->ssf.data >= old && ch->ssf.data < old + oldsize) {
            ch->playing = 0;
            ch->ssf.data = 0;
            ch->frames = 0;
        }
    }
    s->bytes = bytes;
    s->ssf = ssf;
    s->frames = ez2_ssf_frames(&ssf);
    if (s->loop && s->playing)
        s->cursor = 0;
    else if (s->cursor > s->frames)
        s->cursor = s->frames;
    SDL_UnlockMutex(g_lock);
    free(old);
    if (s->paths && s->paths->file != file)
        SDL_strlcpy(s->paths->file, file, sizeof s->paths->file);
    return 1;
}

static int sound_reload(void *handle)
{
    EzSound *s = (EzSound *)handle;
    return s && s->paths ? sound_reload_from(s, s->paths->file) : 0;
}

int ezSoundReloadFrom(EzSound *s, const char *path)
{
    char resolved[1024];

    if (!s || !path || !path[0])
        return 0;
    if (ezPathResolve(path, resolved, (int)sizeof resolved) == 0)
        SDL_strlcpy(resolved, path, sizeof resolved);
    if (!s->paths || !sound_reload_from(s, resolved))
        return 0;
    ez2_scenetrace_path(resolved, s->paths->tpath, (int)sizeof s->paths->tpath);
    ezInspectSoundClose(s);
    ezInspectSoundOpen(s, s->paths->tpath, s->paths->file);
    return 1;
}

struct EzSoundData {
    unsigned char *bytes;
    ez2_ssf        ssf;
    char           file[1024];
};

EzSoundData *ezSoundFromPcm(const short *lr, unsigned frames)
{
    EzSoundData *d = (EzSoundData *)calloc(1, sizeof *d);
    size_t n = (size_t)frames * 4;

    if (!d || !(d->bytes = (unsigned char *)malloc(n ? n : 1))) {
        free(d);
        return 0;
    }
    memcpy(d->bytes, lr, n);
    d->ssf.channels = 2;
    d->ssf.sample_rate = OUT_RATE;
    d->ssf.byte_rate = OUT_RATE * 4;
    d->ssf.block_align = 4;
    d->ssf.bits = 16;
    d->ssf.data_bytes = n;
    d->ssf.data = d->bytes;
    return d;
}

void ezSoundDataFree(EzSoundData *d)
{
    if (d) {
        free(d->bytes);
        free(d);
    }
}

/* The `n` bytes read, as what the mixer plays; 0 (and freed) if it cannot. */
static EzSoundData *sound_parse(EzSoundData *d, size_t n)
{
    if (!(d->bytes = ez2_sound_image(d->bytes, &n))) {
        fprintf(stderr, "ezSoundLoad: %s: this Ogg cannot be decoded\n", d->file);
        ezSoundDataFree(d);
        return 0;
    }
    /* A REAL WAV (RIFF) - a theme's sound as an author saved it (a skin's
     * own files, SKIN-EDITOR-ROADMAP.md D5) - becomes the .ssf image the
     * mixer plays. The game's `.wav` files are .ssf inside, and no .ssf
     * starts "RIFF" (it would be 18770 channels). */
    if (n >= 12 && memcmp(d->bytes, "RIFF", 4) == 0) {
        unsigned char *img = 0;
        size_t img_n = 0;
        char why[128] = "";

        if (ez2_ssf_from_wav(d->bytes, n, &img, &img_n, why, sizeof why) != EZ2_SSF_OK) {
            fprintf(stderr, "ezSoundLoad: %s: %s\n", d->file, why);
            ezSoundDataFree(d);
            return 0;
        }
        free(d->bytes);
        d->bytes = img;
        n = img_n;
    }
    {
        int rc = ez2_ssf_parse(d->bytes, n, &d->ssf);

        if (rc != EZ2_SSF_OK) {
            /* said out loud: a theme's broken sound is otherwise just a
             * silence nobody can trace (the 7dolls files, ssf.c, too) */
            fprintf(stderr, "ezSoundLoad: %s: %s\n", d->file, ez2_ssf_strerror(rc));
            ezSoundDataFree(d);
            return 0;
        }
    }
    return d;
}

/* The half that reads: no state of the mixer's, so any thread may. */
EzSoundData *ezSoundRead(const char *path, int (*stop)(void *), void *arg)
{
    EzSoundData *d = (EzSoundData *)calloc(1, sizeof *d);
    FILE *f;
    long sz;
    size_t n = 0, k;

    if (!d)
        return 0;
    if (ezPathResolve(path, d->file, (int)sizeof d->file) == 0)
        SDL_strlcpy(d->file, path, sizeof d->file);

    f = fopen(d->file, "rb");
    if (!f) { free(d); return 0; }
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz > 0)
        d->bytes = (unsigned char *)malloc((size_t)sz);
    if (!d->bytes) { free(d); fclose(f); return 0; }
    while (n < (size_t)sz) {
        size_t want = (size_t)sz - n;

        if (stop && want > (1u << 18))
            want = 1u << 18;
        k = fread(d->bytes + n, 1, want, f);
        n += k;
        if (k < want)
            break;
        if (stop && stop(arg)) {
            fclose(f);
            ezSoundDataFree(d);
            return 0;
        }
    }
    fclose(f);
    return sound_parse(d, n);
}

EzSoundData *ezSoundFromImage(unsigned char *bytes, size_t n, const char *name)
{
    EzSoundData *d = bytes ? (EzSoundData *)calloc(1, sizeof *d) : 0;

    if (!d) {
        free(bytes);
        return 0;
    }
    d->bytes = bytes;
    SDL_strlcpy(d->file, name, sizeof d->file);
    return sound_parse(d, n);
}

EzSound *ezSoundLoad(const char *path)
{
    if (!g_audio_up && !ezAudioInit())
        return 0;
    return ezSoundFromData(ezSoundRead(path, 0, 0));
}

EzSound *ezSoundFromData(EzSoundData *d)
{
    char resolved[1024];
    EzSound *s;

    if (!d)
        return 0;
    s = !g_audio_up && !ezAudioInit() ? 0 : (EzSound *)calloc(1, sizeof *s);
    if (!s) {
        ezSoundDataFree(d);
        return 0;
    }
    s->bytes = d->bytes;
    s->ssf = d->ssf;
    memcpy(resolved, d->file, sizeof resolved);
    free(d);
    s->frames = ez2_ssf_frames(&s->ssf);
    s->cursor = s->frames;          /* stopped */
    s->gain_l = s->gain_r = 1.0f;
    s->trim = 1.0f;
    s->paths = (struct EzSoundPaths *)calloc(1, sizeof *s->paths);
    if (!s->paths) {
        free(s->bytes);
        free(s);
        return 0;
    }
    SDL_strlcpy(s->paths->file, resolved, sizeof s->paths->file);
    ez2_scenetrace_path(resolved, s->paths->tpath, (int)sizeof s->paths->tpath);
    if (ez2_scenetrace_on()) {
        char q[600], f[640];
        ez2_scenetrace_quote(s->paths->tpath, q, (int)sizeof q);
        snprintf(f, sizeof f, "\"path\":%s", q);
        ez2_scenetrace_event("sound_load", f);
    }
    ezInspectSetSoundReloader(sound_reload);
    ezInspectSoundOpen(s, s->paths->tpath, s->paths->file);

    /* The mixer takes this same lock, so growing under it is safe. */
    SDL_LockMutex(g_lock);
    if (voice_register(s)) {
        SDL_UnlockMutex(g_lock);
        return s;
    }
    /* AND IF IT CANNOT BE MIXED, IT IS NOT A SOUND. The old code handed back
     * a sound the mixer never walked: ezSoundPlay set `playing` on it, every
     * caller believed it, and it was silent for the rest of the session with
     * nothing anywhere to say so. Failing the load instead means the one
     * caller that counts them reports the truth. */
    SDL_UnlockMutex(g_lock);
    SDL_Log("ezSoundLoad: no room to mix %s", resolved);
    ezInspectSoundClose(s);
    free(s->paths);
    free(s->bytes);
    free(s);
    return 0;
}

void ezSoundFree(EzSound *s)
{
    if (!s)
        return;
    ezInspectSoundClose(s);
    SDL_LockMutex(g_lock);
    voice_unregister(s);
    SDL_UnlockMutex(g_lock);
    free(s->paths);
    free(s->bytes);
    free(s);
}

/* An empty voice: no PCM of its own, silent until something is bound. */
EzSound *ezSoundChannel(void)
{
    EzSound *s;

    if (!g_audio_up && !ezAudioInit())
        return 0;
    s = (EzSound *)calloc(1, sizeof *s);
    if (!s)
        return 0;
    s->gain_l = s->gain_r = 1.0f;
    s->trim = 1.0f;
    s->cursor = 0;
    s->frames = 0;

    SDL_LockMutex(g_lock);
    if (voice_register(s)) {
        SDL_UnlockMutex(g_lock);
        return s;
    }
    SDL_UnlockMutex(g_lock);
    free(s);
    return 0;
}

int ezSoundChannelBind(EzSound *ch, const EzSound *src)
{
    if (!ch || ch->bytes)          /* never rebind a sound that owns PCM */
        return 0;
    SDL_LockMutex(g_lock);
    if (!src) {
        ch->playing = 0;
        ch->frames = 0;
        ch->ssf.data = 0;
        SDL_UnlockMutex(g_lock);
        return 0;
    }
    /* @0x40fbf0 is a NO-OP when the channel already holds this sample - the
     * cursor and the playing flag survive, and only a different sample stops
     * what is running. */
    if (ch->ssf.data != src->ssf.data) {
        ch->playing = 0;
        ch->ssf     = src->ssf;
        ch->frames  = src->frames;
        ch->cursor  = src->frames;   /* stopped */
    }
    SDL_UnlockMutex(g_lock);
    return ch->ssf.data != 0;
}

void ezSoundPlay(EzSound *s, int loop)
{
    if (!s)
        return;
    if (ez2_scenetrace_on()) {
        char q[600], f[640];
        ez2_scenetrace_quote(tpath_of(s), q, (int)sizeof q);
        snprintf(f, sizeof f, "\"path\":%s,\"loop\":%d", q, loop ? 1 : 0);
        ez2_scenetrace_event("sound_play", f);
    }
    SDL_LockMutex(g_lock);
    /* RESTART, not layer - see the file header. */
    s->cursor  = 0;
    s->loop    = loop;
    s->playing = 1;
    s->held    = g_hold;
    if (s->slot >= 0)
        activate(s);
    SDL_UnlockMutex(g_lock);
}

/* The level, the pan and the restart in one go, under one lock: what a
 * keysound does (ezSoundVolume, ezSoundPan, ezSoundStop, ezSoundPlay took it
 * four times, each a wait on the mixer - PERF-REVIEW.md P7). The gains are
 * those calls' own. */
void ezSoundTrigger(EzSound *s, int dsVolume, int dsPan, int loop)
{
    float g, l = 1.0f, r = 1.0f;

    if (!s)
        return;
    if (ez2_scenetrace_on()) {
        ezSoundVolume(s, dsVolume);
        ezSoundPan(s, dsPan);
        ezSoundStop(s);
        ezSoundPlay(s, loop);       /* the traced path, event for event */
        return;
    }
    g = db100_to_gain(dsVolume);
    if (dsPan > 0)
        l = db100_to_gain(-dsPan);
    else if (dsPan < 0)
        r = db100_to_gain(dsPan);
    SDL_LockMutex(g_lock);
    g *= s->trim;
    s->gain_l  = g * l;
    s->gain_r  = g * r;
    s->cursor  = 0;
    s->loop    = loop;
    s->playing = 1;
    s->held    = g_hold;
    if (s->slot >= 0)
        activate(s);
    SDL_UnlockMutex(g_lock);
}

void ezSoundStop(EzSound *s)
{
    if (!s)
        return;
    SDL_LockMutex(g_lock);
    s->playing = 0;
    SDL_UnlockMutex(g_lock);
}

void ezSoundHold(int on)
{
    int i, n = 0;

    if (!g_audio_up || on == g_hold)
        return;
    SDL_LockMutex(g_lock);
    g_hold = on;
    for (i = 0; !on && i < g_active_count; i++) {
        n += g_active[i]->held;
        g_active[i]->held = 0;
    }
    SDL_UnlockMutex(g_lock);
    if (n && ez2_scenetrace_on())
        ez2_scenetrace_event("sound_go", 0);    /* the held ones are heard */
}

int ezSoundPlaying(EzSound *s)
{
    return s ? s->playing : 0;
}

void ezSoundVolume(EzSound *s, int dsVolume)
{
    float g;

    if (!s)
        return;
    g = db100_to_gain(dsVolume);
    SDL_LockMutex(g_lock);
    s->gain_l = s->gain_r = g * s->trim;
    SDL_UnlockMutex(g_lock);
}

/* The trim rides in the gains themselves, so the mixer's inner loop does no
 * more work for it: setting one rescales what is there by new / old, and the
 * three level setters above multiply it back in. */
void ezSoundTrim(EzSound *s, double db)
{
    float t, k;

    if (!s)
        return;
    t = SDL_powf(10.0f, (float)db / 20.0f);
    SDL_LockMutex(g_lock);
    k = s->trim > 0.0f ? t / s->trim : t;
    s->gain_l *= k;
    s->gain_r *= k;
    s->trim = t;
    SDL_UnlockMutex(g_lock);
}

void ezSoundPan(EzSound *s, int dsPan)
{
    float base, l = 1.0f, r = 1.0f;

    if (!s)
        return;
    /* DirectSound pan ATTENUATES one side; it does not mono-collapse a stereo
     * sample. A centred note therefore leaves the sample's own stereo alone,
     * which is what the chart data assumes. */
    if (dsPan > 0)
        l = db100_to_gain(-dsPan);
    else if (dsPan < 0)
        r = db100_to_gain(dsPan);

    SDL_LockMutex(g_lock);
    base = (s->gain_l > s->gain_r) ? s->gain_l : s->gain_r;
    s->gain_l = base * l;
    s->gain_r = base * r;
    SDL_UnlockMutex(g_lock);
}

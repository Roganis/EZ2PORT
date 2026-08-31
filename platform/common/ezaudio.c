/* Keysound playback on SDL3 audio.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * The seam's sound API is shaped like the original's, and the original's shape
 * is exactly right for a keysound game: one buffer per sample, and playing it
 * again RESTARTS it rather than layering a second copy. That is DirectSound's
 * behaviour for a single buffer and it is what EZ2AC relies on - a chart that
 * retriggers a sample expects the previous one to be cut.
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
#include "../../ez2/ssf.h"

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
    float          gain_l, gain_r;
};

static SDL_AudioStream *g_stream;
static SDL_Mutex       *g_lock;
static EzSound        **g_voices;
static int              g_voice_count;
static int              g_voice_cap;
static Uint64           g_frames_mixed;

/* DirectSound works in hundredths of a decibel, and the engine hands the seam
 * those units unchanged (see platform.h). */
static float db100_to_gain(int db100)
{
    if (db100 <= -10000)
        return 0.0f;
    return SDL_powf(10.0f, (float)db100 / 2000.0f);
}

static void SDLCALL feed(void *userdata, SDL_AudioStream *stream,
                         int additional, int total)
{
    static float mix[4096 * 2];
    int want_frames;
    (void)userdata; (void)total;

    while (additional > 0) {
        int i, v;

        want_frames = additional / (int)(sizeof(float) * 2);
        if (want_frames <= 0)
            break;
        if (want_frames > 4096)
            want_frames = 4096;

        memset(mix, 0, (size_t)want_frames * 2 * sizeof(float));

        SDL_LockMutex(g_lock);
        for (v = 0; v < g_voice_count; v++) {
            EzSound *s = g_voices[v];
            const short *pcm;

            if (!s || !s->playing || s->ssf.bits != 16)
                continue;
            pcm = (const short *)(const void *)s->ssf.data;

            for (i = 0; i < want_frames; i++) {
                size_t src;
                float l, r;

                if (s->cursor >= s->frames) {
                    if (!s->loop) { s->playing = 0; break; }
                    s->cursor = 0;
                }
                /* Off-rate samples - about 7% of the library - are stepped
                 * nearest-neighbour. Good enough to play; a resampler belongs
                 * here eventually. */
                src = (s->ssf.sample_rate == OUT_RATE)
                    ? s->cursor
                    : (size_t)((double)s->cursor * s->ssf.sample_rate / OUT_RATE);
                if (src >= s->frames) { s->playing = 0; break; }

                if (s->ssf.channels == 2) {
                    l = (float)pcm[src * 2]     / 32768.0f;
                    r = (float)pcm[src * 2 + 1] / 32768.0f;
                } else {
                    l = r = (float)pcm[src] / 32768.0f;
                }
                mix[i * 2]     += l * s->gain_l;
                mix[i * 2 + 1] += r * s->gain_r;
                s->cursor++;
            }
        }
        g_frames_mixed += (Uint64)want_frames;
        SDL_UnlockMutex(g_lock);

        /* Soft-clip rather than wrap: a dense chart can put dozens of voices
         * on the same frame and a wrapped sample is a click. */
        for (i = 0; i < want_frames * 2; i++) {
            if (mix[i] >  1.0f) mix[i] =  1.0f;
            if (mix[i] < -1.0f) mix[i] = -1.0f;
        }

        SDL_PutAudioStreamData(stream, mix,
                               want_frames * (int)(sizeof(float) * 2));
        additional -= want_frames * (int)(sizeof(float) * 2);
    }
}

/* THE EXCLUSIVE PATH. Set before ezAudioInit; NULL or empty means the shared
 * one, which is the default. See the header for what it buys and costs. */
static char g_excl_dev[64];

void ezAudioExclusiveDevice(const char *alsa_device)
{
    if (alsa_device && alsa_device[0])
        SDL_strlcpy(g_excl_dev, alsa_device, sizeof g_excl_dev);
    else
        g_excl_dev[0] = 0;
}

int ezAudioAcquiredExclusive(void)
{
    const char *d = SDL_GetCurrentAudioDriver();

    return g_excl_dev[0] != 0 && d != 0 && SDL_strcmp(d, "alsa") == 0;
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
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "alsa");
        SDL_SetHint(SDL_HINT_AUDIO_ALSA_DEFAULT_PLAYBACK_DEVICE, g_excl_dev);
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

int ezAudioInit(void)
{
    if (g_stream)
        return 1;

    g_lock = SDL_CreateMutex();
    if (!g_lock)
        return 0;

    /* EXCLUSIVE FIRST, SHARED AS THE FALLBACK. The device is genuinely taken:
     * if anything else already holds it - a browser tab, the mixer having not
     * suspended the node yet - the open fails, and a game that refused to
     * start over that would be worse than one a few milliseconds slower. */
    if (g_excl_dev[0]) {
        if (audio_open(1)) {
            SDL_ResumeAudioStreamDevice(g_stream);
            return 1;
        }
        SDL_Log("ezAudioInit: exclusive %s unavailable (%s) - "
                "falling back to the shared device", g_excl_dev, SDL_GetError());
        /* And say WHICH cards there are, because the usual cause is naming
         * the wrong one - hw:0,0 is HDMI on a lot of machines - and the
         * second is something else holding it. */
        {
            SDL_IOStream *io = SDL_IOFromFile("/proc/asound/cards", "r");

            if (io) {
                char buf[1024];
                size_t n = SDL_ReadIO(io, buf, sizeof buf - 1);

                buf[n] = 0;
                if (n)
                    SDL_Log("ezAudioInit: cards on this machine:\n%s", buf);
                SDL_CloseIO(io);
            }
        }
    }
    if (!audio_open(0)) {
        SDL_Log("ezAudioInit: OpenAudioDeviceStream: %s", SDL_GetError());
        SDL_DestroyMutex(g_lock);
        g_lock = 0;
        return 0;
    }
    SDL_ResumeAudioStreamDevice(g_stream);
    return 1;
}

void ezAudioShutdown(void)
{
    if (g_stream) {
        SDL_DestroyAudioStream(g_stream);
        g_stream = 0;
    }
    if (g_lock) {
        SDL_DestroyMutex(g_lock);
        g_lock = 0;
    }
    free(g_voices);
    g_voices = 0;
    g_voice_count = 0;
    g_voice_cap = 0;
}

/* Milliseconds of audio the device has actually consumed.
 *
 * Frames mixed, minus what is still sitting in the stream waiting to be
 * played. That subtraction is the difference between "the game asked for this
 * sound" and "the player heard it", and at a 20 ms buffer it is 20 ms of
 * judgement error if you skip it. */
unsigned int ezAudioTimeMs(void)
{
    Uint64 mixed;
    int queued_bytes;
    double queued_frames;

    if (!g_stream)
        return 0;
    SDL_LockMutex(g_lock);
    mixed = g_frames_mixed;
    SDL_UnlockMutex(g_lock);

    queued_bytes  = SDL_GetAudioStreamQueued(g_stream);
    queued_frames = (queued_bytes > 0)
                  ? (double)queued_bytes / (double)(sizeof(float) * 2) : 0.0;
    if ((double)mixed <= queued_frames)
        return 0;
    return (unsigned int)(((double)mixed - queued_frames) * 1000.0 / OUT_RATE);
}

EzSound *ezSoundLoad(const char *path)
{
    char resolved[1024];
    EzSound *s;
    FILE *f;
    long sz;
    size_t n;

    if (!g_stream && !ezAudioInit())
        return 0;
    if (ezPathResolve(path, resolved, (int)sizeof resolved) == 0)
        SDL_strlcpy(resolved, path, sizeof resolved);

    f = fopen(resolved, "rb");
    if (!f)
        return 0;
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return 0; }

    s = (EzSound *)calloc(1, sizeof *s);
    if (!s) { fclose(f); return 0; }
    s->bytes = (unsigned char *)malloc((size_t)sz);
    if (!s->bytes) { free(s); fclose(f); return 0; }
    n = fread(s->bytes, 1, (size_t)sz, f);
    fclose(f);

    if (ez2_ssf_parse(s->bytes, n, &s->ssf) != EZ2_SSF_OK) {
        free(s->bytes);
        free(s);
        return 0;
    }
    s->frames = ez2_ssf_frames(&s->ssf);
    s->cursor = s->frames;          /* stopped */
    s->gain_l = s->gain_r = 1.0f;

    SDL_LockMutex(g_lock);
    if (g_voice_count == g_voice_cap) {
        int cap = g_voice_cap ? g_voice_cap * 2 : VOICES_MIN;
        EzSound **grown = (EzSound **)realloc(g_voices,
                                              (size_t)cap * sizeof *grown);

        /* The mixer takes this same lock, so growing under it is safe. */
        if (grown) {
            g_voices = grown;
            g_voice_cap = cap;
        }
    }
    if (g_voice_count < g_voice_cap) {
        g_voices[g_voice_count++] = s;
        SDL_UnlockMutex(g_lock);
        return s;
    }
    /* AND IF IT CANNOT BE MIXED, IT IS NOT A SOUND. The old code handed back
     * a sound the mixer never walked: ezSoundPlay set `playing` on it, every
     * caller believed it, and it was silent for the rest of the session with
     * nothing anywhere to say so. Failing the load instead means the one
     * caller that counts them reports the truth. */
    SDL_UnlockMutex(g_lock);
    SDL_Log("ezSoundLoad: no room to mix %s", path);
    free(s->bytes);
    free(s);
    return 0;
}

void ezSoundFree(EzSound *s)
{
    int i;

    if (!s)
        return;
    SDL_LockMutex(g_lock);
    for (i = 0; i < g_voice_count; i++)
        if (g_voices[i] == s) {
            g_voices[i] = g_voices[--g_voice_count];
            break;
        }
    SDL_UnlockMutex(g_lock);
    free(s->bytes);
    free(s);
}

/* An empty voice: no PCM of its own, silent until something is bound. */
EzSound *ezSoundChannel(void)
{
    EzSound *s;

    if (!g_stream && !ezAudioInit())
        return 0;
    s = (EzSound *)calloc(1, sizeof *s);
    if (!s)
        return 0;
    s->gain_l = s->gain_r = 1.0f;
    s->cursor = 0;
    s->frames = 0;

    SDL_LockMutex(g_lock);
    if (g_voice_count == g_voice_cap) {
        int cap = g_voice_cap ? g_voice_cap * 2 : VOICES_MIN;
        EzSound **grown = (EzSound **)realloc(g_voices,
                                              (size_t)cap * sizeof *grown);
        if (grown) { g_voices = grown; g_voice_cap = cap; }
    }
    if (g_voice_count < g_voice_cap) {
        g_voices[g_voice_count++] = s;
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
    SDL_LockMutex(g_lock);
    /* RESTART, not layer - see the file header. */
    s->cursor  = 0;
    s->loop    = loop;
    s->playing = 1;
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
    s->gain_l = s->gain_r = g;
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

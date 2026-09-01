/* Taking a Windows sound card outright - WASAPI in exclusive mode.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * ---- what this is, and why it is not just another SDL hint ----------------
 *
 * The Linux `--audio-exclusive` path is four lines in ezaudio.c: point SDL's
 * ALSA backend at a raw `hw:` device and SDL still owns the stream, the
 * callback and the clock. Windows has no equivalent, because **SDL's WASAPI
 * backend always opens SHARED mode** - there is no hint that changes it. So
 * this is a second, complete output path: our own `IAudioClient`, our own
 * render thread, our own clock, pulling from the same mixer.
 *
 * What it buys is what the ALSA path buys (LATENCY.md): the system mixer and
 * its resampler leave the chain. In shared mode every Windows stream is
 * converted to the endpoint's mix format - usually 48 kHz - and 93% of this
 * game's samples are 44.1 kHz native, so shared mode resamples nearly all of
 * them for no reason. Exclusive mode takes the device at 44.1 kHz and the
 * samples reach the DAC untouched, at the device's MINIMUM period rather than
 * the mixer's.
 *
 * ---- why not ASIO --------------------------------------------------------
 *
 * The SDK is Steinberg's and cannot be shipped in a GPL-3.0 binary, and it
 * needs a vendor driver on a machine that was promised no setup. The full
 * argument, with the evidence, is in ../../WINDOWS.md.
 *
 * ---- naming a device -----------------------------------------------------
 *
 * WASAPI identifies an endpoint by a GUID string that no one can type or
 * remember, so `ezWasapiOpen` takes either:
 *
 *   - a decimal INDEX into the list `ezWasapiDevices` returns ("1"), or
 *   - a case-insensitive SUBSTRING of the endpoint's friendly name
 *     ("Analog", "Realtek"), which survives a replug where an index may not.
 *
 * An empty or null device takes the default render endpoint. Nothing here
 * falls back on its own: a name that matches nothing FAILS, and ezaudio.c
 * decides what to do about it - the same contract the ALSA path has, because
 * quietly playing out of the wrong card is worse than not playing.
 */
#ifndef EZ2_EZWASAPI_H
#define EZ2_EZWASAPI_H

#ifdef _WIN32

#include "../platform.h"

#include <SDL3/SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Mix `frames` interleaved stereo float frames into `out`. Called on the
 * render thread, so it must take whatever lock the voice registry uses. */
typedef void (*EzWasapiMix)(float *out, int frames);

/* Take the device and start the render thread. `rate` is the sample rate to
 * demand of the hardware - exclusive mode does not resample, so this is the
 * rate the DAC will actually run at. Returns 1 on success.
 *
 * On failure `ezWasapiError` says why in words, and nothing is left open. */
int ezWasapiOpen(const char *device, int rate, EzWasapiMix mix);

void ezWasapiClose(void);

/* Frames the DEVICE has actually rendered, from IAudioClock - not frames we
 * have handed it. This is what makes the audio clock honest: judgement reads
 * it, so it has to mean what the player has heard. */
Uint64 ezWasapiFramesPlayed(void);

/* 1 while an exclusive stream is open. */
int ezWasapiActive(void);

/* The render endpoints, newest state first: `id` is the decimal index,
 * `name` the friendly name. Returns how many were written. */
int ezWasapiDevices(EzAudioDevice *out, int max);

/* The last failure, as a sentence. Never null. */
const char *ezWasapiError(void);

#ifdef __cplusplus
}
#endif

#endif /* _WIN32 */
#endif /* EZ2_EZWASAPI_H */

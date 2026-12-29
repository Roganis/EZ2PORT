/* See ezwasapi.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * Written against the COM C bindings (COBJMACROS), not C++, because the rest
 * of the platform layer is C and one file of C++ would pull a C++ runtime into
 * a build whose whole point is that the folder needs nothing installed.
 */
#ifdef _WIN32

#define COBJMACROS
#define CINTERFACE

#include <initguid.h>
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <ksmedia.h>

#include "ezwasapi.h"

#include <stdio.h>
#include <stdlib.h>      /* atoi, for a device named by index */
#include <string.h>

/* ---- state --------------------------------------------------------------- */

static IMMDevice        *g_dev;
static IAudioClient     *g_client;
static IAudioRenderClient *g_render;
static IAudioClock      *g_clock;
static HANDLE            g_event;
static HANDLE            g_thread;
static volatile LONG     g_running;
static EzWasapiMix       g_mix;
static UINT32            g_buffer_frames;
static UINT64            g_clock_freq;
static int               g_rate;
static int               g_bits;        /* 16 or 32 */
static int               g_float;       /* 32-bit is IEEE float, not int */
static char              g_err[256];

static void fail(const char *what, HRESULT hr)
{
    const char *why;

    switch (hr) {
    case AUDCLNT_E_DEVICE_IN_USE:
        why = "another program already holds it in exclusive mode"; break;
    case AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED:
        why = "exclusive mode is disabled for this device in Sound settings "
              "(Advanced -> \"Allow applications to take exclusive control\")";
        break;
    case AUDCLNT_E_UNSUPPORTED_FORMAT:
        why = "the device will not accept 44.1 kHz stereo in exclusive mode";
        break;
    case AUDCLNT_E_ENDPOINT_CREATE_FAILED:
        why = "the endpoint could not be created"; break;
    case AUDCLNT_E_DEVICE_INVALIDATED:
        why = "the device went away"; break;
    default:
        why = 0; break;
    }
    if (why)
        snprintf(g_err, sizeof g_err, "%s: %s", what, why);
    else
        snprintf(g_err, sizeof g_err, "%s: HRESULT 0x%08lx", what,
                 (unsigned long)hr);
}

const char *ezWasapiError(void)
{
    return g_err[0] ? g_err : "no error";
}

int ezWasapiActive(void)
{
    return g_client != 0;
}

/* ---- enumeration --------------------------------------------------------- */

/* The endpoint's friendly name, as ASCII. Non-ASCII characters become '?'
 * rather than mojibake: the string is only ever shown on the port's own
 * 640x480 bitmap font, which has no glyphs above 0x7f anyway. */
static void friendly_name(IMMDevice *d, char *out, size_t n)
{
    IPropertyStore *ps = 0;
    PROPVARIANT pv;
    size_t i;

    out[0] = 0;
    if (FAILED(IMMDevice_OpenPropertyStore(d, STGM_READ, &ps)))
        return;
    PropVariantInit(&pv);
    if (SUCCEEDED(IPropertyStore_GetValue(ps, &PKEY_Device_FriendlyName, &pv))
        && pv.pwszVal) {
        for (i = 0; i + 1 < n && pv.pwszVal[i]; i++)
            out[i] = (pv.pwszVal[i] < 0x80) ? (char)pv.pwszVal[i] : '?';
        out[i] = 0;
    }
    PropVariantClear(&pv);
    IPropertyStore_Release(ps);
}

/* One COM init per thread that touches these. Idempotent: RPC_E_CHANGED_MODE
 * means somebody already initialised it differently, which is fine - we do not
 * own the apartment, we only need one. */
static void com_init(void)
{
    CoInitializeEx(0, COINIT_MULTITHREADED);
}

static IMMDeviceCollection *endpoints(IMMDeviceEnumerator **en_out)
{
    IMMDeviceEnumerator *en = 0;
    IMMDeviceCollection *col = 0;

    com_init();
    if (FAILED(CoCreateInstance(&CLSID_MMDeviceEnumerator, 0, CLSCTX_ALL,
                                &IID_IMMDeviceEnumerator, (void **)&en)))
        return 0;
    if (FAILED(IMMDeviceEnumerator_EnumAudioEndpoints(en, eRender,
                                                      DEVICE_STATE_ACTIVE,
                                                      &col))) {
        IMMDeviceEnumerator_Release(en);
        return 0;
    }
    *en_out = en;
    return col;
}

int ezWasapiDevices(EzAudioDevice *out, int max)
{
    IMMDeviceEnumerator *en = 0;
    IMMDeviceCollection *col;
    UINT n = 0, i;
    int written = 0;

    if (!out || max <= 0)
        return 0;
    col = endpoints(&en);
    if (!col)
        return 0;

    IMMDeviceCollection_GetCount(col, &n);
    for (i = 0; i < n && written < max; i++) {
        IMMDevice *d = 0;

        if (FAILED(IMMDeviceCollection_Item(col, i, &d)))
            continue;
        snprintf(out[written].id, sizeof out[written].id, "%u", i);
        friendly_name(d, out[written].name, sizeof out[written].name);
        if (!out[written].name[0])
            snprintf(out[written].name, sizeof out[written].name,
                     "render endpoint %u", i);
        written++;
        IMMDevice_Release(d);
    }
    IMMDeviceCollection_Release(col);
    IMMDeviceEnumerator_Release(en);
    return written;
}

static int str_is_number(const char *s)
{
    if (!s || !*s)
        return 0;
    for (; *s; s++)
        if (*s < '0' || *s > '9')
            return 0;
    return 1;
}

static int name_contains(const char *hay, const char *needle)
{
    size_t hn = strlen(hay), nn = strlen(needle), i, j;

    if (nn == 0 || nn > hn)
        return 0;
    for (i = 0; i + nn <= hn; i++) {
        for (j = 0; j < nn; j++) {
            int a = hay[i + j], b = needle[j];
            if (a >= 'A' && a <= 'Z') a += 32;
            if (b >= 'A' && b <= 'Z') b += 32;
            if (a != b)
                break;
        }
        if (j == nn)
            return 1;
    }
    return 0;
}

static int is_default_word(const char *s)
{
    static const char kWord[] = "default";
    size_t i;

    for (i = 0; i < sizeof kWord - 1; i++) {
        int c = s[i];
        if (c >= 'A' && c <= 'Z')
            c += 32;
        if (c != kWord[i])
            return 0;
    }
    return s[sizeof kWord - 1] == 0;
}

/* An index, a name substring, or the default endpoint. See the header. */
static IMMDevice *pick_device(const char *want)
{
    IMMDeviceEnumerator *en = 0;
    IMMDeviceCollection *col;
    IMMDevice *found = 0;
    UINT n = 0, i;

    /* "default" as well as empty: ez2play's bare `--audio-exclusive` has to
     * name SOMETHING, because an empty device means "stay shared" to
     * ezAudioExclusiveDevice. */
    if (!want || !want[0] || is_default_word(want)) {
        com_init();
        if (FAILED(CoCreateInstance(&CLSID_MMDeviceEnumerator, 0, CLSCTX_ALL,
                                    &IID_IMMDeviceEnumerator, (void **)&en))) {
            snprintf(g_err, sizeof g_err, "no audio endpoint enumerator");
            return 0;
        }
        if (FAILED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(en, eRender,
                                                               eConsole,
                                                               &found)))
            found = 0;
        IMMDeviceEnumerator_Release(en);
        if (!found)
            snprintf(g_err, sizeof g_err, "no default render endpoint");
        return found;
    }

    col = endpoints(&en);
    if (!col) {
        snprintf(g_err, sizeof g_err, "no audio endpoint enumerator");
        return 0;
    }
    IMMDeviceCollection_GetCount(col, &n);

    if (str_is_number(want)) {
        UINT idx = (UINT)atoi(want);

        if (idx < n && FAILED(IMMDeviceCollection_Item(col, idx, &found)))
            found = 0;
        if (idx >= n)
            snprintf(g_err, sizeof g_err,
                     "device %u: there are only %u render endpoints", idx, n);
    } else {
        for (i = 0; i < n && !found; i++) {
            IMMDevice *d = 0;
            char name[96];

            if (FAILED(IMMDeviceCollection_Item(col, i, &d)))
                continue;
            friendly_name(d, name, sizeof name);
            if (name_contains(name, want))
                found = d;                 /* keep the reference */
            else
                IMMDevice_Release(d);
        }
        if (!found)
            snprintf(g_err, sizeof g_err,
                     "no render endpoint's name contains \"%s\"", want);
    }

    IMMDeviceCollection_Release(col);
    IMMDeviceEnumerator_Release(en);
    return found;
}

/* ---- the render thread --------------------------------------------------- */

/* Interleaved stereo float -> whatever the device took. Clamping happens in
 * the mixer; this only converts. */
static void convert(const float *src, void *dst, int frames)
{
    int i, n = frames * 2;

    if (g_float) {
        memcpy(dst, src, (size_t)n * sizeof(float));
    } else if (g_bits == 32) {
        int *d = (int *)dst;
        for (i = 0; i < n; i++) {
            float v = src[i];
            if (v >  1.0f) v =  1.0f;
            if (v < -1.0f) v = -1.0f;
            d[i] = (int)(v * 2147483392.0f);   /* 2^31 - 256, no wrap at 1.0 */
        }
    } else {
        short *d = (short *)dst;
        for (i = 0; i < n; i++) {
            float v = src[i];
            if (v >  1.0f) v =  1.0f;
            if (v < -1.0f) v = -1.0f;
            d[i] = (short)(v * 32767.0f);
        }
    }
}

static DWORD WINAPI render_thread(LPVOID param)
{
    /* THE ONE THING THAT MAKES AN EXCLUSIVE STREAM ACTUALLY WORK. At a 3 ms
     * period a normal-priority thread misses its deadline the moment anything
     * else wants the core, and a missed deadline in exclusive mode is a hard
     * glitch - there is no mixer underneath to paper over it. "Pro Audio" is
     * the MMCSS task Windows reserves for exactly this. */
    DWORD task_index = 0;
    HANDLE mmcss = 0;
    HMODULE avrt = LoadLibraryA("avrt.dll");     /* Vista on: XP has none */
    HANDLE (WINAPI *set)(LPCSTR, LPDWORD) = 0;
    BOOL (WINAPI *revert)(HANDLE) = 0;
    static float mix[8192 * 2];

    (void)param;
    CoInitializeEx(0, COINIT_MULTITHREADED);
    if (avrt) {
        set = (HANDLE (WINAPI *)(LPCSTR, LPDWORD))(void *)
              GetProcAddress(avrt, "AvSetMmThreadCharacteristicsA");
        revert = (BOOL (WINAPI *)(HANDLE))(void *)
                 GetProcAddress(avrt, "AvRevertMmThreadCharacteristics");
    }
    if (set && revert)
        mmcss = set("Pro Audio", &task_index);

    while (InterlockedCompareExchange(&g_running, 1, 1)) {
        BYTE *buf = 0;
        UINT32 pad = 0, avail;
        HRESULT hr;

        if (WaitForSingleObject(g_event, 200) != WAIT_OBJECT_0)
            continue;
        if (!InterlockedCompareExchange(&g_running, 1, 1))
            break;

        /* In EXCLUSIVE event-driven mode the whole buffer comes free every
         * period, so padding is 0 and `avail` is the buffer size. Asking
         * anyway keeps this correct if it is ever run shared. */
        hr = IAudioClient_GetCurrentPadding(g_client, &pad);
        avail = SUCCEEDED(hr) ? g_buffer_frames - pad : g_buffer_frames;
        if (avail == 0)
            continue;
        if (avail > 8192)
            avail = 8192;

        if (FAILED(IAudioRenderClient_GetBuffer(g_render, avail, &buf)))
            continue;

        memset(mix, 0, (size_t)avail * 2 * sizeof(float));
        if (g_mix)
            g_mix(mix, (int)avail);
        convert(mix, buf, (int)avail);

        IAudioRenderClient_ReleaseBuffer(g_render, avail, 0);
    }

    if (mmcss)
        revert(mmcss);
    CoUninitialize();
    return 0;
}

/* ---- opening ------------------------------------------------------------- */

static void fill_format(WAVEFORMATEXTENSIBLE *w, int rate, int bits, int flt)
{
    memset(w, 0, sizeof *w);
    w->Format.nChannels       = 2;
    w->Format.nSamplesPerSec  = (DWORD)rate;
    w->Format.wBitsPerSample  = (WORD)bits;
    w->Format.nBlockAlign     = (WORD)(2 * bits / 8);
    w->Format.nAvgBytesPerSec = (DWORD)rate * w->Format.nBlockAlign;

    /* WAVEFORMATEXTENSIBLE, not plain WAVEFORMATEX. Exclusive mode is the
     * hardware's own format and drivers are much more likely to accept the
     * extensible form - it is the only one that can state a channel mask and
     * a valid-bits count, and several drivers reject the plain struct for
     * anything but 16-bit. */
    w->Format.wFormatTag     = WAVE_FORMAT_EXTENSIBLE;
    w->Format.cbSize         = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    w->Samples.wValidBitsPerSample = (WORD)bits;
    w->dwChannelMask         = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
    w->SubFormat             = flt ? KSDATAFORMAT_SUBTYPE_IEEE_FLOAT
                                   : KSDATAFORMAT_SUBTYPE_PCM;
}

/* Try the formats a card is likely to take, in the order that costs least.
 * 16-bit integer first: it is the one format every endpoint supports in
 * exclusive mode, and the game's own samples are 16-bit, so converting to
 * anything wider would only add a step. */
static int negotiate(WAVEFORMATEXTENSIBLE *chosen, int rate)
{
    static const struct { int bits, flt; } kTry[] = {
        { 16, 0 }, { 32, 0 }, { 32, 1 }
    };
    size_t i;

    for (i = 0; i < sizeof kTry / sizeof kTry[0]; i++) {
        WAVEFORMATEXTENSIBLE w;

        fill_format(&w, rate, kTry[i].bits, kTry[i].flt);
        if (IAudioClient_IsFormatSupported(g_client, AUDCLNT_SHAREMODE_EXCLUSIVE,
                                           &w.Format, 0) == S_OK) {
            *chosen = w;
            g_bits  = kTry[i].bits;
            g_float = kTry[i].flt;
            return 1;
        }
    }
    return 0;
}

/* Initialize, and handle the one failure every WASAPI exclusive implementation
 * has to handle.
 *
 * AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED means the period we asked for does not
 * divide the device's buffer alignment. The documented recovery is to ask the
 * client what size it ended up wanting, compute the period THAT implies, throw
 * the client away - it cannot be re-Initialized - and start again with the new
 * period. Skipping this makes the backend fail on a large fraction of real
 * hardware, which is why it is here rather than "later". */
static HRESULT init_client(IMMDevice *dev, WAVEFORMATEXTENSIBLE *fmt,
                           REFERENCE_TIME period)
{
    HRESULT hr;

    hr = IAudioClient_Initialize(g_client, AUDCLNT_SHAREMODE_EXCLUSIVE,
                                 AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                 period, period, &fmt->Format, 0);
    if (hr != AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED)
        return hr;

    if (FAILED(IAudioClient_GetBufferSize(g_client, &g_buffer_frames)))
        return hr;

    /* The period the aligned buffer implies, rounded as the SDK says. */
    period = (REFERENCE_TIME)(10000.0 * 1000 * g_buffer_frames
                              / fmt->Format.nSamplesPerSec + 0.5);

    IAudioClient_Release(g_client);
    g_client = 0;
    if (FAILED(IMMDevice_Activate(dev, &IID_IAudioClient, CLSCTX_ALL, 0,
                                  (void **)&g_client)))
        return AUDCLNT_E_ENDPOINT_CREATE_FAILED;

    return IAudioClient_Initialize(g_client, AUDCLNT_SHAREMODE_EXCLUSIVE,
                                   AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                   period, period, &fmt->Format, 0);
}

int ezWasapiOpen(const char *device, int rate, EzWasapiMix mix)
{
    WAVEFORMATEXTENSIBLE fmt;
    REFERENCE_TIME def_period = 0, min_period = 0;
    HRESULT hr;

    if (g_client)
        return 1;
    g_err[0] = 0;
    g_mix = mix;
    g_rate = rate;

    g_dev = pick_device(device);
    if (!g_dev)
        return 0;

    hr = IMMDevice_Activate(g_dev, &IID_IAudioClient, CLSCTX_ALL, 0,
                            (void **)&g_client);
    if (FAILED(hr)) {
        fail("Activate", hr);
        ezWasapiClose();
        return 0;
    }

    if (!negotiate(&fmt, rate)) {
        snprintf(g_err, sizeof g_err,
                 "the device will not take %d Hz stereo in exclusive mode at "
                 "16, 32 or float", rate);
        ezWasapiClose();
        return 0;
    }

    /* THE MINIMUM PERIOD, which is the entire point of being here. Shared mode
     * runs at the mixer's period (10 ms is typical); exclusive mode can run at
     * the hardware's own, which is usually 3 ms and sometimes less. */
    IAudioClient_GetDevicePeriod(g_client, &def_period, &min_period);
    if (min_period <= 0)
        min_period = def_period > 0 ? def_period : 30000;   /* 3 ms */

    hr = init_client(g_dev, &fmt, min_period);
    if (FAILED(hr)) {
        fail("Initialize", hr);
        ezWasapiClose();
        return 0;
    }

    if (FAILED(IAudioClient_GetBufferSize(g_client, &g_buffer_frames))) {
        snprintf(g_err, sizeof g_err, "GetBufferSize failed");
        ezWasapiClose();
        return 0;
    }

    g_event = CreateEventW(0, FALSE, FALSE, 0);
    if (!g_event || FAILED(IAudioClient_SetEventHandle(g_client, g_event))) {
        snprintf(g_err, sizeof g_err, "SetEventHandle failed");
        ezWasapiClose();
        return 0;
    }

    hr = IAudioClient_GetService(g_client, &IID_IAudioRenderClient,
                                 (void **)&g_render);
    if (FAILED(hr)) {
        fail("GetService(IAudioRenderClient)", hr);
        ezWasapiClose();
        return 0;
    }

    /* IAudioClock, not a frame counter of our own: judgement reads this, so it
     * has to be what the DEVICE has rendered, not what we have handed it. */
    if (SUCCEEDED(IAudioClient_GetService(g_client, &IID_IAudioClock,
                                          (void **)&g_clock)))
        IAudioClock_GetFrequency(g_clock, &g_clock_freq);

    /* Prime the buffer with silence so the first period does not underrun
     * between Start() and the render thread's first wake-up. */
    {
        BYTE *buf = 0;

        if (SUCCEEDED(IAudioRenderClient_GetBuffer(g_render, g_buffer_frames,
                                                   &buf)))
            IAudioRenderClient_ReleaseBuffer(g_render, g_buffer_frames,
                                             AUDCLNT_BUFFERFLAGS_SILENT);
    }

    InterlockedExchange(&g_running, 1);
    g_thread = CreateThread(0, 0, render_thread, 0, 0, 0);
    if (!g_thread) {
        snprintf(g_err, sizeof g_err, "could not start the render thread");
        InterlockedExchange(&g_running, 0);
        ezWasapiClose();
        return 0;
    }

    hr = IAudioClient_Start(g_client);
    if (FAILED(hr)) {
        fail("Start", hr);
        ezWasapiClose();
        return 0;
    }
    return 1;
}

Uint64 ezWasapiFramesPlayed(void)
{
    UINT64 pos = 0;

    if (!g_clock || g_clock_freq == 0)
        return 0;
    if (FAILED(IAudioClock_GetPosition(g_clock, &pos, 0)))
        return 0;
    /* GetPosition is in units of the clock's frequency, which for a render
     * client is bytes per second - not frames. Scale to frames. */
    return (Uint64)((double)pos * (double)g_rate / (double)g_clock_freq);
}

void ezWasapiClose(void)
{
    if (g_thread) {
        InterlockedExchange(&g_running, 0);
        SetEvent(g_event);
        WaitForSingleObject(g_thread, 2000);
        CloseHandle(g_thread);
        g_thread = 0;
    }
    InterlockedExchange(&g_running, 0);

    if (g_client)
        IAudioClient_Stop(g_client);
    if (g_clock)  { IAudioClock_Release(g_clock);              g_clock = 0; }
    if (g_render) { IAudioRenderClient_Release(g_render);      g_render = 0; }
    if (g_client) { IAudioClient_Release(g_client);            g_client = 0; }
    if (g_dev)    { IMMDevice_Release(g_dev);                  g_dev = 0; }
    if (g_event)  { CloseHandle(g_event);                      g_event = 0; }
    g_mix = 0;
    g_buffer_frames = 0;
    g_clock_freq = 0;
}

#endif /* _WIN32 */

/* See ezasio.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * Uses the Steinberg ASIO SDK headers under their GPLv3 option; they are
 * vendored in this tree inside 2EZConfig and recorded in ../../ATTRIBUTION.md.
 */
#ifdef _WIN32

#define COBJMACROS
#define CINTERFACE

#include <windows.h>
#include <objbase.h>

#include "asiosys.h"
#ifdef __i386__
#pragma pack(push, 4)       /* asio.h packs for MSVC only: a driver's layout */
#include "asio.h"
#pragma pack(pop)
#else
#include "asio.h"
#endif

#include "ezasio.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- the driver interface, by hand -------------------------------------- */
/* ezasio.h explains the two calling conventions of a 32-bit driver. The
 * order is IUnknown's three followed by the ASIO methods, exactly as the SDK's
 * C++ interface declares them - a vtable is its declaration order. */

typedef struct EzAsio EzAsio;

#ifdef __i386__
#define COMCALL  __stdcall
#define ASIOCALL __thiscall
#else
#define COMCALL
#define ASIOCALL
#endif

typedef struct EzAsioVtbl {
    long          (COMCALL *QueryInterface)(EzAsio *, const GUID *, void **);
    unsigned long (COMCALL *AddRef)(EzAsio *);
    unsigned long (COMCALL *Release)(EzAsio *);

    AsioBool (ASIOCALL *init)(EzAsio *, void *sysHandle);
    void     (ASIOCALL *getDriverName)(EzAsio *, char *name);
    long     (ASIOCALL *getDriverVersion)(EzAsio *);
    void     (ASIOCALL *getErrorMessage)(EzAsio *, char *string);
    long     (ASIOCALL *start)(EzAsio *);
    long     (ASIOCALL *stop)(EzAsio *);
    long     (ASIOCALL *getChannels)(EzAsio *, long *in, long *out);
    long     (ASIOCALL *getLatencies)(EzAsio *, long *in, long *out);
    long     (ASIOCALL *getBufferSize)(EzAsio *, long *min, long *max, long *pref,
                              long *gran);
    long     (ASIOCALL *canSampleRate)(EzAsio *, AsioSampleRate);
    long     (ASIOCALL *getSampleRate)(EzAsio *, AsioSampleRate *);
    long     (ASIOCALL *setSampleRate)(EzAsio *, AsioSampleRate);
    long     (ASIOCALL *getClockSources)(EzAsio *, void *clocks, long *num);
    long     (ASIOCALL *setClockSource)(EzAsio *, long ref);
    long     (ASIOCALL *getSamplePosition)(EzAsio *, ASIOSamples *, ASIOTimeStamp *);
    long     (ASIOCALL *getChannelInfo)(EzAsio *, AsioChannelInfo *);
    long     (ASIOCALL *createBuffers)(EzAsio *, AsioBufferInfo *, long numChannels,
                              long bufferSize, AsioCallbacks *);
    long     (ASIOCALL *disposeBuffers)(EzAsio *);
    long     (ASIOCALL *controlPanel)(EzAsio *);
    long     (ASIOCALL *future)(EzAsio *, long selector, void *opt);
    long     (ASIOCALL *outputReady)(EzAsio *);
} EzAsioVtbl;

struct EzAsio { const EzAsioVtbl *v; };

#define ASIO_MAX_DRIVERS 32

typedef struct {
    /* 256 because a registry key name can be, and matching happens against
     * the FULL name - it is only on the way out to EzAudioDevice, which is a
     * display string, that it is allowed to be cut. */
    char  name[256];
    CLSID clsid;
} AsioEntry;

/* ---- state --------------------------------------------------------------
 * ASIO's callbacks carry no user pointer, so the state they need is
 * file-scope. That is the SDK's shape, not a shortcut: one driver at a time is
 * all ASIO offers anyway. */

static EzAsio      *g_drv;
static EzAsioMix    g_mix;
static int          g_rate;
static long         g_bufsize;
static long         g_sample_type;
static int          g_started;
static int          g_buffers_made;
static AsioBufferInfo g_bufinfo[2];      /* two output channels */
static char         g_err[256];
static Uint64       g_fallback_frames;   /* if getSamplePosition is unusable */
static int          g_position_ok;

static void say(const char *fmt, const char *a)
{
    if (a)
        snprintf(g_err, sizeof g_err, fmt, a);
    else
        snprintf(g_err, sizeof g_err, "%s", fmt);
}

const char *ezAsioError(void)
{
    return g_err[0] ? g_err : "no error";
}

int ezAsioActive(void)
{
    return g_drv != 0 && g_started;
}

/* ---- enumeration --------------------------------------------------------
 *
 * Out of the registry, and WITHOUT loading anything: every driver registers
 * itself under HKLM\SOFTWARE\ASIO\<name> with a CLSID value, so the list can
 * be shown without instantiating a driver that might grab the hardware or pop
 * a dialog. `--audio-devices` therefore stays safe to run on a live cabinet.
 *
 * WOW64 matters here and is the usual reason a driver "is not there": a 64-bit
 * process sees the 64-bit registry view, and a driver that only installed its
 * 32-bit half is not in it. That is a real limitation of a 64-bit build and
 * the error message says so rather than reporting an empty list. */
static int enumerate(AsioEntry *out, int max)
{
    HKEY root;
    int n = 0;
    DWORD i;

    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\ASIO", 0,
                      KEY_READ, &root) != ERROR_SUCCESS)
        return 0;

    for (i = 0; n < max; i++) {
        char subkey[256], clsid_str[64];
        DWORD len = sizeof subkey, type, cb = sizeof clsid_str;
        HKEY k;
        WCHAR wide[64];

        if (RegEnumKeyExA(root, i, subkey, &len, 0, 0, 0, 0) != ERROR_SUCCESS)
            break;
        if (RegOpenKeyExA(root, subkey, 0, KEY_READ, &k) != ERROR_SUCCESS)
            continue;

        if (RegQueryValueExA(k, "CLSID", 0, &type, (LPBYTE)clsid_str, &cb)
            == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ)) {
            clsid_str[sizeof clsid_str - 1] = 0;
            MultiByteToWideChar(CP_ACP, 0, clsid_str, -1, wide,
                                (int)(sizeof wide / sizeof wide[0]));
            if (CLSIDFromString(wide, &out[n].clsid) == NOERROR) {
                /* The DESCRIPTION value is the pretty name where it exists;
                 * the key name is what everything else calls the driver, and
                 * is what a person will have seen in another application. */
                DWORD dcb = sizeof out[n].name;

                if (RegQueryValueExA(k, "Description", 0, &type,
                                     (LPBYTE)out[n].name, &dcb)
                        != ERROR_SUCCESS || out[n].name[0] == 0)
                    snprintf(out[n].name, sizeof out[n].name, "%s", subkey);
                out[n].name[sizeof out[n].name - 1] = 0;
                n++;
            }
        }
        RegCloseKey(k);
    }
    RegCloseKey(root);
    return n;
}

int ezAsioDevices(EzAudioDevice *out, int max)
{
    AsioEntry list[ASIO_MAX_DRIVERS];
    int n, i;

    if (!out || max <= 0)
        return 0;
    n = enumerate(list, ASIO_MAX_DRIVERS);
    if (n > max)
        n = max;
    for (i = 0; i < n; i++) {
        snprintf(out[i].id, sizeof out[i].id, "%d", i);
        /* Deliberately truncating: EzAudioDevice.name is a display field and
         * the row it lands on is 640 pixels wide. Matching in ezAsioOpen is
         * done against the untruncated name. */
        snprintf(out[i].name, sizeof out[i].name, "%.*s",
                 (int)sizeof out[i].name - 1, list[i].name);
    }
    return n;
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

/* ---- conversion ---------------------------------------------------------
 *
 * ASIO hands out ONE BUFFER PER CHANNEL, not an interleaved one, so this
 * deinterleaves as well as converting. Getting that wrong does not fail
 * loudly - it plays, at half speed, with the channels smeared - so it is worth
 * being explicit that `src` is stereo-interleaved and `l`/`r` are not. */
static float clampf(float v)
{
    if (v >  1.0f) return  1.0f;
    if (v < -1.0f) return -1.0f;
    return v;
}

static void convert_out(const float *src, void *l, void *r, long frames)
{
    long i;

    switch (g_sample_type) {
    case ASIOSTInt32LSB: {
        int *dl = (int *)l, *dr = (int *)r;
        for (i = 0; i < frames; i++) {
            float a = clampf(src[i * 2]), b = clampf(src[i * 2 + 1]);
            dl[i] = (int)(a * 2147483392.0f);
            dr[i] = (int)(b * 2147483392.0f);
        }
        break;
    }
    case ASIOSTInt16LSB: {
        short *dl = (short *)l, *dr = (short *)r;
        for (i = 0; i < frames; i++) {
            float a = clampf(src[i * 2]), b = clampf(src[i * 2 + 1]);
            dl[i] = (short)(a * 32767.0f);
            dr[i] = (short)(b * 32767.0f);
        }
        break;
    }
    case ASIOSTFloat32LSB: {
        float *dl = (float *)l, *dr = (float *)r;
        for (i = 0; i < frames; i++) {
            dl[i] = src[i * 2];
            dr[i] = src[i * 2 + 1];
        }
        break;
    }
    case ASIOSTInt24LSB: {
        /* Three bytes per sample, little-endian, packed. Rare but real - some
         * interfaces offer nothing else. */
        unsigned char *dl = (unsigned char *)l, *dr = (unsigned char *)r;
        for (i = 0; i < frames; i++) {
            float a = clampf(src[i * 2]), b = clampf(src[i * 2 + 1]);
            int va = (int)(a * 8388607.0f);
            int vb = (int)(b * 8388607.0f);
            dl[i * 3] = (unsigned char)(va & 0xff);
            dl[i * 3 + 1] = (unsigned char)((va >> 8) & 0xff);
            dl[i * 3 + 2] = (unsigned char)((va >> 16) & 0xff);
            dr[i * 3] = (unsigned char)(vb & 0xff);
            dr[i * 3 + 1] = (unsigned char)((vb >> 8) & 0xff);
            dr[i * 3 + 2] = (unsigned char)((vb >> 16) & 0xff);
        }
        break;
    }
    default:
        /* Never reached: open() refuses a type this does not handle rather
         * than starting and playing noise. */
        break;
    }
}

/* ---- the callbacks ------------------------------------------------------ */

static void buffer_switch(long index, AsioBool direct)
{
    static float mix[8192 * 2];
    long frames = g_bufsize;

    (void)direct;
    if (!g_mix || frames <= 0)
        return;
    if (frames > 8192)
        frames = 8192;

    memset(mix, 0, (size_t)frames * 2 * sizeof(float));
    g_mix(mix, (int)frames);
    convert_out(mix, g_bufinfo[0].buffers[index], g_bufinfo[1].buffers[index],
                frames);

    g_fallback_frames += (Uint64)frames;

    /* Drivers that asked for it want to be told the buffer is ready. Harmless
     * on those that did not: outputReady returns ASE_NotPresent and that is
     * the documented "no thanks". */
    if (g_drv)
        g_drv->v->outputReady(g_drv);
}

static AsioTime *buffer_switch_time(AsioTime *params, long index,
                                    AsioBool direct)
{
    buffer_switch(index, direct);
    return params;
}

static void sample_rate_changed(AsioSampleRate rate)
{
    (void)rate;   /* nothing to do: we demanded one and the driver took it */
}

static long asio_message(long selector, long value, void *msg, double *opt)
{
    (void)value; (void)msg; (void)opt;
    switch (selector) {
    case kAsioSelectorSupported:
        return 0;                 /* only the two below, answered directly */
    case kAsioEngineVersion:
        return 2;
    case kAsioSupportsTimeInfo:
        return 1;
    case kAsioResetRequest:
    case kAsioResyncRequest:
    case kAsioLatenciesChanged:
        /* Acknowledged but not acted on. A reset means reopening the driver,
         * which cannot be done from inside its own callback; the honest
         * behaviour is to keep playing with what we have rather than to
         * pretend. If a device really goes away the audio stops, and the log
         * is where that shows up. */
        return 1;
    default:
        return 0;
    }
}

static AsioCallbacks g_callbacks;

/* ---- opening ------------------------------------------------------------ */

static void release_all(void)
{
    if (g_drv) {
        if (g_started) {
            g_drv->v->stop(g_drv);
            g_started = 0;
        }
        if (g_buffers_made) {
            g_drv->v->disposeBuffers(g_drv);
            g_buffers_made = 0;
        }
        g_drv->v->Release(g_drv);
        g_drv = 0;
    }
    g_mix = 0;
    g_bufsize = 0;
    g_position_ok = 0;
}

static int type_supported(long t)
{
    return t == ASIOSTInt32LSB || t == ASIOSTInt16LSB
        || t == ASIOSTFloat32LSB || t == ASIOSTInt24LSB;
}

static const char *type_name(long t)
{
    return t == ASIOSTInt32LSB   ? "int32"
         : t == ASIOSTInt16LSB   ? "int16"
         : t == ASIOSTInt24LSB   ? "int24"
         : t == ASIOSTFloat32LSB ? "float32"
                                 : "an unsupported sample format";
}

int ezAsioOpen(const char *device, int rate, EzAsioMix mix)
{
    AsioEntry list[ASIO_MAX_DRIVERS];
    AsioChannelInfo ci;
    long in_ch = 0, out_ch = 0;
    long bmin = 0, bmax = 0, bpref = 0, bgran = 0;
    int n, pick = -1, i;

    if (g_drv)
        return 1;
    g_err[0] = 0;
    g_fallback_frames = 0;

    n = enumerate(list, ASIO_MAX_DRIVERS);
    if (n == 0) {
        say("no ASIO driver is registered on this machine (a 64-bit build "
            "sees only 64-bit drivers)", 0);
        return 0;
    }

    if (!device || !device[0]) {
        pick = 0;
    } else if (str_is_number(device)) {
        pick = atoi(device);
        if (pick < 0 || pick >= n) {
            snprintf(g_err, sizeof g_err,
                     "driver %d: there are only %d ASIO drivers", pick, n);
            return 0;
        }
    } else {
        for (i = 0; i < n && pick < 0; i++)
            if (name_contains(list[i].name, device))
                pick = i;
        if (pick < 0) {
            say("no ASIO driver's name contains \"%s\"", device);
            return 0;
        }
    }

    /* APARTMENT-THREADED, NOT MULTITHREADED, AND THIS IS NOT A PREFERENCE.
     * ASIO drivers register `ThreadingModel = Apartment`. Create one from an
     * MTA thread and COM does the correct thing - it marshals the object
     * through a proxy - and ASIO drivers do not implement marshalling, so the
     * creation fails outright or, worse, returns a proxy whose method calls go
     * nowhere. Every ASIO host initialises STA; WineASIO refused to
     * instantiate at all under MTA, which is how this was found.
     *
     * RPC_E_CHANGED_MODE means the thread is already in the other apartment.
     * That is not fatal here and is not treated as an error: the WASAPI
     * backend may have initialised MTA on this same thread first, and its
     * apartment is the one that stands. It does mean ASIO can fail on a
     * thread that has already gone MTA, which is why ezAudioInit tries ASIO
     * BEFORE WASAPI rather than after. */
    CoInitializeEx(0, COINIT_APARTMENTTHREADED);

    /* ASIO'S OTHER ODDITY: the driver is created with the IID equal to the
     * CLSID. There is no separate interface id - the class IS the interface -
     * so the usual `&IID_ISomething` is the clsid again. Every ASIO host does
     * this and nothing else works. */
    {
        HRESULT hr = CoCreateInstance(&list[pick].clsid, 0,
                                      CLSCTX_INPROC_SERVER,
                                      &list[pick].clsid, (void **)&g_drv);

        if (hr != S_OK || !g_drv) {
            g_drv = 0;
            snprintf(g_err, sizeof g_err,
                     "could not create the ASIO driver \"%.60s\" "
                     "(HRESULT 0x%08lx)",
                     list[pick].name, (unsigned long)hr);
            return 0;
        }
    }

    /* init() takes the application's main window on some drivers and null on
     * most. Null is what a host with no window of its own passes, and the
     * port's window does not exist yet at audio-init time anyway. */
    if (g_drv->v->init(g_drv, 0) != AsioTrue) {
        char msg[128];

        msg[0] = 0;
        g_drv->v->getErrorMessage(g_drv, msg);
        msg[sizeof msg - 1] = 0;
        snprintf(g_err, sizeof g_err, "%.60s would not initialise%s%s",
                 list[pick].name, msg[0] ? ": " : "", msg);
        release_all();
        return 0;
    }

    if (g_drv->v->getChannels(g_drv, &in_ch, &out_ch) != ASE_OK || out_ch < 2) {
        snprintf(g_err, sizeof g_err,
                 "%.60s offers %ld output channels; the game needs 2",
                 list[pick].name, out_ch);
        release_all();
        return 0;
    }

    /* ASIO DOES NOT RESAMPLE. A driver that will not run at 44.1 kHz is not a
     * driver we can use - forcing 48 would mean resampling in the game, which
     * is the thing this backend exists to avoid, and the shared path already
     * does it better. */
    if (g_drv->v->canSampleRate(g_drv, (AsioSampleRate)rate) != ASE_OK) {
        snprintf(g_err, sizeof g_err,
                 "%.60s will not run at %d Hz", list[pick].name, rate);
        release_all();
        return 0;
    }
    if (g_drv->v->setSampleRate(g_drv, (AsioSampleRate)rate) != ASE_OK) {
        snprintf(g_err, sizeof g_err,
                 "%.60s refused %d Hz (is another program using it?)",
                 list[pick].name, rate);
        release_all();
        return 0;
    }

    if (g_drv->v->getBufferSize(g_drv, &bmin, &bmax, &bpref, &bgran) != ASE_OK
        || bpref <= 0) {
        say("%.60s would not report a buffer size", list[pick].name);
        release_all();
        return 0;
    }
    /* THE DRIVER'S PREFERRED SIZE, not the smallest it admits to. The minimum
     * is frequently a number the hardware cannot actually sustain, and an ASIO
     * underrun is an audible click with nothing underneath to hide it. The
     * preferred size is the one the vendor stands behind, and the user can
     * lower it in the driver's own control panel, which is where that setting
     * belongs. */
    g_bufsize = bpref;

    /* What the driver wants to be handed. It is per-channel and can differ in
     * principle; in practice both output channels are the same type, and the
     * first is what we ask about. */
    memset(&ci, 0, sizeof ci);
    ci.channel = 0;
    ci.is_input = AsioFalse;
    if (g_drv->v->getChannelInfo(g_drv, &ci) != ASE_OK) {
        say("%.60s would not describe its output channels",
            list[pick].name);
        release_all();
        return 0;
    }
    g_sample_type = ci.type;
    if (!type_supported(g_sample_type)) {
        snprintf(g_err, sizeof g_err,
                 "%.60s wants sample format %ld, which this port does not write",
                 list[pick].name, g_sample_type);
        release_all();
        return 0;
    }

    g_mix = mix;
    g_rate = rate;

    g_callbacks.buffer_switch = buffer_switch;
    g_callbacks.sample_rate_did_change = sample_rate_changed;
    g_callbacks.asio_message = asio_message;
    g_callbacks.buffer_switch_time_info = buffer_switch_time;

    g_bufinfo[0].is_input = AsioFalse;
    g_bufinfo[0].channel_num = 0;
    g_bufinfo[1].is_input = AsioFalse;
    g_bufinfo[1].channel_num = 1;

    if (g_drv->v->createBuffers(g_drv, g_bufinfo, 2, g_bufsize, &g_callbacks)
        != ASE_OK) {
        snprintf(g_err, sizeof g_err,
                 "%.60s would not create buffers at %ld frames",
                 list[pick].name, g_bufsize);
        release_all();
        return 0;
    }
    g_buffers_made = 1;

    /* Whether the driver's own position counter is usable. Some report
     * nothing until started; asking once here only decides which clock
     * ezAsioFramesPlayed uses. */
    {
        ASIOSamples pos;
        ASIOTimeStamp ts;

        memset(&pos, 0, sizeof pos);
        memset(&ts, 0, sizeof ts);
        g_position_ok = g_drv->v->getSamplePosition(g_drv, &pos, &ts) == ASE_OK;
    }

    if (g_drv->v->start(g_drv) != ASE_OK) {
        say("%.60s would not start", list[pick].name);
        release_all();
        return 0;
    }
    g_started = 1;

    SDL_Log("ezAsioOpen: %.80s - %ld frames, %s, %d Hz", list[pick].name,
            g_bufsize, type_name(g_sample_type), rate);
    return 1;
}

Uint64 ezAsioFramesPlayed(void)
{
    ASIOSamples pos;
    ASIOTimeStamp ts;

    if (!g_drv || !g_started)
        return 0;
    if (!g_position_ok)
        return g_fallback_frames;

    memset(&pos, 0, sizeof pos);
    memset(&ts, 0, sizeof ts);
    if (g_drv->v->getSamplePosition(g_drv, &pos, &ts) != ASE_OK)
        return g_fallback_frames;

    /* SPLIT, NOT A 64-BIT INT. asiosys.h sets NATIVE_INT64 to 0 on Windows, so
     * ASIOSamples is a { hi, lo } pair however wide the machine is - reading
     * it as an int64 gives a number that is wrong by 2^32 and only on some
     * builds, which is the worst kind of wrong. */
    return ((Uint64)(unsigned long)pos.hi << 32) | (unsigned long)pos.lo;
}

void ezAsioClose(void)
{
    release_all();
    g_fallback_frames = 0;
}

#endif /* _WIN32 */

/* ASIO output backend for Hypersonik.
 *
 * Plays the same role as wasapi.c: owns the snd_service, pulls buffered
 * game audio through snd_mixer and pushes it to the output device. The
 * WASAPI backend renders from its own realtime thread; here the ASIO
 * driver calls us back on its hardware-paced thread instead.
 *
 * WASAPI-exclusive -> ASIO translation approach ported from spice2x
 * (hooks/audio/implementations/asio.cpp), reduced to the fixed format
 * Hypersonik mixes in: 16-bit signed / 44100 Hz / stereo.
 */

#include <windows.h>
#include <objbase.h>
#include <mmreg.h>

#include <assert.h>
#include <new>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "asiosys.h"
#include "asio.h"
#include "iasiodrv.h"
#include "asiolist.h"

extern "C" {
#include "defs.h"
#include "hr.h"
#include "snd-mixer.h"
#include "snd-service.h"
#include "trace.h"
}

#include "asio-out.h"

#ifdef HYPERSONIK_EMBEDDED
#include "eq_processor.h"
#endif

struct asio_out {
    AsioDriverList *drivers;
    IAsio *driver;
    struct snd_service *svc;
    struct snd_mixer *mixer;
    int16_t *scratch;               /* interleaved stereo mix, nframes */
    long nframes;
    AsioSampleType sample_type;
    AsioBufferInfo buffer_infos[2];
    AsioCallbacks callbacks;
    bool buffers_created;
    bool started;
};

/* The ASIO callback ABI has no context parameter, so a single active
 * instance it is. Hypersonik's ds_api is a process singleton anyway. */
static struct asio_out *asio_out_instance;
static char asio_out_cfg_driver[MAXDRVNAMELEN];

static const WAVEFORMATEX asio_out_sys_wfx = {
    WAVE_FORMAT_PCM,    /* wFormatTag */
    2,                  /* nChannels */
    44100,              /* nSamplesPerSec */
    176400,             /* nAvgBytesPerSec */
    4,                  /* nBlockAlign */
    16,                 /* wBitsPerSample */
    0,                  /* cbSize */
};

static size_t asio_out_sample_size(AsioSampleType type)
{
    switch (type) {
    case ASIOSTInt16LSB:
        return 2;
    case ASIOSTInt24LSB:
        return 3;
    case ASIOSTInt32LSB:
    case ASIOSTFloat32LSB:
        return 4;
    case ASIOSTFloat64LSB:
        return 8;
    default:
        return 0;
    }
}

/* Deinterleave one channel out of the int16 stereo mix and convert it to
 * the driver's native sample type. */
static void asio_out_write_channel(
        const int16_t *src,
        void *dst,
        long nframes,
        AsioSampleType type)
{
    long i;

    switch (type) {
    case ASIOSTInt16LSB: {
        int16_t *d = (int16_t *) dst;

        for (i = 0; i < nframes; i++) {
            d[i] = src[i * 2];
        }

        break;
    }
    case ASIOSTInt24LSB: {
        uint8_t *d = (uint8_t *) dst;

        for (i = 0; i < nframes; i++) {
            int32_t v = ((int32_t) src[i * 2]) << 8;

            d[i * 3 + 0] = (uint8_t) (v);
            d[i * 3 + 1] = (uint8_t) (v >> 8);
            d[i * 3 + 2] = (uint8_t) (v >> 16);
        }

        break;
    }
    case ASIOSTInt32LSB: {
        int32_t *d = (int32_t *) dst;

        for (i = 0; i < nframes; i++) {
            d[i] = ((int32_t) src[i * 2]) << 16;
        }

        break;
    }
    case ASIOSTFloat32LSB: {
        float *d = (float *) dst;

        for (i = 0; i < nframes; i++) {
            d[i] = src[i * 2] / 32768.0f;
        }

        break;
    }
    case ASIOSTFloat64LSB: {
        double *d = (double *) dst;

        for (i = 0; i < nframes; i++) {
            d[i] = src[i * 2] / 32768.0;
        }

        break;
    }
    default:
        break;
    }
}

static void asio_out_buffer_switch(long index, AsioBool direct_process)
{
    struct asio_out *self = asio_out_instance;
    size_t ch;

    (void) direct_process;

    if (self == NULL || !self->started) {
        return;
    }

    snd_service_intake(self->svc, self->mixer);
    snd_mixer_mix(self->mixer, self->scratch);
#ifdef HYPERSONIK_EMBEDDED
    EqProcessor_processInt16Stereo(self->scratch, self->nframes);
#endif
    snd_service_exhaust(self->svc);

    for (ch = 0; ch < lengthof(self->buffer_infos); ch++) {
        asio_out_write_channel(
                self->scratch + ch,
                self->buffer_infos[ch].buffers[index],
                self->nframes,
                self->sample_type);
    }

#ifndef NDEBUG
    /* Diagnostic tap: HS_DUMP=1 writes the raw int16 mix and the converted
     * channel-0 driver buffer for the first ~3 seconds to the game dir. */
    {
        static FILE *dump_mix, *dump_out;
        static int dump_count = -1;

        if (dump_count == -1) {
            dump_count = getenv("HS_DUMP") ? 0 : -2;
        }

        /* Arm on the first non-silent mix so the window covers real audio */
        if (dump_count == 0) {
            long i;

            for (i = 0; i < self->nframes * 2; i++) {
                if (self->scratch[i] != 0) {
                    break;
                }
            }

            if (i == self->nframes * 2) {
                goto dump_skip;
            }
        }

        if (dump_count >= 0 && dump_count < 2000) {
            if (dump_mix == NULL) {
                dump_mix = fopen("hs-dump-mix.raw", "wb");
                dump_out = fopen("hs-dump-out0.raw", "wb");
            }

            if (dump_mix != NULL) {
                fwrite(self->scratch, 4, self->nframes, dump_mix);
            }

            if (dump_out != NULL) {
                fwrite(self->buffer_infos[0].buffers[index],
                        asio_out_sample_size(self->sample_type),
                        self->nframes,
                        dump_out);
            }

            if (++dump_count == 2000) {
                fclose(dump_mix);
                fclose(dump_out);
                dump_mix = NULL;
                dump_out = NULL;
                trace("HS_DUMP complete");
            }
        }

dump_skip:;
    }
#endif

    /* Not all drivers support this; error is ignored by design */
    self->driver->output_ready();
}

static void asio_out_sample_rate_did_change(AsioSampleRate rate)
{
    trace("ASIO driver changed sample rate to %f, expect degraded audio",
            (double) rate);
}

static long asio_out_asio_message(
        long selector,
        long value,
        void *message,
        double *opt)
{
    (void) message;
    (void) opt;

    switch (selector) {
    case kAsioSelectorSupported:
        switch (value) {
        case kAsioEngineVersion:
        case kAsioResyncRequest:
        case kAsioOverload:
            return 1;
        default:
            return 0;
        }
    case kAsioEngineVersion:
        return 2;
    case kAsioResyncRequest:
        return 1;
    case kAsioOverload:
        trace("ASIO driver reported overload (audio dropout)");
        return 1;
    default:
        return 0;
    }
}

void asio_out_configure(const char *driver_name)
{
    if (driver_name == NULL) {
        driver_name = "";
    }

    strncpy(asio_out_cfg_driver, driver_name, sizeof(asio_out_cfg_driver) - 1);
    asio_out_cfg_driver[sizeof(asio_out_cfg_driver) - 1] = '\0';
}

static HRESULT asio_out_open_driver(struct asio_out *self)
{
    IAsio *driver;
    size_t driver_id;
    bool found;
    LONG rc;

    self->drivers = new (std::nothrow) AsioDriverList();

    if (self->drivers == NULL) {
        return E_OUTOFMEMORY;
    }

    if (self->drivers->driver_list.empty()) {
        trace("No ASIO drivers are installed on this system");

        return E_FAIL;
    }

    driver_id = 0;
    found = (asio_out_cfg_driver[0] == '\0');

    for (const auto &drv : self->drivers->driver_list) {
        trace("Found ASIO driver %i: \"%s\" (%s)",
                (int) drv.id, drv.name, drv.dll_path);

        if (!found && _stricmp(drv.name, asio_out_cfg_driver) == 0) {
            driver_id = drv.id;
            found = true;
        }
    }

    if (!found) {
        trace("Requested ASIO driver \"%s\" was not found",
                asio_out_cfg_driver);

        return E_FAIL;
    }

    driver = NULL;
    rc = self->drivers->open_driver(driver_id, (void **) &driver);

    if (rc != 0 || driver == NULL) {
        trace("Failed to instantiate ASIO driver %i: rc = %i",
                (int) driver_id, (int) rc);

        return E_FAIL;
    }

    if (!driver->init(GetDesktopWindow())) {
        char error[124];

        memset(error, 0, sizeof(error));
        driver->get_error_message(error);
        error[sizeof(error) - 1] = '\0';
        trace("ASIO driver init failed: %s", error);

        /* Driver instance is owned and released by AsioDriverList */

        return E_FAIL;
    }

    driver->AddRef();
    self->driver = driver;

    trace("Using ASIO driver %i: \"%s\"",
            (int) driver_id,
            self->drivers->driver_list[driver_id].name);

    return S_OK;
}

static HRESULT asio_out_setup_stream(struct asio_out *self)
{
    AsioChannelInfo ci;
    AsioError r;
    long inputs;
    long outputs;
    long min_size;
    long max_size;
    long preferred_size;
    long granularity;
    size_t sample_size;
    size_t ch;
    size_t i;

    inputs = 0;
    outputs = 0;
    r = self->driver->get_channels(&inputs, &outputs);

    if (r != ASE_OK || outputs < 2) {
        trace("ASIO get_channels failed or too few outputs: r = %i, outputs = %i",
                (int) r, (int) outputs);

        return E_FAIL;
    }

    r = self->driver->get_buffer_size(
            &min_size,
            &max_size,
            &preferred_size,
            &granularity);

    if (r != ASE_OK || preferred_size <= 0) {
        trace("ASIO get_buffer_size failed: r = %i", (int) r);

        return E_FAIL;
    }

    self->nframes = preferred_size;

    for (ch = 0; ch < lengthof(self->buffer_infos); ch++) {
        memset(&ci, 0, sizeof(ci));
        ci.channel = (long) ch;
        ci.is_input = AsioFalse;

        r = self->driver->get_channel_info(&ci);

        if (r != ASE_OK) {
            trace("ASIO get_channel_info(%i) failed: r = %i",
                    (int) ch, (int) r);

            return E_FAIL;
        }

        if (ch == 0) {
            self->sample_type = ci.type;
        } else if (ci.type != self->sample_type) {
            trace("ASIO output channels disagree on sample type (%i vs %i)",
                    (int) self->sample_type, (int) ci.type);

            return E_FAIL;
        }
    }

    sample_size = asio_out_sample_size(self->sample_type);

    if (sample_size == 0) {
        trace("ASIO driver sample type %i is not supported",
                (int) self->sample_type);

        return E_FAIL;
    }

    r = self->driver->set_sample_rate(44100.0);

    if (r != ASE_OK) {
        AsioSampleRate current = 0.0;

        self->driver->get_sample_rate(&current);

        if (current != 44100.0) {
            trace("ASIO driver does not accept 44100 Hz: r = %i", (int) r);

            return E_FAIL;
        }
    }

    self->callbacks.buffer_switch = asio_out_buffer_switch;
    self->callbacks.sample_rate_did_change = asio_out_sample_rate_did_change;
    self->callbacks.asio_message = asio_out_asio_message;
    self->callbacks.buffer_switch_time_info = NULL;

    for (ch = 0; ch < lengthof(self->buffer_infos); ch++) {
        self->buffer_infos[ch].is_input = AsioFalse;
        self->buffer_infos[ch].channel_num = (long) ch;
        self->buffer_infos[ch].buffers[0] = NULL;
        self->buffer_infos[ch].buffers[1] = NULL;
    }

    r = self->driver->create_buffers(
            self->buffer_infos,
            lengthof(self->buffer_infos),
            self->nframes,
            &self->callbacks);

    if (r != ASE_OK) {
        trace("ASIO create_buffers failed: r = %i", (int) r);

        return E_FAIL;
    }

    self->buffers_created = true;

    /* Pre-roll silence so garbage isn't played on start */

    for (ch = 0; ch < lengthof(self->buffer_infos); ch++) {
        for (i = 0; i < lengthof(self->buffer_infos[ch].buffers); i++) {
            memset( self->buffer_infos[ch].buffers[i],
                    0,
                    self->nframes * sample_size);
        }
    }

    trace(  "Negotiated ASIO mixing latency of %i frames (%f sec)",
            (int) self->nframes,
            self->nframes / (double) asio_out_sys_wfx.nSamplesPerSec);

    return S_OK;
}

HRESULT asio_out_alloc(struct asio_out **out)
{
    struct asio_out *self = NULL;
    HRESULT hr;
    int r;

    trace_enter();
    assert(out != NULL);

    *out = NULL;

    if (asio_out_instance != NULL) {
        hr = E_UNEXPECTED;

        goto end;
    }

    self = new (std::nothrow) asio_out();

    if (self == NULL) {
        hr = E_OUTOFMEMORY;

        goto end;
    }

    r = snd_service_alloc(&self->svc);

    if (r < 0) {
        hr = hr_from_errno(r);

        goto end;
    }

    hr = asio_out_open_driver(self);

    if (FAILED(hr)) {
        goto end;
    }

    hr = asio_out_setup_stream(self);

    if (FAILED(hr)) {
        goto end;
    }

    r = snd_mixer_alloc(&self->mixer, self->nframes, 2);

    if (r < 0) {
        trace("snd_mixer_alloc() failed: r = %i", r);
        hr = hr_from_errno(r);

        goto end;
    }

    self->scratch = (int16_t *) calloc(self->nframes, 2 * sizeof(int16_t));

    if (self->scratch == NULL) {
        hr = E_OUTOFMEMORY;

        goto end;
    }

    asio_out_instance = self;
    *out = self;
    self = NULL;
    hr = S_OK;

end:
    asio_out_free(self);
    trace_exit();

    return hr;
}

void asio_out_free(struct asio_out *self)
{
    if (self == NULL) {
        return;
    }

    asio_out_stop(self);

    if (self->driver != NULL) {
        if (self->buffers_created) {
            self->driver->dispose_buffers();
        }

        self->driver->Release();
        self->driver = NULL;
    }

    /* Releases the driver instance it owns and balances CoInitialize */
    delete self->drivers;

    snd_mixer_free(self->mixer);
    free(self->scratch);
    snd_service_free(self->svc);

    if (asio_out_instance == self) {
        asio_out_instance = NULL;
    }

    delete self;
}

HRESULT asio_out_start(struct asio_out *self)
{
    AsioError r;

    assert(self != NULL);

    if (self->started) {
        return S_FALSE;
    }

    self->started = true;
    r = self->driver->start();

    if (r != ASE_OK) {
        self->started = false;
        trace("ASIO driver start failed: r = %i", (int) r);

        return E_FAIL;
    }

    trace("ASIO output running");

    return S_OK;
}

HRESULT asio_out_stop(struct asio_out *self)
{
    AsioError r;

    assert(self != NULL);

    if (!self->started) {
        return S_FALSE;
    }

    r = self->driver->stop();
    self->started = false;

    if (r != ASE_OK) {
        trace("ASIO driver stop failed: r = %i", (int) r);

        return E_FAIL;
    }

    return S_OK;
}

HRESULT asio_out_snd_client_alloc(
        struct asio_out *self,
        struct snd_client **out)
{
    int r;

    assert(self != NULL);

    r = snd_client_alloc(out, self->svc);

    return hr_from_errno(r);
}

const WAVEFORMATEX *asio_out_get_sys_format(const struct asio_out *self)
{
    assert(self != NULL);

    return &asio_out_sys_wfx;
}

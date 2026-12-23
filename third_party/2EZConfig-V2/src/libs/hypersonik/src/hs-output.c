#include <windows.h>
#include <mmreg.h>

#include <assert.h>
#include <stdlib.h>

#include "asio-out.h"
#include "hs-output.h"
#include "trace.h"
#include "wasapi.h"

struct hs_output {
    struct wasapi *wasapi;
    struct asio_out *asio;
};

static int hs_output_use_asio = 0;

void hs_output_set_backend(int use_asio, const char *asio_driver_name)
{
    hs_output_use_asio = use_asio;
    asio_out_configure(asio_driver_name);
}

HRESULT hs_output_alloc(struct hs_output **out)
{
    struct hs_output *output;
    HRESULT hr;

    assert(out != NULL);

    *out = NULL;
    output = calloc(sizeof(*output), 1);

    if (output == NULL) {
        return E_OUTOFMEMORY;
    }

    if (hs_output_use_asio) {
        hr = asio_out_alloc(&output->asio);

        if (FAILED(hr)) {
            trace("ASIO output failed to initialize (hr=%08x), "
                  "falling back to WASAPI", hr);
            output->asio = NULL;
        }
    }

    if (output->asio == NULL) {
        hr = wasapi_alloc(&output->wasapi);

        if (FAILED(hr)) {
            free(output);

            return hr;
        }
    }

    *out = output;

    return S_OK;
}

void hs_output_free(struct hs_output *output)
{
    if (output == NULL) {
        return;
    }

    asio_out_free(output->asio);
    wasapi_free(output->wasapi);
    free(output);
}

HRESULT hs_output_start(struct hs_output *output)
{
    assert(output != NULL);

    if (output->asio != NULL) {
        return asio_out_start(output->asio);
    }

    return wasapi_start(output->wasapi);
}

HRESULT hs_output_snd_client_alloc(
        struct hs_output *output,
        struct snd_client **out)
{
    assert(output != NULL);

    if (output->asio != NULL) {
        return asio_out_snd_client_alloc(output->asio, out);
    }

    return wasapi_snd_client_alloc(output->wasapi, out);
}

const WAVEFORMATEX *hs_output_get_sys_format(const struct hs_output *output)
{
    assert(output != NULL);

    if (output->asio != NULL) {
        return asio_out_get_sys_format(output->asio);
    }

    return wasapi_get_sys_format(output->wasapi);
}

#pragma once

#include <winerror.h>
#include <mmreg.h>

#include "snd-service.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Output backend selector: dispatches to the WASAPI exclusive backend
 * (wasapi.c) or the ASIO backend (asio-out.cpp). If ASIO is requested but
 * fails to initialize, falls back to WASAPI. */

struct hs_output;

/* Must be called before the first DirectSoundCreate reaches Hypersonik.
 * asio_driver_name: registry name of the ASIO driver, "" = first found. */
void hs_output_set_backend(int use_asio, const char *asio_driver_name);

HRESULT hs_output_alloc(struct hs_output **out);
void hs_output_free(struct hs_output *output);
HRESULT hs_output_start(struct hs_output *output);
HRESULT hs_output_snd_client_alloc(
        struct hs_output *output,
        struct snd_client **out);
const WAVEFORMATEX *hs_output_get_sys_format(const struct hs_output *output);

#ifdef __cplusplus
}
#endif

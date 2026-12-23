#pragma once

#include <winerror.h>
#include <mmreg.h>

#include "snd-service.h"

#ifdef __cplusplus
extern "C" {
#endif

struct asio_out;

/* Must be called before asio_out_alloc. Empty name = first driver found. */
void asio_out_configure(const char *driver_name);

HRESULT asio_out_alloc(struct asio_out **out);
void asio_out_free(struct asio_out *aout);
HRESULT asio_out_start(struct asio_out *aout);
HRESULT asio_out_stop(struct asio_out *aout);
HRESULT asio_out_snd_client_alloc(
        struct asio_out *aout,
        struct snd_client **out);
const WAVEFORMATEX *asio_out_get_sys_format(const struct asio_out *aout);

#ifdef __cplusplus
}
#endif

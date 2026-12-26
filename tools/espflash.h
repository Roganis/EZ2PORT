/* Writing a program into an ESP32-S3 over its own USB, for ez2reader.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The chip has a loader in ROM that no failed write can damage. The two lines of
 * its USB serial port start it, and it takes SLIP packets: Espressif's documented
 * serial protocol, in the steps and the order esptool takes them, without the
 * program esptool puts in RAM first. */
#ifndef EZ2_ESPFLASH_H
#define EZ2_ESPFLASH_H

#include <stddef.h>

typedef struct esp_wire {
    void *ctx;
    int  (*read)(void *ctx, void *b, int n);        /* bytes, 0 = none yet, -1 = gone */
    int  (*write)(void *ctx, const void *b, int n); /* 1 = all of it */
    void (*lines)(void *ctx, int dtr, int rts);
    void (*nap)(int ms);
    double (*now)(void);                            /* seconds */
    void (*progress)(int percent);
} esp_wire;

#define ESP_APP_AT 0x10000u         /* where the reader's program is */

enum { ESP_OK_ = 0,
       ESP_SILENT,                  /* the loader did not answer: nothing was written */
       ESP_STRANGER,                /* not the program this is one of: nothing was written */
       ESP_FAILED };                /* it stopped on the way: do it again */

/* The program in a file: whole, for this chip, and called `name`. Its version, or
 * 0. `why` then says what is wrong. */
int esp_image_version(const unsigned char *image, size_t n, const char *name, const char **why);

/* Puts it over the one of the same name that the chip has now. The first 4 KB,
 * with the name, go last: whatever is cut short can be known and done again. */
int esp_write(const esp_wire *w, const unsigned char *image, size_t n, const char *name);

void esp_md5_hex(const unsigned char *p, size_t n, char out[33]);

#endif

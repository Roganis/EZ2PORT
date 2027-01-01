/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
/*
 * PN532 over SPI.
 *
 * The PN532 runs NXP's own firmware and performs ISO 14443-3 anticollision
 * itself: one InListPassiveTarget command returns a UID.
 *
 * Two things about the SPI link are easy to get wrong:
 *   - the PN532 is LSB-first, unlike almost everything else
 *   - every exchange is framed, checksummed, and acknowledged
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PN532_OK = 0,
    PN532_ERR_TIMEOUT,      /* no card, or the chip did not answer   */
    PN532_ERR_FRAME,        /* malformed or badly checksummed reply  */
    PN532_ERR_NO_ACK,       /* command was not acknowledged          */
    PN532_ERR_NO_ROOM,
    PN532_ERR_SPI,
} pn532_status_t;

typedef enum {
    PN532_CARD = 0,         /* ISO 14443-A: MIFARE, NTAG...                       */
    PN532_FELICA,           /* Suica, PASMO, e-amusement with the Amusement IC    */
    PN532_PHONE,            /* a phone with the card app, which says its own id   */
    PN532_PASSING,          /* a phone or a bank card whose id is another each time */
} pn532_tech_t;

typedef struct {
    uint8_t size;           /* 4, 7 or 10; 8 for FeliCa and the card app */
    uint8_t uid_byte[10];
    uint8_t sak;            /* SEL_RES */
    uint16_t atqa;          /* SENS_RES */
    uint8_t tech;           /* pn532_tech_t */
} pn532_uid_t;

typedef struct {
    spi_host_device_t host;
    gpio_num_t sck;
    gpio_num_t mosi;
    gpio_num_t miso;
    gpio_num_t ss;
    int        clock_hz;    /* PN532 tops out at 5 MHz; 1 MHz is plenty */
} pn532_config_t;

esp_err_t      pn532_init(const pn532_config_t *cfg);

/* Firmware version: IC (0x32 for PN532), version, revision, support mask.
 * Any of the out pointers may be NULL. */
pn532_status_t pn532_firmware_version(uint8_t *ic, uint8_t *ver,
                                      uint8_t *rev, uint8_t *support);

/* Round-trips a command to prove the SPI link, independently of any RF. */
bool           pn532_selftest(void);

/* Probes the SPI link at several clocks and both bit orders, dumping the
 * raw MISO bytes. Called automatically when init fails; the dump identifies
 * a dead link far better than any decoded status can. */
void           pn532_diagnose(void);

/* Looks for one card: ISO 14443-A, then FeliCa. A phone is asked for the card
 * app (reader/phone in the port). Returns TIMEOUT when the field is empty,
 * which is the normal idle result. */
pn532_status_t pn532_read_uid(pn532_uid_t *uid);

bool           pn532_card_present(void);

/* Releases the selected target so the next poll re-detects it. */
void           pn532_release(void);

const char    *pn532_status_str(pn532_status_t s);
const char    *pn532_kind_str(const pn532_uid_t *uid);

#ifdef __cplusplus
}
#endif

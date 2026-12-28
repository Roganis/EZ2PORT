/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
/* The reader the program talks to: a PN532. Another one needs these names. */
#pragma once

#include "pn532.h"

typedef pn532_uid_t    nfc_uid_t;
typedef pn532_status_t nfc_status_t;

#define NFC_OK          PN532_OK
#define NFC_ERR_TIMEOUT PN532_ERR_TIMEOUT

#define nfc_reader_name()   "PN532"
#define nfc_read_uid        pn532_read_uid
#define nfc_release         pn532_release
#define nfc_status_str      pn532_status_str
#define nfc_picc_type_str   pn532_picc_type_str

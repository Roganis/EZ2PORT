/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
#include "pn532.h"

#include <stdio.h>
#include <string.h>

#include "esp_check.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "pn532";

/* SPI framing bytes, sent as the first byte of each chip-select window. */
#define SPI_DATA_WRITE   0x01
#define SPI_STATUS_READ  0x02
#define SPI_DATA_READ    0x03
#define SPI_READY        0x01

#define PN532_HOSTTOPN   0xD4
#define PN532_PNTOHOST   0xD5

#define CMD_GET_FIRMWARE 0x02
#define CMD_SAM_CONFIG   0x14
#define CMD_RF_CONFIG    0x32
#define CMD_IN_EXCHANGE  0x40
#define CMD_IN_LIST      0x4A
#define CMD_IN_RELEASE   0x52

/* Frames stay well inside the 64-byte no-DMA transfer limit. The longest
 * reply is InListPassiveTarget for a phone, its ATS behind the UID. */
#define FRAME_MAX        64

/*
 * Chip select is driven by hand rather than by the SPI peripheral.
 *
 * The PN532 powers up in a low-power state and wakes on a chip-select edge,
 * but it needs roughly 2 ms after that edge before it will clock data
 * correctly. Hardware CS only asserts for the duration of the transfer —
 * some tens of microseconds — so the chip stays asleep and answers nothing,
 * no matter how many times the command is retried.
 *
 * Once SAMConfiguration has taken it out of power-down the long wait is no
 * longer needed, so the setup time drops to something that does not cost
 * 2 ms of busy-wait on every poll of an empty field.
 */
#define CS_SETUP_WAKE_US 2000
#define CS_SETUP_RUN_US   120

static spi_device_handle_t s_dev;
static spi_host_device_t   s_host;
static gpio_num_t          s_ss       = GPIO_NUM_NC;
static gpio_num_t          s_miso     = GPIO_NUM_NC;
static int                 s_cs_setup = CS_SETUP_WAKE_US;

static const uint8_t ACK_FRAME[6] = { 0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00 };

/* ---------------------------------------------------------------------- */
/* Raw SPI                                                                 */
/* ---------------------------------------------------------------------- */

static esp_err_t spi_xfer(const uint8_t *tx, uint8_t *rx, size_t len)
{
    spi_transaction_t t = {
        .length    = 8 * len,
        .tx_buffer = tx,
        .rx_buffer = rx,
    };

    gpio_set_level(s_ss, 0);
    esp_rom_delay_us(s_cs_setup);
    esp_err_t err = spi_device_polling_transmit(s_dev, &t);
    gpio_set_level(s_ss, 1);

    return err;
}

/* The chip raises this once it has a reply waiting. */
static bool wait_ready(int timeout_ms)
{
    int64_t deadline = esp_timer_get_time() + (int64_t)timeout_ms * 1000;

    while (esp_timer_get_time() < deadline) {
        uint8_t tx[2] = { SPI_STATUS_READ, 0x00 };
        uint8_t rx[2] = { 0 };

        if (spi_xfer(tx, rx, sizeof(tx)) == ESP_OK && (rx[1] & 0x01) == SPI_READY) {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    return false;
}

/*
 * Normal information frame:
 *   00 00 FF LEN LCS TFI PD0..PDn DCS 00
 * LEN counts TFI plus the payload; LCS and DCS are two's-complement
 * checksums over LEN and over TFI+payload respectively.
 */
static esp_err_t write_command(const uint8_t *body, uint8_t body_len)
{
    uint8_t frame[FRAME_MAX];
    uint8_t i = 0;

    if ((size_t)body_len + 9 > sizeof(frame)) {
        return ESP_ERR_INVALID_SIZE;
    }

    frame[i++] = SPI_DATA_WRITE;
    frame[i++] = 0x00;
    frame[i++] = 0x00;
    frame[i++] = 0xFF;

    uint8_t len = body_len + 1;              /* +1 for TFI */
    frame[i++] = len;
    frame[i++] = (uint8_t)(~len + 1);        /* LCS */
    frame[i++] = PN532_HOSTTOPN;

    uint8_t sum = PN532_HOSTTOPN;
    for (uint8_t k = 0; k < body_len; k++) {
        frame[i++] = body[k];
        sum       += body[k];
    }
    frame[i++] = (uint8_t)(~sum + 1);        /* DCS */
    frame[i++] = 0x00;

    return spi_xfer(frame, NULL, i);
}

static bool read_ack(void)
{
    if (!wait_ready(50)) {
        return false;
    }

    uint8_t tx[1 + sizeof(ACK_FRAME)] = { SPI_DATA_READ };
    uint8_t rx[1 + sizeof(ACK_FRAME)] = { 0 };

    if (spi_xfer(tx, rx, sizeof(tx)) != ESP_OK) {
        return false;
    }
    return memcmp(&rx[1], ACK_FRAME, sizeof(ACK_FRAME)) == 0;
}

/* Reads a reply and hands back just the payload after TFI and the echoed
 * command byte. */
static pn532_status_t read_response(uint8_t *out, uint8_t *out_len, int timeout_ms)
{
    if (!wait_ready(timeout_ms)) {
        return PN532_ERR_TIMEOUT;
    }

    uint8_t tx[FRAME_MAX] = { SPI_DATA_READ };
    uint8_t rx[FRAME_MAX] = { 0 };

    if (spi_xfer(tx, rx, sizeof(tx)) != ESP_OK) {
        return PN532_ERR_SPI;
    }

    /* rx[0] is the turnaround byte; the frame starts after it. */
    const uint8_t *f = &rx[1];
    size_t         avail = sizeof(rx) - 1;

    if (f[0] != 0x00 || f[1] != 0x00 || f[2] != 0xFF) {
        return PN532_ERR_FRAME;
    }

    uint8_t len = f[3];
    uint8_t lcs = f[4];
    if ((uint8_t)(len + lcs) != 0x00 || len < 2) {
        return PN532_ERR_FRAME;
    }
    if ((size_t)len + 6 > avail) {
        return PN532_ERR_FRAME;
    }
    if (f[5] != PN532_PNTOHOST) {
        return PN532_ERR_FRAME;
    }

    uint8_t sum = 0;
    for (uint8_t i = 0; i < len; i++) {
        sum += f[5 + i];
    }
    if ((uint8_t)(sum + f[5 + len]) != 0x00) {
        return PN532_ERR_FRAME;               /* DCS mismatch */
    }

    /* f[5] = TFI, f[6] = command echo; payload follows. */
    uint8_t payload_len = len - 2;
    if (payload_len > *out_len) {
        return PN532_ERR_NO_ROOM;
    }
    memcpy(out, &f[7], payload_len);
    *out_len = payload_len;
    return PN532_OK;
}

static pn532_status_t command(const uint8_t *body, uint8_t body_len,
                              uint8_t *out, uint8_t *out_len, int timeout_ms)
{
    if (write_command(body, body_len) != ESP_OK) {
        return PN532_ERR_SPI;
    }
    if (!read_ack()) {
        return PN532_ERR_NO_ACK;
    }
    if (!out || !out_len) {
        uint8_t scratch[FRAME_MAX];
        uint8_t scratch_len = sizeof(scratch);
        return read_response(scratch, &scratch_len, timeout_ms);
    }
    return read_response(out, out_len, timeout_ms);
}

/* ---------------------------------------------------------------------- */
/* Bring-up and diagnosis                                                  */
/* ---------------------------------------------------------------------- */

static esp_err_t attach(int clock_hz, bool lsb_first)
{
    if (s_dev) {
        spi_bus_remove_device(s_dev);
        s_dev = NULL;
    }

    spi_device_interface_config_t dev = {
        .clock_speed_hz = clock_hz,
        .mode           = 0,
        .spics_io_num   = -1,          /* driven by hand, see the note above */
        .queue_size     = 1,
        /* The PN532 clocks data least-significant bit first, unlike almost
         * everything else. Letting the hardware do it avoids reversing every
         * byte in software. */
        .flags          = lsb_first ? SPI_DEVICE_BIT_LSBFIRST : 0,
    };
    return spi_bus_add_device(s_host, &dev, &s_dev);
}

/* Holds chip select low long enough for the chip to come out of power-down.
 * This is the single step whose absence makes a correctly wired PN532 look
 * completely dead. */
static void wakeup_pulse(void)
{
    gpio_set_level(s_ss, 0);
    esp_rom_delay_us(CS_SETUP_WAKE_US);
    gpio_set_level(s_ss, 1);
    vTaskDelay(pdMS_TO_TICKS(10));
}

static void hexdump(const char *label, const uint8_t *b, size_t n)
{
    char line[3 * 16 + 1];
    size_t shown = n > 16 ? 16 : n;

    for (size_t i = 0; i < shown; i++) {
        sprintf(&line[3 * i], "%02X ", b[i]);
    }
    line[3 * shown] = '\0';
    ESP_LOGW(TAG, "      %-11s %s", label, line);
}

/* One unvalidated round trip, logging whatever comes back on MISO. The raw
 * bytes say more about a dead link than any decoded status can. */
static void diag_probe(const char *what)
{
    ESP_LOGW(TAG, "    %s", what);

    uint8_t stx[2] = { SPI_STATUS_READ, 0x00 };
    uint8_t srx[2] = { 0 };
    spi_xfer(stx, srx, sizeof(stx));
    hexdump("status", srx, sizeof(srx));

    uint8_t body[1] = { CMD_GET_FIRMWARE };
    write_command(body, sizeof(body));
    vTaskDelay(pdMS_TO_TICKS(25));

    uint8_t rtx[16] = { SPI_DATA_READ };
    uint8_t rrx[16] = { 0 };
    spi_xfer(rtx, rrx, sizeof(rtx));
    hexdump("reply", rrx, sizeof(rrx));
}

/*
 * Electrical test, run once the framed probes have come up empty.
 *
 * A pin nothing is driving follows whichever internal pull resistor is
 * enabled; a pin under active drive ignores both. Comparing the two reads
 * says whether anything is on the other end of the wire at all, which no
 * amount of protocol probing can establish.
 */
static int read_with_pull(gpio_num_t pin, bool pull_up)
{
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << (uint32_t)pin,
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = pull_up ? GPIO_PULLUP_ENABLE    : GPIO_PULLUP_DISABLE,
        .pull_down_en = pull_up ? GPIO_PULLDOWN_DISABLE : GPIO_PULLDOWN_ENABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    gpio_config(&io);
    esp_rom_delay_us(1000);
    return gpio_get_level(pin);
}

static bool miso_driven(void)
{
    return read_with_pull(s_miso, true) == read_with_pull(s_miso, false);
}

void pn532_diagnose(void)
{
    const int clocks[] = { 1000000, 200000 };

    ESP_LOGW(TAG, "--- PN532 did not answer, probing the link ---");
    s_cs_setup = CS_SETUP_WAKE_US;

    for (int c = 0; c < 2; c++) {
        for (int lsb = 1; lsb >= 0; lsb--) {
            if (attach(clocks[c], lsb != 0) != ESP_OK) {
                continue;
            }
            wakeup_pulse();

            char what[40];
            snprintf(what, sizeof(what), "%d kHz, %s first",
                     clocks[c] / 1000, lsb ? "LSB" : "MSB");
            diag_probe(what);
        }
    }

    /* Hand the pins back so they can be read as plain GPIOs. Nothing runs
     * after this: the caller halts. */
    if (s_dev) {
        spi_bus_remove_device(s_dev);
        s_dev = NULL;
    }
    spi_bus_free(s_host);

    gpio_set_level(s_ss, 1);
    bool idle = miso_driven();

    gpio_set_level(s_ss, 0);
    esp_rom_delay_us(CS_SETUP_WAKE_US);
    bool selected = miso_driven();
    gpio_set_level(s_ss, 1);

    ESP_LOGW(TAG, "  MISO, chip select high: %s", idle     ? "driven" : "floating");
    ESP_LOGW(TAG, "  MISO, chip select low : %s", selected ? "driven" : "floating");

    if (!idle && !selected) {
        ESP_LOGW(TAG, "  => nothing is driving MISO: the module is not speaking SPI.");
        ESP_LOGW(TAG, "     A PN532 in UART or I2C mode leaves MISO undriven, so wrong");
        ESP_LOGW(TAG, "     mode and no power look the same here. In order of odds:");
        ESP_LOGW(TAG, "       1. DIP switches not on SPI. Only three combinations exist");
        ESP_LOGW(TAG, "          (0/0 UART, 1/0 I2C, 0/1 SPI) -- try all three.");
        ESP_LOGW(TAG, "       2. No 3V3 at the module. Power it from the 4-pin header;");
        ESP_LOGW(TAG, "          on some clones the 8-pin VCC pad is not connected.");
        ESP_LOGW(TAG, "       3. Held in reset -- tie RSTO to 3V3.");
    } else if (selected && !idle) {
        ESP_LOGW(TAG, "  => the module is alive and responds to chip select, so the");
        ESP_LOGW(TAG, "     wiring is good. This is a protocol or timing fault.");
    } else {
        ESP_LOGW(TAG, "  => MISO sits at a fixed level whatever chip select does.");
        ESP_LOGW(TAG, "     Look for a short, or MISO landing on the wrong pin.");
    }
    ESP_LOGW(TAG, "----------------------------------------------");
}

esp_err_t pn532_init(const pn532_config_t *cfg)
{
    s_host     = cfg->host;
    s_ss       = cfg->ss;
    s_miso     = cfg->miso;
    s_cs_setup = CS_SETUP_WAKE_US;

    gpio_config_t ss_io = {
        .pin_bit_mask = 1ULL << (uint32_t)cfg->ss,
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&ss_io), TAG, "ss gpio");
    gpio_set_level(cfg->ss, 1);

    spi_bus_config_t bus = {
        .sclk_io_num     = cfg->sck,
        .mosi_io_num     = cfg->mosi,
        .miso_io_num     = cfg->miso,
        .quadwp_io_num   = -1,
        .quadhd_io_num   = -1,
        .max_transfer_sz = FRAME_MAX,
    };
    /* No DMA: every frame fits the peripheral FIFO, and this sidesteps the
     * buffer alignment rules entirely. */
    ESP_RETURN_ON_ERROR(spi_bus_initialize(cfg->host, &bus, SPI_DMA_DISABLED),
                        TAG, "spi bus");
    ESP_RETURN_ON_ERROR(attach(cfg->clock_hz, true), TAG, "spi dev");

    vTaskDelay(pdMS_TO_TICKS(100));           /* let the module's rail settle */

    bool awake = false;
    for (int attempt = 0; attempt < 5 && !awake; attempt++) {
        wakeup_pulse();

        uint8_t ic = 0, ver = 0, rev = 0;
        if (pn532_firmware_version(&ic, &ver, &rev, NULL) == PN532_OK && ic == 0x32) {
            ESP_LOGI(TAG, "PN532 firmware v%d.%d", ver, rev);
            awake = true;
        }
    }
    if (!awake) {
        pn532_diagnose();
        ESP_LOGE(TAG, "no reply — check the DIP switches are set to SPI");
        return ESP_ERR_NOT_FOUND;
    }

    /* SAMConfiguration: normal mode, 1 s timeout, IRQ pin unused. This is
     * also what leaves power-down for good. */
    uint8_t sam[4] = { CMD_SAM_CONFIG, 0x01, 0x14, 0x00 };
    if (command(sam, sizeof(sam), NULL, NULL, 300) != PN532_OK) {
        ESP_LOGE(TAG, "SAMConfiguration failed");
        return ESP_FAIL;
    }

    /*
     * RFConfiguration item 5, MaxRetries. The default for passive
     * activation is 0xFF (retry forever), which would make every poll of an
     * empty field block indefinitely. Two attempts returns promptly.
     */
    uint8_t retries[5] = { CMD_RF_CONFIG, 0x05, 0xFF, 0x01, 0x02 };
    if (command(retries, sizeof(retries), NULL, NULL, 300) != PN532_OK) {
        ESP_LOGW(TAG, "could not set retry limit — polling may be slow");
    }

    s_cs_setup = CS_SETUP_RUN_US;
    ESP_LOGI(TAG, "ready on SPI%d", cfg->host + 1);
    return ESP_OK;
}

/* ---------------------------------------------------------------------- */
/* Public                                                                  */
/* ---------------------------------------------------------------------- */

pn532_status_t pn532_firmware_version(uint8_t *ic, uint8_t *ver,
                                      uint8_t *rev, uint8_t *support)
{
    uint8_t body[1] = { CMD_GET_FIRMWARE };
    uint8_t out[8];
    uint8_t out_len = sizeof(out);

    pn532_status_t st = command(body, sizeof(body), out, &out_len, 200);
    if (st != PN532_OK) {
        return st;
    }
    if (out_len < 4) {
        return PN532_ERR_FRAME;
    }
    if (ic)      *ic      = out[0];
    if (ver)     *ver     = out[1];
    if (rev)     *rev     = out[2];
    if (support) *support = out[3];
    return PN532_OK;
}

bool pn532_selftest(void)
{
    uint8_t ic = 0;
    return pn532_firmware_version(&ic, NULL, NULL, NULL) == PN532_OK && ic == 0x32;
}

/* The card app's name on a phone: F0, then EZ2PORT. */
static const uint8_t APP_AID[] = { 0xF0, 'E', 'Z', '2', 'P', 'O', 'R', 'T' };

static pn532_status_t read_type_a(pn532_uid_t *uid, uint8_t *target)
{
    /* One target, 106 kbps type A. One that speaks ISO 14443-4 is brought up to
     * it by the chip, and what it says of itself (ATS) comes behind the ID. */
    uint8_t body[3] = { CMD_IN_LIST, 0x01, 0x00 };
    uint8_t out[FRAME_MAX];
    uint8_t out_len = sizeof(out);

    pn532_status_t st = command(body, sizeof(body), out, &out_len, 200);
    if (st != PN532_OK) {
        return st;
    }

    /* out: NbTg, Tg, SENS_RES(2), SEL_RES, IDLen, ID... */
    if (out_len < 6 || out[0] == 0) {
        return PN532_ERR_TIMEOUT;             /* nothing in the field */
    }

    uint8_t id_len = out[5];
    if (id_len == 0 || id_len > sizeof(uid->uid_byte) || out_len < 6u + id_len) {
        return PN532_ERR_FRAME;
    }

    memset(uid, 0, sizeof(*uid));
    uid->atqa = (uint16_t)((out[2] << 8) | out[3]);
    uid->sak  = out[4];
    uid->size = id_len;
    memcpy(uid->uid_byte, &out[6], id_len);
    *target = out[1];

    /* Four bytes that begin with 08 are made up for the occasion (ISO 14443-3).
     * A plain memory card that has them is a copy, and its ID stays. */
    uid->tech = id_len == 4 && uid->uid_byte[0] == 0x08 && (uid->sak & 0x60) ? PN532_PASSING : PN532_CARD;
    return PN532_OK;
}

/* Asks for the card app. Its answer: 'E' 'Z', 1, eight bytes of ID, 90 00. */
static bool read_app(uint8_t target, pn532_uid_t *uid)
{
    uint8_t body[2 + 5 + sizeof(APP_AID) + 1] = { CMD_IN_EXCHANGE, target, 0x00, 0xA4, 0x04, 0x00, sizeof(APP_AID) };
    uint8_t out[FRAME_MAX];
    uint8_t out_len = sizeof(out);

    memcpy(&body[7], APP_AID, sizeof(APP_AID));

    pn532_status_t st = command(body, sizeof(body), out, &out_len, 1000);
    if (st != PN532_OK) {
        if (st == PN532_ERR_TIMEOUT) {        /* an ACK from the host ends a command */
            uint8_t stop[1 + sizeof(ACK_FRAME)] = { SPI_DATA_WRITE };
            memcpy(&stop[1], ACK_FRAME, sizeof(ACK_FRAME));
            spi_xfer(stop, NULL, sizeof(stop));
        }
        return false;
    }
    if (out_len != 1 + 3 + 8 + 2 || (out[0] & 0x3F) != 0 || out[1] != 'E' || out[2] != 'Z' || out[3] != 1 ||
        out[12] != 0x90 || out[13] != 0x00) {
        return false;
    }
    memset(uid, 0, sizeof(*uid));
    uid->tech = PN532_PHONE;
    uid->size = 8;
    memcpy(uid->uid_byte, &out[4], 8);
    return true;
}

static pn532_status_t read_felica(uint16_t system, pn532_uid_t *uid)
{
    /* One target, 212 kbps FeliCa: polling for `system`, nothing more asked, one slot. */
    uint8_t body[8] = { CMD_IN_LIST, 0x01, 0x01, 0x00, (uint8_t)(system >> 8), (uint8_t)system, 0x00, 0x00 };
    uint8_t out[FRAME_MAX];
    uint8_t out_len = sizeof(out);

    pn532_status_t st = command(body, sizeof(body), out, &out_len, 200);
    if (st != PN532_OK) {
        return st;
    }
    if (out_len < 1 || out[0] == 0) {
        return PN532_ERR_TIMEOUT;
    }
    /* out: NbTg, Tg, length, 01, IDm(8), PMm(8) */
    if (out_len < 20 || out[2] < 18 || out[3] != 0x01) {
        return PN532_ERR_FRAME;
    }

    memset(uid, 0, sizeof(*uid));
    uid->size = 8;
    memcpy(uid->uid_byte, &out[4], 8);
    /* 01FE and 02FE are a phone's, made up by it. */
    uid->tech = uid->uid_byte[1] == 0xFE && uid->uid_byte[0] <= 2 ? PN532_PASSING : PN532_FELICA;
    /* A card that is several in one numbers them in the first four bits: which of
     * them answers must not make it another card. */
    uid->uid_byte[0] &= 0x0F;
    return PN532_OK;
}

pn532_status_t pn532_read_uid(pn532_uid_t *uid)
{
    uint8_t        target = 1;
    pn532_status_t st     = read_type_a(uid, &target);

    if (st == PN532_OK) {
        pn532_uid_t other;

        if ((uid->sak & 0x20) && read_app(target, &other)) {
            *uid = other;
        } else if (uid->tech == PN532_PASSING) {
            /* A phone may have a Suica in it as well, which has an ID of its own. */
            pn532_release();
            if ((read_felica(0xFFFF, &other) == PN532_OK && other.tech == PN532_FELICA) ||
                (read_felica(0x0003, &other) == PN532_OK && other.tech == PN532_FELICA)) {
                *uid = other;
            }
        }
        return PN532_OK;
    }
    if (st != PN532_ERR_TIMEOUT) {
        return st;
    }
    /* Any FeliCa card; then the railways' own, as a phone may answer to no other. */
    st = read_felica(0xFFFF, uid);
    return st == PN532_ERR_TIMEOUT ? read_felica(0x0003, uid) : st;
}

bool pn532_card_present(void)
{
    pn532_uid_t uid;
    return pn532_read_uid(&uid) == PN532_OK;
}

void pn532_release(void)
{
    uint8_t body[2] = { CMD_IN_RELEASE, 0x00 };   /* 0x00 = all targets */
    command(body, sizeof(body), NULL, NULL, 100);
}

const char *pn532_status_str(pn532_status_t s)
{
    switch (s) {
    case PN532_OK:          return "ok";
    case PN532_ERR_TIMEOUT: return "no card";
    case PN532_ERR_FRAME:   return "bad frame";
    case PN532_ERR_NO_ACK:  return "no ack";
    case PN532_ERR_NO_ROOM: return "buffer too small";
    case PN532_ERR_SPI:     return "SPI error";
    default:                return "unknown";
    }
}

const char *pn532_kind_str(const pn532_uid_t *uid)
{
    switch (uid->tech) {
    case PN532_FELICA:  return "FeliCa";
    case PN532_PHONE:   return "Phone";
    case PN532_PASSING: return "ID not its own";
    default:            break;
    }
    switch (uid->sak & 0x7F) {
    case 0x04: return "UID not complete";
    case 0x09: return "MIFARE Mini";
    case 0x08: return "MIFARE Classic 1K";
    case 0x18: return "MIFARE Classic 4K";
    case 0x00: return "MIFARE Ultralight or NTAG";
    case 0x10:
    case 0x11: return "MIFARE Plus";
    case 0x01: return "TNP3xxx";
    case 0x20: return "ISO/IEC 14443-4";
    case 0x40: return "ISO/IEC 18092 (NFC)";
    default:   return "unknown";
    }
}

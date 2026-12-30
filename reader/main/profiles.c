/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
#include "profiles.h"

#include <string.h>

#include "esp_log.h"
#include "mbedtls/sha256.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG     = "profiles";
static const char *NVS_NS  = "nfc";
/* v3: the record grew an option block and a last-play summary. The v2 key
 * is still read once, so an existing cabinet's registered cards and PINs
 * survive the upgrade instead of everyone having to re-register. */
static const char *NVS_KEY    = "profiles_v3";
static const char *NVS_KEY_V2 = "profiles_v2";

static profile_info_t s_profiles[PROFILE_MAX_COUNT];
static size_t         s_count;

static bool uid_equal(const profile_info_t *p, const uint8_t *uid, uint8_t uid_size)
{
    return p->uid_size == uid_size && memcmp(p->uid, uid, uid_size) == 0;
}

/* SHA-256 over (UID || PIN), truncated to 16 bytes. The UID is the salt. */
static void hash_pin(const uint8_t *uid, uint8_t uid_size,
                     const char *pin, uint8_t out[16])
{
    uint8_t full[32];
    mbedtls_sha256_context ctx;

    mbedtls_sha256_init(&ctx);
    mbedtls_sha256_starts(&ctx, 0);              /* 0 = SHA-256, not 224 */
    mbedtls_sha256_update(&ctx, uid, uid_size);
    mbedtls_sha256_update(&ctx, (const uint8_t *)pin, strlen(pin));
    mbedtls_sha256_finish(&ctx, full);
    mbedtls_sha256_free(&ctx);

    memcpy(out, full, 16);
}

/* Constant-time compare so a wrong PIN cannot be narrowed down by timing. */
static bool hash_equal(const uint8_t a[16], const uint8_t b[16])
{
    uint8_t diff = 0;
    for (int i = 0; i < 16; i++) {
        diff |= (uint8_t)(a[i] ^ b[i]);
    }
    return diff == 0;
}

static esp_err_t flush(void)
{
    nvs_handle_t h;
    esp_err_t    err = nvs_open(NVS_NS, NVS_READWRITE, &h);

    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_blob(h, NVS_KEY, s_profiles, s_count * sizeof(profile_info_t));
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

/* Reads a v2 blob into the v3 table, defaulting everything v2 did not have.
 * Returns true when something was carried over. The handle is read-only;
 * the caller rewrites under the new key. */
static bool migrate_v2(nvs_handle_t h)
{
    static profile_v2_t old_recs[PROFILE_MAX_COUNT];
    size_t len = 0;

    if (nvs_get_blob(h, NVS_KEY_V2, NULL, &len) != ESP_OK ||
        len == 0 || len > sizeof(old_recs)) {
        return false;
    }
    if (nvs_get_blob(h, NVS_KEY_V2, old_recs, &len) != ESP_OK) {
        return false;
    }

    size_t n = len / sizeof(profile_v2_t);
    for (size_t i = 0; i < n && i < PROFILE_MAX_COUNT; i++) {
        profile_info_t *p = &s_profiles[i];

        memset(p, 0, sizeof(*p));
        memcpy(p->uid, old_recs[i].uid, sizeof(p->uid));
        p->uid_size = old_recs[i].uid_size;
        memcpy(p->name, old_recs[i].name, sizeof(p->name));
        memcpy(p->pin_hash, old_recs[i].pin_hash, sizeof(p->pin_hash));
        p->has_pin = old_recs[i].has_pin;
        p->plays   = old_recs[i].plays;
        gameopts_defaults(&p->opts);
    }
    s_count = n < PROFILE_MAX_COUNT ? n : PROFILE_MAX_COUNT;

    ESP_LOGI(TAG, "migrated %u profile(s) from v2", (unsigned)s_count);
    return s_count > 0;
}

esp_err_t profiles_init(void)
{
    nvs_handle_t h;
    esp_err_t    err = nvs_open(NVS_NS, NVS_READONLY, &h);

    if (err == ESP_ERR_NVS_NOT_FOUND) {
        s_count = 0;
        ESP_LOGI(TAG, "no profiles stored yet");
        return ESP_OK;
    }
    if (err != ESP_OK) {
        return err;
    }

    size_t len = 0;
    err = nvs_get_blob(h, NVS_KEY, NULL, &len);
    if (err == ESP_OK && len > 0 && len <= sizeof(s_profiles)) {
        err     = nvs_get_blob(h, NVS_KEY, s_profiles, &len);
        s_count = (err == ESP_OK) ? len / sizeof(profile_info_t) : 0;
        nvs_close(h);
    } else {
        s_count = 0;
        err     = ESP_OK;                        /* absent is not an error */
        bool migrated = migrate_v2(h);
        nvs_close(h);
        if (migrated) {
            flush();                             /* rewrite under the v3 key */
        }
    }

    /* A blob written by a build with a shorter option table would leave
     * codes the descriptors no longer know. Clamp rather than trust. */
    for (size_t i = 0; i < s_count; i++) {
        gameopts_sanitise(&s_profiles[i].opts);
    }

    ESP_LOGI(TAG, "%u profile(s) loaded", (unsigned)s_count);
    return err;
}

const profile_info_t *profiles_lookup(const uint8_t *uid, uint8_t uid_size)
{
    for (size_t i = 0; i < s_count; i++) {
        if (uid_equal(&s_profiles[i], uid, uid_size)) {
            return &s_profiles[i];
        }
    }
    return NULL;
}

const char *profiles_name(const uint8_t *uid, uint8_t uid_size)
{
    const profile_info_t *p = profiles_lookup(uid, uid_size);
    return p ? p->name : NULL;
}

esp_err_t profiles_save(const uint8_t *uid, uint8_t uid_size,
                        const char *name, const char *pin)
{
    if (!uid || !name || uid_size == 0 || uid_size > sizeof(s_profiles[0].uid)) {
        return ESP_ERR_INVALID_ARG;
    }

    profile_info_t *slot = NULL;
    for (size_t i = 0; i < s_count; i++) {
        if (uid_equal(&s_profiles[i], uid, uid_size)) {
            slot = &s_profiles[i];               /* update in place */
            break;
        }
    }
    if (!slot) {
        if (s_count >= PROFILE_MAX_COUNT) {
            ESP_LOGW(TAG, "profile store full (%d)", PROFILE_MAX_COUNT);
            return ESP_ERR_NO_MEM;
        }
        slot = &s_profiles[s_count++];
        memset(slot, 0, sizeof(*slot));
        memcpy(slot->uid, uid, uid_size);
        slot->uid_size = uid_size;
        gameopts_defaults(&slot->opts);
        slot->last.place = -1;
    }

    strlcpy(slot->name, name, sizeof(slot->name));

    if (pin && pin[0]) {
        hash_pin(uid, uid_size, pin, slot->pin_hash);
        slot->has_pin = true;
    } else {
        memset(slot->pin_hash, 0, sizeof(slot->pin_hash));
        slot->has_pin = false;
    }

    esp_err_t err = flush();
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "saved \"%s\"%s (%u profiles)", slot->name,
                 slot->has_pin ? " with PIN" : "", (unsigned)s_count);
    }
    return err;
}

int profiles_take(const profile_info_t *from)
{
    profile_info_t *slot = NULL;

    if (from->uid_size == 0 || from->uid_size > sizeof(from->uid)) {
        return -1;
    }
    for (size_t i = 0; i < s_count && !slot; i++) {
        if (uid_equal(&s_profiles[i], from->uid, from->uid_size)) {
            slot = &s_profiles[i];
        }
    }
    if (slot && slot->plays > from->plays) {
        return 0;
    }
    if (slot && slot->plays == from->plays && slot->has_pin == from->has_pin &&
        strcmp(slot->name, from->name) == 0 &&
        memcmp(slot->pin_hash, from->pin_hash, sizeof(slot->pin_hash)) == 0 &&
        memcmp(&slot->opts, &from->opts, sizeof(slot->opts)) == 0) {
        return 0;
    }
    if (!slot) {
        if (s_count < PROFILE_MAX_COUNT) {
            slot = &s_profiles[s_count++];
        } else {
            slot = &s_profiles[0];
            for (size_t i = 1; i < s_count; i++) {
                if (s_profiles[i].plays < slot->plays) {
                    slot = &s_profiles[i];
                }
            }
        }
        memset(slot, 0, sizeof(*slot));
        memcpy(slot->uid, from->uid, sizeof(slot->uid));
        slot->uid_size   = from->uid_size;
        slot->last.place = -1;
    }
    strlcpy(slot->name, from->name, sizeof(slot->name));
    memcpy(slot->pin_hash, from->pin_hash, sizeof(slot->pin_hash));
    slot->has_pin = from->has_pin;
    slot->plays   = from->plays;
    slot->opts    = from->opts;
    gameopts_sanitise(&slot->opts);
    return flush() == ESP_OK ? 1 : -1;
}

const profile_info_t *profiles_at(size_t i)
{
    return i < s_count ? &s_profiles[i] : NULL;
}

bool profiles_check_pin(const uint8_t *uid, uint8_t uid_size, const char *pin)
{
    const profile_info_t *p = profiles_lookup(uid, uid_size);

    if (!p) {
        return false;
    }
    if (!p->has_pin) {
        return true;                             /* card has no PIN set */
    }
    if (!pin) {
        return false;
    }

    uint8_t attempt[16];
    hash_pin(uid, uid_size, pin, attempt);
    return hash_equal(attempt, p->pin_hash);
}

esp_err_t profiles_note_play(const uint8_t *uid, uint8_t uid_size)
{
    for (size_t i = 0; i < s_count; i++) {
        if (uid_equal(&s_profiles[i], uid, uid_size)) {
            s_profiles[i].plays++;
            return flush();
        }
    }
    return ESP_ERR_NOT_FOUND;
}

esp_err_t profiles_save_opts(const uint8_t *uid, uint8_t uid_size,
                             const game_opts_t *opts)
{
    for (size_t i = 0; i < s_count; i++) {
        if (uid_equal(&s_profiles[i], uid, uid_size)) {
            s_profiles[i].opts = *opts;
            gameopts_sanitise(&s_profiles[i].opts);
            return flush();
        }
    }
    return ESP_ERR_NOT_FOUND;
}

esp_err_t profiles_save_last(const uint8_t *uid, uint8_t uid_size,
                             const last_play_t *last)
{
    for (size_t i = 0; i < s_count; i++) {
        if (uid_equal(&s_profiles[i], uid, uid_size)) {
            s_profiles[i].last = *last;
            return flush();
        }
    }
    return ESP_ERR_NOT_FOUND;
}

esp_err_t profiles_forget(const uint8_t *uid, uint8_t uid_size)
{
    for (size_t i = 0; i < s_count; i++) {
        if (uid_equal(&s_profiles[i], uid, uid_size)) {
            s_profiles[i] = s_profiles[s_count - 1];
            s_count--;
            return flush();
        }
    }
    return ESP_ERR_NOT_FOUND;
}

esp_err_t profiles_clear(void)
{
    s_count = 0;
    return flush();
}

size_t profiles_count(void)
{
    return s_count;
}

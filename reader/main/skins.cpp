/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
#include "skins.h"

#include <cstring>

#include "nvs.h"
#include "modes.h"

static_assert(sizeof MODES / sizeof *MODES == SKIN_MODES);
#define CARDS 64                             /* as many as there are profiles */

struct Rec { uint8_t uid[10], size, skin[SKIN_MODES]; };
static Rec s_rec[CARDS];
static int s_n = -1;                         /* not read yet */

const char *skins_mode(int i) { return MODES[i].file; }
int         skins_count(int i) { return MODES[i].count; }

static void read_all(void)
{
    if (s_n >= 0) return;
    s_n = 0;
    nvs_handle_t h;
    size_t       len = sizeof s_rec;
    if (nvs_open("skins", NVS_READONLY, &h) != ESP_OK) return;
    if (nvs_get_blob(h, "panels", s_rec, &len) == ESP_OK && len % sizeof(Rec) == 0) s_n = len / sizeof(Rec);
    nvs_close(h);
}

static int find(const uint8_t *uid, uint8_t size)
{
    read_all();
    for (int i = 0; i < s_n; i++) {
        if (s_rec[i].size == size && memcmp(s_rec[i].uid, uid, size) == 0) return i;
    }
    return -1;
}

bool skins_load(const uint8_t *uid, uint8_t size, uint8_t *skins)
{
    memset(skins, 0, SKIN_MODES);
    const int k = size <= 10 ? find(uid, size) : -1;
    if (k < 0) return false;
    for (int i = 0; i < SKIN_MODES; i++) skins[i] = s_rec[k].skin[i] < skins_count(i) ? s_rec[k].skin[i] : 0;
    return true;
}

bool skins_save(const uint8_t *uid, uint8_t size, const uint8_t *skins)
{
    if (size > 10) return false;
    int k = find(uid, size);
    if (k >= 0 && memcmp(s_rec[k].skin, skins, SKIN_MODES) == 0) return true;
    if (k < 0) {
        if (s_n == CARDS) {                  /* the oldest goes */
            memmove(s_rec, s_rec + 1, sizeof s_rec - sizeof *s_rec);
            s_n--;
        }
        k = s_n++;
        s_rec[k] = {};
        s_rec[k].size = size;
        memcpy(s_rec[k].uid, uid, size);
    }
    memcpy(s_rec[k].skin, skins, SKIN_MODES);

    nvs_handle_t h;
    if (nvs_open("skins", NVS_READWRITE, &h) != ESP_OK) return false;
    const bool ok = nvs_set_blob(h, "panels", s_rec, s_n * sizeof(Rec)) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}

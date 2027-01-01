/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
#include "link.h"
#include "skins.h"

#include "gameopts.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "link";

#define EVENT_PREFIX  "@NFC "
#define CMD_PREFIX    "@CMD "
#undef  LINE_MAX
#define LINE_MAX      720                /* a whole player */

static link_cmd_cb_t s_on_command;
static bool          s_host_seen;

/* ---------------------------------------------------------------------- */
/* Outbound                                                                */
/* ---------------------------------------------------------------------- */

/* One line, flushed immediately — the host is usually waiting on it. */
static void emit(cJSON *obj)
{
    char *text = cJSON_PrintUnformatted(obj);

    if (text) {
        printf(EVENT_PREFIX "%s\n", text);
        fflush(stdout);
        cJSON_free(text);
    }
    cJSON_Delete(obj);
}

/* Options go on the wire as an object keyed by the game's own KProfile key
 * names, so a block here maps one-for-one onto profile.ini and neither side
 * has to agree on an ordering. */
static void add_opts(cJSON *parent, const game_opts_t *opts)
{
    if (!opts) {
        return;
    }
    cJSON *o = cJSON_AddObjectToObject(parent, "opts");
    if (!o) {
        return;
    }
    for (int i = 0; i < OPT_COUNT; i++) {
        cJSON_AddNumberToObject(o, gameopts_key((game_opt_id_t)i), opts->v[i]);
    }
}

/* {"5KeyMix":3,...}, by the game's names for its modes, the first skin being 1. */
static void add_skins(cJSON *parent, const uint8_t *skins)
{
    cJSON *o = skins ? cJSON_AddObjectToObject(parent, "skins") : NULL;
    for (int i = 0; o && i < SKIN_MODES; i++) {
        cJSON_AddNumberToObject(o, skins_mode(i), skins[i] + 1);
    }
}

/* The game leaves out the modes that have their first. */
static bool read_skins(const cJSON *parent, uint8_t *out)
{
    const cJSON *o = cJSON_GetObjectItemCaseSensitive(parent, "skins");
    if (!cJSON_IsObject(o)) {
        return false;
    }
    for (int i = 0; i < SKIN_MODES; i++) {
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, skins_mode(i));
        out[i] = cJSON_IsNumber(v) && v->valueint >= 1 && v->valueint <= skins_count(i) ? (uint8_t)(v->valueint - 1) : 0;
    }
    return true;
}

/* Reads an option object back. Missing keys keep their default rather than
 * failing the whole message: the host may be older than the firmware. */
static bool read_opts(const cJSON *parent, game_opts_t *out)
{
    const cJSON *o = cJSON_GetObjectItemCaseSensitive(parent, "opts");
    if (!cJSON_IsObject(o)) {
        return false;
    }

    gameopts_defaults(out);
    for (int i = 0; i < OPT_COUNT; i++) {
        const cJSON *v =
            cJSON_GetObjectItemCaseSensitive(o, gameopts_key((game_opt_id_t)i));
        if (cJSON_IsNumber(v)) {
            out->v[i] = (uint8_t)v->valueint;
        }
    }
    gameopts_sanitise(out);
    return true;
}

void link_emit_card(const char *uid_hex, bool known)
{
    cJSON *o = cJSON_CreateObject();
    if (!o) {
        return;
    }
    cJSON_AddStringToObject(o, "ev", "card");
    cJSON_AddStringToObject(o, "uid", uid_hex);
    cJSON_AddBoolToObject(o, "known", known);
    emit(o);
}

static void emit_player(const char *ev, const char *uid_hex, const profile_info_t *p, const uint8_t *skins)
{
    char   pin[2 * sizeof p->pin_hash + 1] = "";
    cJSON *o = cJSON_CreateObject();
    if (!o) {
        return;
    }
    for (size_t i = 0; p->has_pin && i < sizeof p->pin_hash; i++) {
        snprintf(pin + 2 * i, 3, "%02x", p->pin_hash[i]);
    }
    cJSON_AddStringToObject(o, "ev", ev);
    cJSON_AddStringToObject(o, "uid", uid_hex);
    cJSON_AddStringToObject(o, "name", p->name);
    cJSON_AddStringToObject(o, "pin", pin);
    cJSON_AddNumberToObject(o, "plays", p->plays);
    add_opts(o, &p->opts);
    add_skins(o, skins);
    emit(o);
}

void link_emit_signin(const char *uid_hex, const profile_info_t *p, const uint8_t *skins)
{
    emit_player("signin", uid_hex, p, skins);
}

void link_emit_player(const char *uid_hex, const profile_info_t *p, const uint8_t *skins)
{
    emit_player("player", uid_hex, p, skins);
}

/* Hex into `out`: how many bytes, 0 for anything else or more than `most`. */
static uint8_t read_hex(const cJSON *v, uint8_t *out, size_t most)
{
    const char *s = cJSON_IsString(v) ? v->valuestring : "";
    size_t      n = strlen(s);

    if (n % 2 || n / 2 > most || strspn(s, "0123456789abcdefABCDEF") != n) {
        return 0;
    }
    for (size_t i = 0; i < n / 2; i++) {
        const char two[3] = { s[2 * i], s[2 * i + 1], 0 };
        out[i] = (uint8_t)strtol(two, NULL, 16);
    }
    return (uint8_t)(n / 2);
}

/* A `player`. False when its uid is not one, or its PIN is there and is not a hash:
 * a profile must not come out with none. */
static bool read_player(const cJSON *root, const game_opts_t *opts, profile_info_t *p, bool *known)
{
    const cJSON *name  = cJSON_GetObjectItemCaseSensitive(root, "name");
    const cJSON *pin   = cJSON_GetObjectItemCaseSensitive(root, "pin");
    const cJSON *plays = cJSON_GetObjectItemCaseSensitive(root, "plays");

    memset(p, 0, sizeof *p);
    p->uid_size = read_hex(cJSON_GetObjectItemCaseSensitive(root, "uid"), p->uid, sizeof p->uid);
    if (p->uid_size == 0) {
        return false;
    }
    *known = cJSON_IsString(name) && cJSON_IsNumber(plays) && opts;
    if (!*known) {
        return true;
    }
    if (!cJSON_IsString(pin)) {
        return false;
    }
    if (pin->valuestring[0]) {
        if (read_hex(pin, p->pin_hash, sizeof p->pin_hash) != sizeof p->pin_hash) {
            return false;
        }
        p->has_pin = true;
    }
    snprintf(p->name, sizeof p->name, "%s", name->valuestring);
    p->plays = plays->valuedouble > 0 ? (uint32_t)plays->valuedouble : 0;
    p->opts  = *opts;
    return true;
}

void link_emit_signout(const char *uid_hex, const game_opts_t *opts)
{
    cJSON *o = cJSON_CreateObject();
    if (!o) {
        return;
    }
    cJSON_AddStringToObject(o, "ev", "signout");
    cJSON_AddStringToObject(o, "uid", uid_hex);
    add_opts(o, opts);
    emit(o);
}

void link_emit_options(const char *uid_hex, const game_opts_t *opts, const uint8_t *skins)
{
    cJSON *o = cJSON_CreateObject();
    if (!o) {
        return;
    }
    cJSON_AddStringToObject(o, "ev", "options");
    cJSON_AddStringToObject(o, "uid", uid_hex);
    add_opts(o, opts);
    add_skins(o, skins);
    emit(o);
}

void link_emit_denied(const char *uid_hex, const char *reason)
{
    cJSON *o = cJSON_CreateObject();
    if (!o) {
        return;
    }
    cJSON_AddStringToObject(o, "ev", "denied");
    cJSON_AddStringToObject(o, "uid", uid_hex);
    cJSON_AddStringToObject(o, "reason", reason);
    emit(o);
}

static void emit_number(const char *ev, const char *key, int v)
{
    cJSON *o = cJSON_CreateObject();
    if (!o) {
        return;
    }
    cJSON_AddStringToObject(o, "ev", ev);
    cJSON_AddNumberToObject(o, key, v);
    emit(o);
}

/* `fw`: this program's own version (../CMakeLists.txt). */
void link_emit_hello(int side)
{
    cJSON *o = cJSON_CreateObject();
    if (!o) {
        return;
    }
    cJSON_AddStringToObject(o, "ev", "hello");
    cJSON_AddNumberToObject(o, "side", side);
    cJSON_AddNumberToObject(o, "fw", atoi(esp_app_get_description()->version));
    emit(o);
}
/* The search page (ui.h, SEARCH_*): a range's two ends, a step, or a key. */
void link_emit_search(int what, int a, int b)
{
    cJSON *o = cJSON_CreateObject();
    if (!o) {
        return;
    }
    cJSON_AddStringToObject(o, "ev", "search");
    if (what < 2) {
        cJSON_AddNumberToObject(o, "at", what);
        cJSON_AddNumberToObject(o, "lo", a);
        cJSON_AddNumberToObject(o, "hi", b);
    } else if (what < 5) {
        cJSON_AddNumberToObject(o, "at", what);
        cJSON_AddNumberToObject(o, "step", a);
    } else if (what < 7) {
        cJSON_AddNumberToObject(o, what == 5 ? "show" : "clear", 1);
    }
    emit(o);
}
void link_emit_link(const char *uid_hex, const char *card_hex)
{
    cJSON *o = cJSON_CreateObject();
    if (!o) {
        return;
    }
    cJSON_AddStringToObject(o, "ev", "link");
    cJSON_AddStringToObject(o, "uid", uid_hex);
    if (card_hex) {
        cJSON_AddStringToObject(o, "card", card_hex);
    } else {
        cJSON_AddNumberToObject(o, "drop", 1);
    }
    emit(o);
}
void link_emit_rivals(const char *uid_hex, int at)
{
    cJSON *o = cJSON_CreateObject();
    if (!o) {
        return;
    }
    cJSON_AddStringToObject(o, "ev", "rivals");
    cJSON_AddStringToObject(o, "uid", uid_hex);
    cJSON_AddNumberToObject(o, "at", at);
    emit(o);
}
void link_emit_rival(const char *uid_hex, const char *who, bool on)
{
    cJSON *o = cJSON_CreateObject();
    if (!o) {
        return;
    }
    cJSON_AddStringToObject(o, "ev", "rival");
    cJSON_AddStringToObject(o, "uid", uid_hex);
    cJSON_AddStringToObject(o, "who", who);
    cJSON_AddNumberToObject(o, "on", on);
    emit(o);
}
void link_emit_code(const char *digits)
{
    cJSON *o = cJSON_CreateObject();
    if (!o) {
        return;
    }
    cJSON_AddStringToObject(o, "ev", "code");
    cJSON_AddStringToObject(o, "code", digits);
    emit(o);
}
void link_emit_totp(const char *uid_hex, const char *digits)
{
    cJSON *o = cJSON_CreateObject();
    if (!o) {
        return;
    }
    cJSON_AddStringToObject(o, "ev", "totp");
    cJSON_AddStringToObject(o, "uid", uid_hex);
    if (digits) {
        cJSON_AddStringToObject(o, "code", digits);
    } else {
        cJSON_AddNumberToObject(o, "new", 1);
    }
    emit(o);
}
void link_emit_rank(int at) { emit_number("rank", "at", at); }

static const char *const RANK_KEYS[7] = { "pts", "tier", "pct", "next", "plus", "rows", "hot" };
static const char *const ROW_KEYS[7]  = { "at", "hot", "t", "lv", "ach", "pts", "-" };

static const char *const FIND_KEYS[6]  = { "n", "any", "at", "lo", "hi", "max" };

/* The lane cover, then the lift, then the combo and the judgement. */
static const char *const COVER_KEYS[8] = { "on", "skin", "at", "lon", "lskin", "lat", "combo", "judge" };

void link_emit_cover(const int *eight)
{
    cJSON *o = cJSON_CreateObject();
    if (!o) {
        return;
    }
    cJSON_AddStringToObject(o, "ev", "cover");
    for (int i = 0; i < 8; i++) {
        cJSON_AddNumberToObject(o, COVER_KEYS[i], eight[i]);
    }
    emit(o);
}

bool link_host_present(void)
{
    return s_host_seen;
}

/* ---------------------------------------------------------------------- */
/* Inbound                                                                 */
/* ---------------------------------------------------------------------- */

static link_cmd_t parse_cmd(const char *name)
{
    if (strcmp(name, "message")  == 0) return LINK_CMD_MESSAGE;
    if (strcmp(name, "status")   == 0) return LINK_CMD_STATUS;
    if (strcmp(name, "signout")  == 0) return LINK_CMD_SIGNOUT;
    if (strcmp(name, "accepted") == 0) return LINK_CMD_ACCEPTED;
    if (strcmp(name, "rejected") == 0) return LINK_CMD_REJECTED;
    if (strcmp(name, "options")  == 0) return LINK_CMD_OPTIONS;
    if (strcmp(name, "result")   == 0) return LINK_CMD_RESULT;
    if (strcmp(name, "skins")    == 0) return LINK_CMD_SKINS;
    if (strcmp(name, "hello")    == 0) return LINK_CMD_HELLO;
    if (strcmp(name, "speed")    == 0) return LINK_CMD_SPEED;
    if (strcmp(name, "cover")    == 0) return LINK_CMD_COVER;
    if (strcmp(name, "green")    == 0) return LINK_CMD_GREEN;
    if (strcmp(name, "side")     == 0) return LINK_CMD_SIDE;
    if (strcmp(name, "rank")     == 0) return LINK_CMD_RANK;
    if (strcmp(name, "rankrow")  == 0) return LINK_CMD_RANKROW;
    if (strcmp(name, "search")   == 0) return LINK_CMD_SEARCH;
    if (strcmp(name, "searchrow") == 0) return LINK_CMD_SEARCHROW;
    if (strcmp(name, "player")   == 0) return LINK_CMD_PLAYER;
    if (strcmp(name, "players")  == 0) return LINK_CMD_PLAYERS;
    if (strcmp(name, "link")     == 0) return LINK_CMD_LINK;
    if (strcmp(name, "rivals")   == 0) return LINK_CMD_RIVALS;
    if (strcmp(name, "rivalrow") == 0) return LINK_CMD_RIVALROW;
    if (strcmp(name, "totp")     == 0) return LINK_CMD_TOTP;
    if (strcmp(name, "family")   == 0) return LINK_CMD_FAMILY;
    return LINK_CMD_UNKNOWN;
}

static void handle_line(char *line)
{
    if (strncmp(line, CMD_PREFIX, strlen(CMD_PREFIX)) != 0) {
        return;                                   /* not for us */
    }
    char *json = line + strlen(CMD_PREFIX);

    cJSON *root = cJSON_Parse(json);
    if (!root) {
        ESP_LOGW(TAG, "unparseable command: %s", json);
        return;
    }

    const cJSON *cmd = cJSON_GetObjectItemCaseSensitive(root, "cmd");
    if (cJSON_IsString(cmd) && cmd->valuestring) {
        const cJSON *text  = cJSON_GetObjectItemCaseSensitive(root, "text");
        const cJSON *label = cJSON_GetObjectItemCaseSensitive(root, "label");
        const cJSON *song  = cJSON_GetObjectItemCaseSensitive(root, "song");
        const cJSON *mode  = cJSON_GetObjectItemCaseSensitive(root, "mode");
        const cJSON *pct   = cJSON_GetObjectItemCaseSensitive(root, "pct");
        const cJSON *side  = cJSON_GetObjectItemCaseSensitive(root, "side");
        const cJSON *n     = cJSON_GetObjectItemCaseSensitive(root, "n");
        const cJSON *score = cJSON_GetObjectItemCaseSensitive(root, "score");
        const cJSON *grade = cJSON_GetObjectItemCaseSensitive(root, "grade");
        const cJSON *place = cJSON_GetObjectItemCaseSensitive(root, "place");

        game_opts_t opts;
        uint8_t     skins[SKIN_MODES];
        link_payload_t p = {
            .text  = cJSON_IsString(text) ? text->valuestring : NULL,
            .label = cJSON_IsString(label) ? label->valuestring : NULL,
            .opts  = read_opts(root, &opts) ? &opts : NULL,
            .skins = read_skins(root, skins) ? skins : NULL,
            .song  = cJSON_IsString(song) ? song->valuestring : NULL,
            .mode  = cJSON_IsString(mode) ? mode->valuestring : NULL,
            .pct   = cJSON_IsNumber(pct) ? pct->valueint : 0,
            .side  = cJSON_IsNumber(side) && (side->valueint == 1 || side->valueint == 2) ? side->valueint : 0,
            .n     = cJSON_IsNumber(n) ? n->valueint : 0,
            .score = cJSON_IsNumber(score) ? score->valueint : 0,
            .grade = cJSON_IsNumber(grade) ? grade->valueint : 0,
            /* No place field means the play did not place, which is the
             * same thing the game's own >= 5 test means. */
            .place = cJSON_IsNumber(place) ? place->valueint : -1,
        };

        for (int i = 0; i < 8; i++) {
            const cJSON *v = cJSON_GetObjectItemCaseSensitive(root, COVER_KEYS[i]);
            p.cover[i] = cJSON_IsNumber(v) ? v->valueint : 0;
        }

        const link_cmd_t what = parse_cmd(cmd->valuestring);
        p.who  = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(root, "who"));
        p.name = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(root, "name"));
        for (int i = 0; i < 4; i++) {
            static const char *const RIVAL_KEYS[4] = { "mine", "n", "at", "is" };
            const cJSON *v = cJSON_GetObjectItemCaseSensitive(root, RIVAL_KEYS[i]);
            p.rival[i] = cJSON_IsNumber(v) ? v->valueint : 0;
        }
        p.on   = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(root, "on"));
        p.uri  = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(root, "uri"));
        p.done = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(root, "done"));
        p.enter_size = read_hex(cJSON_GetObjectItemCaseSensitive(root, "enter"), p.enter, sizeof p.enter);
        {
            const cJSON *v = cJSON_GetObjectItemCaseSensitive(root, "code");
            p.code = cJSON_IsNumber(v) ? v->valueint : 0;
        }
        for (int i = 0; i < 7; i++) {
            const cJSON *v = cJSON_GetObjectItemCaseSensitive(root, (what == LINK_CMD_RANKROW ? ROW_KEYS : RANK_KEYS)[i]);
            p.rank[i] = cJSON_IsNumber(v) ? v->valueint : 0;
        }

        for (int i = 0; i < 6; i++) {
            const cJSON *v = cJSON_GetObjectItemCaseSensitive(root, FIND_KEYS[i]);
            p.search[i] = cJSON_IsNumber(v) ? v->valueint : 0;
        }

        profile_info_t player;
        if (what == LINK_CMD_PLAYER && read_player(root, p.opts, &player, &p.known)) {
            p.player    = &player;
            p.card_size = read_hex(cJSON_GetObjectItemCaseSensitive(root, "card"), p.card, sizeof p.card);
        }

        s_host_seen = true;
        if (s_on_command) {
            s_on_command(what, &p);
        }
    }
    cJSON_Delete(root);
}

static void link_task(void *)
{
    static char line[LINE_MAX];
    size_t      len = 0;

    while (1) {
        uint8_t ch;
        int     n = usb_serial_jtag_read_bytes(&ch, 1, pdMS_TO_TICKS(100));

        if (n <= 0) {
            continue;
        }
        if (ch == '\n' || ch == '\r') {
            if (len > 0) {
                line[len] = '\0';
                handle_line(line);
                len = 0;
            }
            continue;
        }
        if (len < sizeof(line) - 1) {
            line[len++] = (char)ch;
        } else {
            len = 0;                              /* overlong: drop it */
        }
    }
}

esp_err_t link_init(link_cmd_cb_t on_command)
{
    s_on_command = on_command;

    usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    cfg.rx_buffer_size = 2048;                    /* four songs of the rank at once */
    cfg.tx_buffer_size = 512;

    esp_err_t err = usb_serial_jtag_driver_install(&cfg);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;                               /* INVALID_STATE = already up */
    }

    if (xTaskCreate(link_task, "link", 6144, NULL, 4, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "host link ready (%sevents, %scommands)", EVENT_PREFIX, CMD_PREFIX);
    return ESP_OK;
}

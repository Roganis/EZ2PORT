/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
/*
 * The NFC card reader at 60 pictures a second, on the LCDWIKI ES3C28P board
 * (ESP32-S3, 2.8" ILI9341V panel, FT6336G touch).
 *
 * PN532 V3, DIP switches set to SPI, on the four pins the board leaves free:
 *     SCK -> IO14    MOSI -> IO21    MISO -> IO2    SS -> IO3
 *     3.3V -> 3V3    GND -> GND      IRQ and RSTO -> not connected
 *
 * Core 0 does nothing but the screen (show.cpp). Core 1 has the touch panel,
 * the PN532, the link to the game's PC, and the worker: the one task that
 * decides, and the only one that touches the profiles and the state below.
 */
#include <atomic>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>

#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "gameopts.h"
#include "led.h"
#include "link.h"
#include "nfc.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "profiles.h"
#include "show.h"
#include "skins.h"
#include "touch.h"
#include "ui.h"

#define NFC_PIN_SCK   GPIO_NUM_14
#define NFC_PIN_MOSI  GPIO_NUM_21
#define NFC_PIN_MISO  GPIO_NUM_2
#define NFC_PIN_SS    GPIO_NUM_3
#define LED_GPIO      GPIO_NUM_42

#define POLL_MS            100
#define FLASH_MS           250
#define SAME_CARD_HOLDOFF  2000000           /* us */
#define PIN_MAX_TRIES      3
#define PASSING_TRIES      5                 /* polls of a phone before it is told to use the app */
#define ASK_MS             3000              /* how long the game may take to say whose card it is */

static const char *TAG = "nfc";

/* Set from the moment a card is read until it is refused or its player leaves:
 * no second card can take the screen from whoever is on it. */
static std::atomic<bool> g_hold = false;

/* The worker's. */
static nfc_uid_t   g_pending, g_session;
static int         g_tries;
static std::string g_in;                     /* the signed-in card, "" when nobody is */
static game_opts_t g_opts;
static uint8_t     g_skins[SKIN_MODES];       /* the panel of each mode */
static uint8_t     g_side = 1;                /* whose reader this is, 1 or 2 */
static bool        g_asked;                   /* the game was asked whose g_pending is, and no page is up yet */
static bool        g_skins_known;             /* chosen once, here or in the game */

/* ---- the worker ------------------------------------------------------------- */

static QueueHandle_t s_jobs;

static void work(std::function<void()> f)
{
    auto *p = new std::function<void()>(std::move(f));
    xQueueSend(s_jobs, &p, portMAX_DELAY);
}

static void worker(void *)
{
    std::function<void()> *p;
    while (true) {
        xQueueReceive(s_jobs, &p, portMAX_DELAY);
        (*p)();
        delete p;
    }
}

/* Lights the LED; a timer puts it out. */
static void flash(uint8_t r, uint8_t g, uint8_t b)
{
    static esp_timer_handle_t off = [] {
        esp_timer_handle_t      t    = nullptr;
        esp_timer_create_args_t args = {};
        args.callback = [](void *) { led_off(); };
        args.name     = "led";
        ESP_ERROR_CHECK(esp_timer_create(&args, &t));
        return t;
    }();
    esp_timer_stop(off);
    led_set(r, g, b);
    esp_timer_start_once(off, FLASH_MS * 1000);
}

static std::string uid_text(const nfc_uid_t &u, const char *between)
{
    std::string s;
    char        b[4];
    for (int i = 0; i < u.size && i < 10; i++) {
        snprintf(b, sizeof b, "%02X", u.uid_byte[i]);
        s += (i ? between : "") + std::string(b);
    }
    return s;
}

static bool g_linking;                       /* the next card is one more for who is in */
static enum { NOTHING, A_LINK, A_CODE } g_awaited;        /* what the game is asked about */

static void cards_say(int added, std::string s, bool waiting)
{
    show_post([added, s = std::move(s), waiting] { ui_cards(added, s.c_str(), waiting); });
}

static void status(std::string s, bool live)
{
    show_post([s = std::move(s), live] { ui_status(s.c_str(), live); });
}

/* The options as the screen has them: the game's fourteen, and after the second
 * the lane cover, which has a page of its own. */
#define ROW_COVER  2
#define ROWS       (OPT_COUNT + 1)
static int row_option(int row) { return row < ROW_COVER ? row : row - 1; }

static void show_options(void)
{
    struct Rows { UiOption o[ROWS]; } r;
    for (int i = 0; i < ROWS; i++) {
        if (i == ROW_COVER) {
            r.o[i] = { "COVER, COMBO", "OFF", true, true, true };     /* the page knows whether it is on */
            continue;
        }
        auto id   = (game_opt_id_t)row_option(i);
        int  slot = gameopts_code_slot(id, g_opts.v[id]);
        r.o[i] = { gameopts_label(id), gameopts_value_label(id, g_opts.v[id]), slot <= 0, slot >= gameopts_slot_count(id) - 1, false };
    }
    show_post([r] { ui_options(r.o, ROWS); });
}

static std::string describe(const last_play_t &l)
{
    if (!l.valid) return "";
    std::string s = l.song[0] ? l.song : "?";
    s += "  " + std::to_string(l.score);
    if (l.place >= 0) s += "  #" + std::to_string(l.place + 1);
    return s;
}

static void signed_in(void)
{
    const profile_info_t *p = profiles_lookup(g_pending.uid_byte, g_pending.size);
    if (!p) return;
    const std::string name = p->name, last = describe(p->last);
    const uint32_t    plays = p->plays;
    g_in      = uid_text(g_pending, "");
    g_session = g_pending;
    ESP_LOGI(TAG, "signin %s / %s", g_in.c_str(), name.c_str());
    show_options();
    show_post([=] { ui_status("signed in", true); ui_session(name.c_str(), (int)plays, last.c_str()); });
    /* The options go with it: the game has all it needs in one message. */
    link_emit_signin(g_in.c_str(), p, g_skins_known ? g_skins : nullptr);
    flash(0, 64, 24);
}

static void signed_out(void)
{
    if (g_in.empty()) return;
    link_emit_signout(g_in.c_str(), &g_opts);
    g_in.clear();
    g_linking = false;
    g_awaited = NOTHING;
    show_post([] { ui_signed_out(); });
    g_hold = false;
}

static void card_page(void);
static void code_page(int what, const std::string &digits);
#define NO_CARD 0xE3                         /* how the number of somebody with no card begins: no card's does */

static void create(const std::string &name, const std::string &pin)
{
    if (profiles_lookup(g_pending.uid_byte, g_pending.size)) {      /* it came just now */
        card_page();
        return;
    }
    const esp_err_t e = profiles_save(g_pending.uid_byte, g_pending.size, name.c_str(), pin.c_str());
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "profiles_save: %s", esp_err_to_name(e));
        show_post([e] { ui_pin_bad(e == ESP_ERR_NO_MEM ? "store full" : "save failed"); });
        return;
    }
    ESP_LOGI(TAG, "registered \"%s\"", name.c_str());
    gameopts_defaults(&g_opts);
    g_skins_known = skins_load(g_pending.uid_byte, g_pending.size, g_skins);
    const bool no_card = g_pending.size == 8 && g_pending.uid_byte[0] == NO_CARD;
    signed_in();
    if (no_card) code_page(CODE_SETUP, "");       /* it is the code that they come back by */
}

/* Who it is, is settled. */
static void come_in(void)
{
    profiles_note_play(g_pending.uid_byte, g_pending.size);
    const profile_info_t *p = profiles_lookup(g_pending.uid_byte, g_pending.size);
    if (p) g_opts = p->opts; else gameopts_defaults(&g_opts);
    g_skins_known = skins_load(g_pending.uid_byte, g_pending.size, g_skins);
    signed_in();
}

static void check_pin(const std::string &pin)
{
    if (!profiles_check_pin(g_pending.uid_byte, g_pending.size, pin.c_str())) {
        if (++g_tries >= PIN_MAX_TRIES) {
            ESP_LOGW(TAG, "PIN rejected %d times, giving up", g_tries);
            link_emit_denied(uid_text(g_pending, "").c_str(), "pin");
            show_post([] { ui_pin_locked(); });
            flash(64, 0, 0);
            g_hold = false;
            return;
        }
        const int left = PIN_MAX_TRIES - g_tries;
        show_post([left] {
            char b[32];
            snprintf(b, sizeof b, "wrong PIN \xe2\x80\x94 %d left", left);
            ui_pin_bad(b);
        });
        return;
    }
    come_in();
}

/* Leaving the options is what saves them: one write for the lot. */
static void options_done(void)
{
    if (g_session.size == 0) return;
    const esp_err_t e = profiles_save_opts(g_session.uid_byte, g_session.size, &g_opts);
    if (g_skins_known && !skins_save(g_session.uid_byte, g_session.size, g_skins)) ESP_LOGW(TAG, "the panel skins were not saved");
    if (e != ESP_OK) ESP_LOGW(TAG, "profiles_save_opts: %s", esp_err_to_name(e));
    link_emit_options(g_in.c_str(), &g_opts, g_skins_known ? g_skins : nullptr);
}

/* Kept apart from the profiles. */
static void load_side(void)
{
    nvs_handle_t h;
    if (nvs_open("reader", NVS_READONLY, &h) != ESP_OK) return;
    if (nvs_get_u8(h, "side", &g_side) != ESP_OK || g_side != 2) g_side = 1;
    nvs_close(h);
}

static void set_side(int side)
{
    const uint8_t was = g_side;
    g_side = side == 2 ? 2 : 1;
    link_emit_hello(g_side);
    if (g_side == was) return;
    nvs_handle_t h;
    if (nvs_open("reader", NVS_READWRITE, &h) != ESP_OK) return;
    if (nvs_set_u8(h, "side", g_side) != ESP_OK || nvs_commit(h) != ESP_OK) ESP_LOGW(TAG, "the side was not saved");
    nvs_close(h);
}

/* The game answers at once, or is not there. */
static void await(decltype(g_awaited) what)
{
    static esp_timer_handle_t late = [] {
        esp_timer_handle_t      t    = nullptr;
        esp_timer_create_args_t args = {};
        args.callback = [](void *) { work([] {
            if (g_awaited == A_LINK) cards_say(-1, "THE GAME DID NOT ANSWER", false);
            if (g_awaited == A_CODE) show_post([] { ui_code_say("THE GAME DID NOT ANSWER"); });
            g_awaited = NOTHING;
        }); };
        args.name     = "awaited";
        ESP_ERROR_CHECK(esp_timer_create(&args, &t));
        return t;
    }();
    g_awaited = what;
    esp_timer_stop(late);
    esp_timer_start_once(late, ASK_MS * 1000);
}

/* ---- the phone code: the game has it, here is where it is typed ------------------- */

static void code_page(int what, const std::string &digits)
{
    if (what == CODE_LOGIN) {
        if (!g_in.empty()) return;
        await(A_CODE);
        link_emit_code(digits.c_str());
    } else if (what == CODE_NEW) {
        if (!g_in.empty()) return;
        g_pending      = {};
        g_pending.size = 8;
        g_pending.tech = PN532_PHONE;
        esp_fill_random(g_pending.uid_byte, 8);
        g_pending.uid_byte[0] = NO_CARD;
        g_tries = 0;
        g_asked = false;
        g_hold  = true;
    } else if (!g_in.empty()) {
        await(A_CODE);
        link_emit_totp(g_in.c_str(), what == CODE_FIRST ? digits.c_str() : nullptr);
    }
}

/* The code was right; who it is came just before. */
static void code_enter(const nfc_uid_t &who)
{
    if (g_awaited != A_CODE || !g_in.empty()) return;
    g_awaited = NOTHING;
    if (!profiles_lookup(who.uid_byte, who.size)) {
        show_post([] { ui_code_say("NO ROOM ON THIS READER"); });
        return;
    }
    g_pending = who;
    g_hold    = true;
    g_asked   = false;
    come_in();
}

/* ---- more cards for the one who is in: the game has them ------------------------ */

static void cards_page(int what)
{
    if (g_in.empty()) return;
    g_linking = what == CARDS_ADD;
    g_hold    = !g_linking;
    if (what == CARDS_DROP) link_emit_link(g_in.c_str(), nullptr);
}

static void link_card(const nfc_uid_t &uid)
{
    if (uid.size == g_session.size && memcmp(uid.uid_byte, g_session.uid_byte, uid.size) == 0) {
        cards_say(-1, "NOT THIS ONE, THE OTHER", true);      /* it was left lying there */
        g_hold = false;
        return;
    }
    g_linking = false;
    await(A_LINK);
    cards_say(-1, "ONE MOMENT", false);
    link_emit_link(g_in.c_str(), uid_text(uid, "").c_str());
    flash(0, 24, 48);
}

static const UiHost HOST = {
    .decline      = [] { g_hold = false; },
    .create       = [](const char *n, const char *p) { work([n = std::string(n), p = std::string(p)] { create(n, p); }); },
    .pin          = [](const char *p) { work([p = std::string(p)] { check_pin(p); }); },
    .cancel       = [] { g_hold = false; },
    .step         = [](int row, int d) { work([=] {
        if (row < 0 || row >= ROWS || row == ROW_COVER) return;
        gameopts_step(&g_opts, (game_opt_id_t)row_option(row), d);
        show_options();
    }); },
    .options_done = [] { work(options_done); },
    .sign_out     = [] { work(signed_out); },
    .side         = [](int side) { work([side] { set_side(side); }); },
    .rank         = [](int at) { work([at] { link_emit_rank(at); }); },
    .cover        = [](const UiCover *c, int combo, int judge) { work([a = c[0], b = c[1], combo, judge] { const int all[] = { a.on, a.skin, a.at, b.on, b.skin, b.at, combo, judge }; link_emit_cover(all); }); },
    .search       = [](int what, int a, int b) { work([=] { link_emit_search(what, a, b); }); },
    .cards        = [](int what) { work([what] { cards_page(what); }); },
    .code         = [](int what, const char *d) { work([what, d = std::string(d)] { code_page(what, d); }); },
    .rivals       = [](int at) { work([at] { if (!g_in.empty()) link_emit_rivals(g_in.c_str(), at); }); },
    .rival        = [](const char *who, bool on) { work([who = std::string(who), on] { if (!g_in.empty()) link_emit_rival(g_in.c_str(), who.c_str(), on); }); },
};

/* ---- the players, shared with the other reader ---------------------------------- */

static bool is(const nfc_uid_t &u, const profile_info_t &p)
{
    return u.size == p.uid_size && memcmp(u.uid_byte, p.uid, p.uid_size) == 0;
}

/* The page for the card that was read: its PIN, or a new profile. */
static void card_page(void)
{
    const profile_info_t *known = profiles_lookup(g_pending.uid_byte, g_pending.size);

    g_asked = false;
    show_post([text = uid_text(g_pending, ":"), kind = std::string(nfc_kind_str(&g_pending)), name = std::string(known ? known->name : "")] {
        ui_card(text.c_str(), kind.c_str(), name.c_str());
    });
    if (known) flash(0, 24, 48); else flash(48, 32, 0);
}

/* What the game knows of a card. It comes for each one read here, and may come late:
 * the page to make a profile on is then left for the PIN's. */
static void player(profile_info_t p, bool known, const uint8_t *skins, bool with_skins, const nfc_uid_t &via)
{
    /* `via`: a card that this player added to their own. From here on it is as if that one had been tapped. */
    const bool added   = via.size && g_hold && g_in.empty() && via.size == g_pending.size && memcmp(via.uid_byte, g_pending.uid_byte, via.size) == 0;
    const bool waiting = g_hold && g_in.empty() && is(g_pending, p);
    if (!known) {
        if (waiting && g_asked) card_page();
        return;
    }
    const int done = profiles_take(&p);
    if (with_skins && done >= 0) skins_save(p.uid, p.uid_size, skins);
    if (done < 0) ESP_LOGW(TAG, "a player was not kept");
    if (!g_in.empty() && is(g_session, p)) {
        /* signed in before it came: what they had on the other reader */
        const profile_info_t *now = profiles_lookup(p.uid, p.uid_size);
        if (done > 0 && now) {
            g_opts        = now->opts;
            g_skins_known = skins_load(p.uid, p.uid_size, g_skins);
            show_options();
        }
    } else if (added && profiles_lookup(p.uid, p.uid_size)) {
        g_pending.size = p.uid_size;
        memcpy(g_pending.uid_byte, p.uid, sizeof g_pending.uid_byte);
        card_page();
    } else if (waiting && g_asked) {
        card_page();
    } else if (waiting && done > 0) {
        show_post([name = std::string(p.name)] { ui_known(name.c_str()); });
    }
}

/* All there are, one a tick or so: the game's end of the line is a pipe. */
static void players(void)
{
    const profile_info_t *p;
    for (size_t i = 0; (p = profiles_at(i)) != nullptr; i++) {
        nfc_uid_t u = {};
        uint8_t   skins[SKIN_MODES];
        u.size = p->uid_size;
        memcpy(u.uid_byte, p->uid, p->uid_size);
        const bool with = skins_load(p->uid, p->uid_size, skins);
        link_emit_player(uid_text(u, "").c_str(), p, with ? skins : nullptr);
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

/* ---- the game's PC ------------------------------------------------------------ */

static void on_command(link_cmd_t cmd, const link_payload_t *in)
{
    const std::string text = in && in->text ? in->text : "";

    switch (cmd) {
    case LINK_CMD_SIGNOUT: work(signed_out); break;
    case LINK_CMD_MESSAGE:
    case LINK_CMD_STATUS: status(text, true); break;
    case LINK_CMD_ACCEPTED: status(text.empty() ? "profile loaded" : text, true); break;
    case LINK_CMD_REJECTED: status(text.empty() ? "host rejected profile" : text, true); break;

    /* The options as the game leaves them, back onto the card. */
    case LINK_CMD_OPTIONS:
        if (in && in->opts) {
            work([o = *in->opts] {
                if (g_session.size == 0) return;
                g_opts = o;
                profiles_save_opts(g_session.uid_byte, g_session.size, &g_opts);
                show_options();
            });
        }
        break;

    case LINK_CMD_SKINS:
        if (in && in->skins) {
            struct Skins { uint8_t v[SKIN_MODES]; } k;
            memcpy(k.v, in->skins, sizeof k.v);
            work([k] {
                if (g_session.size == 0) return;
                memcpy(g_skins, k.v, sizeof g_skins);
                g_skins_known = true;
                skins_save(g_session.uid_byte, g_session.size, g_skins);
                show_options();
            });
        }
        break;

    /* A play is over. The scores are the game's; the card keeps the last one. */
    case LINK_CMD_RESULT:
        if (in) {
            last_play_t l = {};
            l.score = in->score;
            l.grade = (uint8_t)in->grade;
            l.place = (int8_t)in->place;
            l.valid = 1;
            snprintf(l.song, sizeof l.song, "%s", in->song ? in->song : "");
            work([l] {
                if (g_session.size == 0) return;
                profiles_save_last(g_session.uid_byte, g_session.size, &l);
                show_post([s = describe(l)] { ui_last(s.c_str()); });
            });
        }
        break;

    case LINK_CMD_HELLO:
        show_post([] { ui_song(false, nullptr); });
        work([] { link_emit_hello(g_side); });
        break;

    case LINK_CMD_SPEED:
        if (in && in->song) ESP_LOGI(TAG, "song %s, speed %d", in->song, (int)in->pct);
        if (in) show_post([on = in->pct > 0, song = std::string(in->song ? in->song : "")] { ui_song(on, song.empty() ? nullptr : song.c_str()); });
        break;

    case LINK_CMD_COVER:
        if (in) {
            const int32_t *c = in->cover;
            show_post([a = UiCover{ (int)c[0], (int)c[1], (int)c[2] }, b = UiCover{ (int)c[3], (int)c[4], (int)c[5] }, combo = (int)c[6], judge = (int)c[7]] { const UiCover two[] = { a, b }; ui_cover(two, combo, judge); });
        }
        break;
    case LINK_CMD_RANK:
        if (in) {
            const int32_t *v = in->rank;
            UiRank r = { "", (int)v[0], (int)v[1], (int)v[2], (int)v[3], (int)v[4], (int)v[5], (int)v[6] };
            snprintf(r.mode, sizeof r.mode, "%s", in->mode ? in->mode : "");
            show_post([r] { ui_rank(r); });
        }
        break;
    case LINK_CMD_RANKROW:
        if (in) {
            const int32_t *v = in->rank;
            UiRankRow r = { "", (int)v[1], (int)v[2], (int)v[3], (int)v[4], (int)v[5] };
            snprintf(r.song, sizeof r.song, "%s", in->song ? in->song : "");
            show_post([at = (int)v[0], r] { ui_rank_row(at, r); });
        }
        break;
    case LINK_CMD_SEARCH:
        if (in) show_post([n = (int)in->search[0], any = in->search[1] != 0] { ui_search(n, any); });
        break;
    case LINK_CMD_SEARCHROW:
        if (in) {
            const int32_t *v = in->search;
            UiSearchRow r = { "", "", (int)v[3], (int)v[4], (int)v[5] };
            snprintf(r.label, sizeof r.label, "%s", in->label ? in->label : "");
            snprintf(r.text, sizeof r.text, "%s", in->text ? in->text : "");
            show_post([at = (int)v[2], r] { ui_search_row(at, r); });
        }
        break;
    case LINK_CMD_LINK:
        if (in) work([n = (int)in->n, text] { if (g_awaited == A_LINK) g_awaited = NOTHING; cards_say(n, text, false); });
        if (in) show_post([code = (int)in->code] { ui_code_has(code); });
        break;
    case LINK_CMD_RIVALS:
        if (in) show_post([mine = (int)in->rival[0], all = (int)in->rival[1]] { ui_rivals(mine, all); });
        break;
    case LINK_CMD_RIVALROW:
        if (in && in->who && in->name) show_post([at = (int)in->rival[2], is = in->rival[3] != 0, who = std::string(in->who), name = std::string(in->name)] { ui_rival_row(at, who.c_str(), name.c_str(), is); });
        break;
    case LINK_CMD_TOTP:
        if (!in) break;
        if (in->on) show_post([] { ui_code_on(); });
        if (in->uri || in->done || in->text) {
            work([uri = std::string(in->uri ? in->uri : ""), done = std::string(in->done ? in->done : ""), text] {
                if (g_awaited != A_CODE) return;
                g_awaited = NOTHING;
                show_post([=] {
                    if (!uri.empty()) ui_code_picture(uri.c_str());
                    else if (!done.empty()) ui_code_done(done.c_str());
                    else ui_code_say(text.c_str());
                });
            });
        }
        if (in->enter_size) {
            nfc_uid_t who = {};
            who.size = in->enter_size;
            memcpy(who.uid_byte, in->enter, sizeof who.uid_byte);
            work([who] { code_enter(who); });
        }
        break;
    case LINK_CMD_GREEN:
        if (in) show_post([n = (int)in->n] { ui_green(n); });
        break;

    case LINK_CMD_PLAYER:
        if (in && in->player) {
            struct Skins { uint8_t v[SKIN_MODES]; } k = {};
            const bool with = in->skins != nullptr;
            if (with) memcpy(k.v, in->skins, sizeof k.v);
            nfc_uid_t via = {};
            via.size = in->card_size;
            memcpy(via.uid_byte, in->card, sizeof via.uid_byte);
            work([p = *in->player, known = in->known, k, with, via] { player(p, known, k.v, with, via); });
        }
        break;
    case LINK_CMD_PLAYERS: work(players); break;

    /* The card that named it is nobody's sign-in: its page goes. */
    case LINK_CMD_SIDE:
        if (in && in->side) {
            work([side = (int)in->side] {
                set_side(side);
                g_asked = false;
                if (!g_in.empty()) signed_out();
                show_post([side] { ui_signed_out(); ui_side(side); });
                g_hold = false;
                status(side == 2 ? "PLAYER 2'S READER" : "PLAYER 1'S READER", true);
                flash(0, 64, 24);
            });
        }
        break;

    case LINK_CMD_FAMILY:
        work([text] {
            gameopts_set_family(text == "street" ? OPT_FAMILY_STREET : OPT_FAMILY_KEYS);
            show_options();
        });
        break;

    default: break;
    }
}

/* ---- the cards ------------------------------------------------------------------ */

static void card(const nfc_uid_t &uid)
{
    if (!g_in.empty()) {                     /* somebody is in, and it is one more of theirs, or came too late */
        if (g_linking) link_card(uid);
        return;
    }
    const profile_info_t *known = profiles_lookup(uid.uid_byte, uid.size);

    ESP_LOGI(TAG, "card %s (%s) -> %s", uid_text(uid, ":").c_str(), nfc_kind_str(&uid), known ? known->name : "unknown");
    g_pending = uid;
    g_tries   = 0;
    link_emit_card(uid_text(uid, "").c_str(), known != nullptr);
    if (known || !link_host_present()) {
        card_page();
        return;
    }
    /* New here, but perhaps not to the other reader: the game says. */
    static esp_timer_handle_t late = [] {
        esp_timer_handle_t      t    = nullptr;
        esp_timer_create_args_t args = {};
        args.callback = [](void *) { work([] { if (g_asked) card_page(); }); };
        args.name     = "asked";
        ESP_ERROR_CHECK(esp_timer_create(&args, &t));
        return t;
    }();
    g_asked = true;
    status("ONE MOMENT", true);
    esp_timer_stop(late);
    esp_timer_start_once(late, ASK_MS * 1000);
}

/* One that made itself a profile before this was known, and kept its ID, still has it. */
static void passer_by(const nfc_uid_t &uid)
{
    if (profiles_lookup(uid.uid_byte, uid.size)) {
        card(uid);
        return;
    }
    if (g_linking) cards_say(-1, "USE THE PHONE APP", true);
    status("USE THE PHONE APP", true);
    flash(48, 32, 0);
    g_hold = !g_in.empty() && !g_linking;
}

static void nfc_task(void *)
{
    nfc_uid_t last = {};
    int64_t   seen = 0, beat = 0;
    int       passing = 0;

    status("waiting for a card", false);
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        if (g_hold) continue;

        nfc_uid_t          uid;
        const nfc_status_t r   = nfc_read_uid(&uid);
        const int64_t      now = esp_timer_get_time();

        /* Once a second: a wedged reader must not look like an empty field. */
        if (r != NFC_OK && now - beat > 1000000) {
            beat = now;
            if (r == NFC_ERR_TIMEOUT) status("field on, no card", false);
            else status(std::string("rf: ") + nfc_status_str(r), false);
        }
        if (r != NFC_OK) continue;

        /* Its ID is another each time, so it is nobody's card. The app may take a
         * moment to answer: it is asked a few times first. */
        const bool nobodys = uid.tech == PN532_PASSING;
        if (!nobodys || now - seen > SAME_CARD_HOLDOFF) passing = 0;
        if (nobodys && ++passing < PASSING_TRIES) {
            last = {};
            seen = now;
            nfc_release();
            continue;
        }

        /* A card left lying there keeps answering: it counts again once it has
         * been away for a while. */
        const bool same = nobodys ? passing > PASSING_TRIES : uid.size == last.size && memcmp(uid.uid_byte, last.uid_byte, uid.size) == 0;
        if (!same || now - seen > SAME_CARD_HOLDOFF) {
            g_hold = true;
            work([uid] { if (uid.tech == PN532_PASSING) passer_by(uid); else card(uid); });
        }
        last = uid;
        seen = now;
        nfc_release();
    }
}

/* Brings the reader up behind the first pictures. */
static void start(void *)
{
    pn532_config_t cfg = {};
    cfg.host     = SPI3_HOST;                /* SPI2 is the panel's */
    cfg.sck      = NFC_PIN_SCK;
    cfg.mosi     = NFC_PIN_MOSI;
    cfg.miso     = NFC_PIN_MISO;
    cfg.ss       = NFC_PIN_SS;
    cfg.clock_hz = 1 * 1000 * 1000;

    if (pn532_init(&cfg) != ESP_OK) {
        ESP_LOGE(TAG, "%s did not answer: check the wiring and that its switches are set to SPI", nfc_reader_name());
        led_set(64, 0, 0);
        status("CARD READER NOT FOUND", false);
        vTaskDelete(nullptr);
    }
    ESP_LOGI(TAG, "%s ready", nfc_reader_name());
    led_off();
    nfc_task(nullptr);
}

extern "C" void app_main(void)
{
    ESP_ERROR_CHECK(led_init(LED_GPIO));
    led_set(0, 0, 32);

    ESP_ERROR_CHECK(show_init());
    ui_init(HOST);
    s_jobs = xQueueCreate(16, sizeof(void *));
    gameopts_defaults(&g_opts);
    show_options();
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        e = nvs_flash_init();
    }
    ESP_ERROR_CHECK(e);
    ESP_ERROR_CHECK(profiles_init());
    load_side();
    show_post([side = (int)g_side] { ui_side(side); });
    ESP_LOGI(TAG, "%u profile(s) known", (unsigned)profiles_count());

    xTaskCreatePinnedToCore(worker, "worker", 8192, nullptr, 4, nullptr, 1);
    if ((e = link_init(on_command)) != ESP_OK) ESP_LOGW(TAG, "no link to a PC: %s", esp_err_to_name(e));
    if ((e = touch_init([](TouchState s) { show_post([s] { ui_trouble(s == TOUCH_NONE ? "TOUCH NOT WORKING" : s == TOUCH_HELD ? "SCREEN HELD DOWN" : ""); }); })) != ESP_OK) ESP_LOGW(TAG, "no touch: %s", esp_err_to_name(e));
    xTaskCreatePinnedToCore(start, "nfc", 6144, nullptr, 5, nullptr, 1);
    show_run();
}

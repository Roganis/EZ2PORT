/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
#include "ui.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "assets.h"
#include "gfx.h"
#include "qr.h"
#include "modes.h"

enum Screen { CARD, RECENT, PROMPT, NAME, PIN, SESSION, OPTIONS, SONG, COVER, RANK, SEARCH, CARDS, CODE, PICTURE, RIVALS };

constexpr uint16_t WHITE = rgb(0xf2fbff), TEXTC = rgb(0xc4d8e6), DIM = rgb(0x7d9bb0), FAINT = rgb(0x4f6b80);
constexpr uint16_t CYAN = rgb(0x35c8ff), YELLOW = rgb(0xffd21a), RED = rgb(0xff5a6a), GREEN = rgb(0x5dffa8);

static UiHost   H;
static Screen   S = CARD, was = CARD;
static int      t, wipe = -1;                /* pictures on this screen; the change under way */
static uint32_t now;
#define WIPE 12

static char s_status[48] = "STARTING", s_uid[32], s_kind[32], s_name[24], s_last[48], s_error[32];
static bool s_live;
static int  s_plays, s_count, s_error_at = 1000;
static struct { char uid[32], kind[24]; } s_hist[4];
static int  s_nhist;

static char s_typed[24], s_pin[8];
static char s_trouble[40];                   /* the touch panel's */
static int  s_alone;                         /* pictures since anybody touched it */
static bool s_setting, s_busy;               /* a PIN is being chosen; one is being looked at */
static int  s_pip_at[6], s_typed_at;

static UiOption s_opt[20];
static int      s_nopt, s_step_dir, s_step_at = 1000;
static char     s_old_value[24];

static char s_song[32];                      /* what plays, for its page */
static int  s_side = 1;
static bool s_playing, s_in;

#define RANK_HALF 25                         /* songs of each kind */
#define COVER_MIN 5                          /* percent of the lanes, as the game counts them */
#define COVER_MAX 90
#define COVERS_MAX 90                        /* the two together */
static const UiCover COVERS_FIRST[2] = { { 0, 1, 30 }, { 0, 1, 20 } };
static UiCover s_covs[2] = { COVERS_FIRST[0], COVERS_FIRST[1] };      /* from the top; from the line up, and the line with it */
static int    s_lift, s_green;               /* which of the two the page is at */
static int    s_through[2], s_through_was[2];       /* the combo, the judgement: percent seen through, 100 = not there; before it was hidden */
static int    s_text;                        /* which of the two */
static bool   s_combo;                       /* the page is at one of those two, not at a cover */
static int    s_cov_was, s_cov_t = 1000, s_cov_dir = 1;  /* the design before, on its way out */
static bool   s_cov_new, s_cov_drag;     /* not told yet; a finger has it */
static int    s_cov_wait, s_cov_y, s_cov_from;

static UiRank    s_rank;                     /* mode "": the game has said nothing of it */
static UiRankRow s_row[RANK_ROWS];
static uint64_t  s_have;                     /* the rows that came */
static int       s_rank_wait, s_rank_page, s_rank_at = 1000, s_rank_dir;
static bool      s_rank_up;                  /* the last song brought a new colour */

static UiSearchRow s_find[SEARCH_ROWS];
static bool        s_finds, s_find_any;      /* the game knows of it; something is asked for */
static int         s_found = -1;             /* songs; -1 = no mode is chosen */
static int         s_end = -1, s_end_row, s_end_x, s_end_from;       /* the end of a range under the finger, 2 = either */
static int         s_find_new = -1, s_find_wait, s_find_mine;        /* a range not told yet; the bars are the finger's */
static int         s_find_at = 1000, s_find_way, s_find_row;         /* a row that was stepped */
static char        s_find_old[36];

static bool s_down, s_hit;                   /* a finger; it began on a key or a wheel */
static int  s_x, s_y;

static const char CHARS[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -.";

static float ease(float u) { return u <= 0 ? 0 : u >= 1 ? 1 : 1 - (1 - u) * (1 - u) * (1 - u); }
static int   clampi(int v, int a, int b) { return v < a ? a : v > b ? b : v; }
static void  copy(char *to, size_t n, const char *from) { snprintf(to, n, "%s", from ? from : ""); }
template <size_t N> static void copy(char (&to)[N], const char *from) { copy(to, N, from); }

static int  s_cards = -1;                    /* those the player added; -1: the game has not said, and there is no page */
static bool s_adding, s_sure;                /* the next one tapped is theirs; REMOVE was pressed once */
static char s_cards_say[40];
#define RIVAL_MOST  3
#define RIVAL_LINES 5
#define RIVAL_Y     38
#define RIVAL_H     44
static struct { char who[17], name[24]; bool is, here; int at; } s_rival[RIVAL_LINES];       /* the page's players; `at`: pictures since it was touched */
static int  s_rivals = -1;                   /* how many this player has; -1: the game has not said */
static int  s_players, s_riv_page, s_riv_wait, s_riv_full;       /* to choose from, -1 = not counted; the first shown; asked; "three at most" */
static bool s_codes, s_first;                /* the game has phone codes; the one being typed is a new one's first */
static int  s_code;                          /* this player has one: 1, 2 = and no card */
static uint64_t s_qr[QR_SIDE];
static int  s_qr_serial;

static void go(Screen s)
{
    if (s == S) return;
    if (S == CARDS && s_adding) { s_adding = false; H.cards(CARDS_STOP); }
    was  = S;
    S    = s;
    t    = 0;
    wipe = 0;
    s_hit = false;
}

/* ---- wheels: a strip of rows with weight --------------------------------------- */

struct Wheel {
    float pos = 0, v = 0;                    /* rows, rows a picture */
    bool  held = false;
    int   n = 1, aim = -1, y0 = 0, last = 0, moved = 0;
    float from = 0;

    int  at() const { return clampi((int)lroundf(pos), 0, n - 1); }
    void set(int i) { pos = i; v = 0; aim = -1; held = false; }
    void to(int i) { aim = clampi(i, 0, n - 1); v = 0; }

    void press(int y) { held = true; y0 = last = y; from = pos; v = 0; aim = -1; moved = 0; }
    void drag(int y, int pitch)
    {
        const float p = from - (float)(y - y0) / pitch;
        const float want = p < 0 ? p * .4f : p > n - 1 ? n - 1 + (p - n + 1) * .4f : p;
        v    = v * .5f + (want - pos) * .5f;
        pos  = want;
        last = y;
        if (abs(y - y0) > moved) moved = abs(y - y0);
    }
    /* `row`: the row under the finger, counted from the middle one. */
    void release(int row)
    {
        held = false;
        if (moved < 5) to(at() + row);       /* a tap brings the row it is on */
    }
    void tick()
    {
        if (held) return;
        if (aim >= 0) {
            const float d = aim - pos;
            pos += d * .24f;
            if (fabsf(d) < .012f) set(aim);
            return;
        }
        if (v == 0 && pos == (int)pos) return;
        pos += v;
        v   *= .955f;
        /* Slow, or past the end: it settles on a row. */
        if (fabsf(v) < .045f || pos < 0 || pos > n - 1) to((int)lroundf(pos + v * 6));
    }
};
static Wheel w_name, w_opt;

/* ---- keys ------------------------------------------------------------------------ */

struct Key {
    uint8_t       id;
    Rect          r;
    const char   *label;
    uint8_t       kind;                      /* 0 dark, 1 blue, 2 red */
    const Sprite *icon;
    bool          big;
};
enum { K_NONE, K_CLEAR, K_BACK, K_YES, K_NO, K_UP, K_ADD, K_DOWN, K_DEL, K_CANCEL, K_NEXT, K_PIN0, K_PINDEL = K_PIN0 + 10, K_PINOK, K_PINCANCEL, K_OPTIONS, K_OUT, K_LEFT, K_RIGHT, K_DONE, K_PAGE, K_SIDE, K_CUP, K_CDOWN, K_CSHOW, K_CBACK, K_TCOVER, K_TLIFT, K_TCOMBO, K_TJUDGE, K_RANK, K_TCLASSIC, K_TBMS, K_RUP, K_RDOWN, K_RBACK, K_SEARCH, K_SL, K_SR = K_SL + 3, K_SBACK = K_SR + 3, K_SCLEAR, K_SSHOW, K_CARDS, K_CADD, K_CSTOP, K_CDROP, K_CDONE, K_CODE, K_CNEW, K_CODEBACK, K_CSETUP, K_QBACK, K_QNEXT, K_RIVALS, K_VUP, K_VDOWN, K_VBACK, K_COUNT };

static const Key KEYS_RECENT[] = { { K_CLEAR, { 8, 222, 109, 40 }, "CLEAR LIST", 2, nullptr, false }, { K_SIDE, { 123, 222, 109, 40 }, "", 1, nullptr, false }, { K_BACK, { 8, 270, 224, 42 }, "BACK", 0, nullptr, false } };
static const Key KEYS_PROMPT[] = { { K_YES, { 8, 208, 224, 52 }, "CREATE PROFILE", 1, nullptr, true }, { K_NO, { 8, 268, 224, 44 }, "NOT NOW", 0, nullptr, false } };
static const Key KEYS_NAME[]   = {
    { K_UP, { 8, 204, 52, 50 }, "", 0, &IMG_UP, false }, { K_ADD, { 66, 204, 108, 50 }, "ADD", 1, nullptr, true }, { K_DOWN, { 180, 204, 52, 50 }, "", 0, &IMG_DOWN, false },
    { K_DEL, { 8, 264, 60, 48 }, "DEL", 2, nullptr, false }, { K_CANCEL, { 74, 264, 76, 48 }, "CANCEL", 0, nullptr, false }, { K_NEXT, { 156, 264, 76, 48 }, "NEXT", 1, nullptr, false } };
#define PK(i, c, r, l, k, b) { (uint8_t)(i), { 8 + (c) * 76, 122 + (r) * 39, 72, 36 }, l, k, nullptr, b }
static const Key KEYS_PIN[] = {
    PK(K_PIN0 + 1, 0, 0, "1", 0, true), PK(K_PIN0 + 2, 1, 0, "2", 0, true), PK(K_PIN0 + 3, 2, 0, "3", 0, true), PK(K_PIN0 + 4, 0, 1, "4", 0, true), PK(K_PIN0 + 5, 1, 1, "5", 0, true), PK(K_PIN0 + 6, 2, 1, "6", 0, true),
    PK(K_PIN0 + 7, 0, 2, "7", 0, true), PK(K_PIN0 + 8, 1, 2, "8", 0, true), PK(K_PIN0 + 9, 2, 2, "9", 0, true), PK(K_PINDEL, 0, 3, "DEL", 2, false), PK(K_PIN0, 1, 3, "0", 0, true), PK(K_PINOK, 2, 3, "OK", 1, true),
    { K_PINCANCEL, { 8, 280, 224, 34 }, "CANCEL", 0, nullptr, false } };
#define PAD PK(K_PIN0 + 1, 0, 0, "1", 0, true), PK(K_PIN0 + 2, 1, 0, "2", 0, true), PK(K_PIN0 + 3, 2, 0, "3", 0, true), PK(K_PIN0 + 4, 0, 1, "4", 0, true), PK(K_PIN0 + 5, 1, 1, "5", 0, true), PK(K_PIN0 + 6, 2, 1, "6", 0, true), \
    PK(K_PIN0 + 7, 0, 2, "7", 0, true), PK(K_PIN0 + 8, 1, 2, "8", 0, true), PK(K_PIN0 + 9, 2, 2, "9", 0, true), PK(K_PINDEL, 0, 3, "DEL", 2, false), PK(K_PIN0, 1, 3, "0", 0, true), PK(K_PINOK, 2, 3, "OK", 1, true)
static const Key KEYS_CARD[]    = { { K_CODE, { 100, 282, 104, 34 }, "PHONE CODE", 0, nullptr, false } };
static const Key KEYS_CODE[]    = { PAD, { K_CODEBACK, { 8, 280, 90, 34 }, "CANCEL", 0, nullptr, false }, { K_CNEW, { 102, 280, 130, 34 }, "NEW PLAYER", 1, nullptr, false } };
static const Key KEYS_FIRST[]   = { PAD, { K_CODEBACK, { 8, 280, 224, 34 }, "BACK", 0, nullptr, false } };
static const Key KEYS_PICTURE[] = { { K_QBACK, { 8, 268, 90, 44 }, "CANCEL", 0, nullptr, false }, { K_QNEXT, { 102, 268, 130, 44 }, "SCANNED", 1, nullptr, false } };
static const Key KEYS_SESSION[] = { { K_OPTIONS, { 8, 208, 224, 52 }, "OPTIONS", 1, nullptr, true }, { K_OUT, { 8, 268, 224, 44 }, "SIGN OUT", 2, nullptr, false } };
static const Key KEYS_SESSION_R[] = { { K_OPTIONS, { 8, 208, 109, 52 }, "OPTIONS", 1, nullptr, false }, { K_RANK, { 123, 208, 109, 52 }, "RANK", 1, nullptr, false }, { K_OUT, { 8, 268, 224, 44 }, "SIGN OUT", 2, nullptr, false } };
/* With a game that has the search. */
static const Key KEYS_SESSION_S[] = { { K_OPTIONS, { 8, 208, 109, 52 }, "OPTIONS", 1, nullptr, false }, { K_SEARCH, { 123, 208, 109, 52 }, "SEARCH", 1, nullptr, false }, { K_OUT, { 8, 268, 224, 44 }, "SIGN OUT", 2, nullptr, false } };
static const Key KEYS_SESSION_SR[] = { { K_OPTIONS, { 8, 208, 109, 52 }, "OPTIONS", 1, nullptr, false }, { K_SEARCH, { 123, 208, 109, 52 }, "SEARCH", 1, nullptr, false }, { K_RANK, { 8, 268, 109, 44 }, "RANK", 1, nullptr, false }, { K_OUT, { 123, 268, 109, 44 }, "SIGN OUT", 2, nullptr, false } };
/* And several cards to a player. */
static const Key KEYS_SESSION_C[] = { { K_OPTIONS, { 8, 208, 109, 52 }, "OPTIONS", 1, nullptr, false }, { K_SEARCH, { 123, 208, 109, 52 }, "SEARCH", 1, nullptr, false }, { K_CARDS, { 8, 268, 109, 44 }, "CARDS", 1, nullptr, false }, { K_OUT, { 123, 268, 109, 44 }, "SIGN OUT", 2, nullptr, false } };
static const Key KEYS_SESSION_CR[] = { { K_OPTIONS, { 8, 208, 109, 52 }, "OPTIONS", 1, nullptr, false }, { K_SEARCH, { 123, 208, 109, 52 }, "SEARCH", 1, nullptr, false }, { K_RANK, { 8, 268, 64, 44 }, "RANK", 1, nullptr, false }, { K_CARDS, { 77, 268, 70, 44 }, "CARDS", 1, nullptr, false }, { K_OUT, { 152, 268, 80, 44 }, "SIGN OUT", 2, nullptr, false } };
static const Key KEYS_ADDING[] = { { K_CSTOP, { 8, 208, 224, 52 }, "CANCEL", 0, nullptr, true } };
static const Key KEYS_CARDS[] = { { K_CADD, { 8, 208, 109, 52 }, "ADD A CARD", 1, nullptr, false }, { K_CSETUP, { 123, 208, 109, 52 }, "PHONE CODE", 1, nullptr, false }, { K_CDONE, { 123, 268, 109, 44 }, "BACK", 0, nullptr, false }, { K_CDROP, { 8, 268, 109, 44 }, "REMOVE", 2, nullptr, false } };      /* the last: only with some added */
#define FIND_Y 142                           /* the rows that are stepped: from here, */
#define FIND_H 44                            /* one to the next */
#define FK(i) { (uint8_t)(K_SL + (i)), { 8, FIND_Y + (i) * FIND_H, 52, 40 }, "", 0, &IMG_LEFT, false }, { (uint8_t)(K_SR + (i)), { 180, FIND_Y + (i) * FIND_H, 52, 40 }, "", 0, &IMG_RIGHT, false }
static const Key KEYS_SEARCH[] = { FK(0), FK(1), FK(2), { K_SBACK, { 8, 275, 62, 40 }, "BACK", 0, nullptr, false }, { K_SCLEAR, { 74, 275, 66, 40 }, "CLEAR", 2, nullptr, false }, { K_SSHOW, { 144, 275, 88, 40 }, "SHOW", 1, nullptr, true } };
/* three rows of keys, when the game has the rivals too */
#define SESSION3 { K_OPTIONS, { 8, 206, 109, 34 }, "OPTIONS", 1, nullptr, false }, { K_SEARCH, { 123, 206, 109, 34 }, "SEARCH", 1, nullptr, false }, \
    { K_CARDS, { 8, 280, 109, 34 }, "CARDS", 1, nullptr, false }, { K_OUT, { 123, 280, 109, 34 }, "SIGN OUT", 2, nullptr, false }
static const Key KEYS_SESSION_V[]  = { SESSION3, { K_RIVALS, { 8, 243, 224, 34 }, "RIVALS", 1, nullptr, false } };
static const Key KEYS_SESSION_VR[] = { SESSION3, { K_RANK, { 8, 243, 109, 34 }, "RANK", 1, nullptr, false }, { K_RIVALS, { 123, 243, 109, 34 }, "RIVALS", 1, nullptr, false } };
static const Key KEYS_RIVALS[] = { { K_VUP, { 8, 268, 54, 44 }, "", 0, &IMG_UP, false }, { K_VDOWN, { 66, 268, 54, 44 }, "", 0, &IMG_DOWN, false }, { K_VBACK, { 124, 268, 108, 44 }, "BACK", 1, nullptr, false } };
static const Key KEYS_RANK[] = { { K_TCLASSIC, { 8, 96, 109, 34 }, "CLASSIC", 0, nullptr, false }, { K_TBMS, { 123, 96, 109, 34 }, "BMS", 0, nullptr, false },
    { K_RUP, { 8, 268, 54, 44 }, "", 0, &IMG_UP, false }, { K_RDOWN, { 66, 268, 54, 44 }, "", 0, &IMG_DOWN, false }, { K_RBACK, { 124, 268, 108, 44 }, "BACK", 1, nullptr, false } };
static const Key KEYS_OPTIONS[] = { { K_LEFT, { 8, 206, 54, 54 }, "", 0, &IMG_LEFT, false }, { K_RIGHT, { 178, 206, 54, 54 }, "", 0, &IMG_RIGHT, false }, { K_DONE, { 8, 268, 224, 44 }, "DONE", 1, nullptr, true },
    { K_PAGE, { 66, 206, 108, 54 }, "", 1, nullptr, true } };                /* last: only on the row that has a page */
#define COVER_TABS { K_TCOVER, { 8, 36, 53, 34 }, "COVER", 0, nullptr, false }, { K_TLIFT, { 65, 36, 53, 34 }, "LIFT", 0, nullptr, false }, { K_TCOMBO, { 122, 36, 53, 34 }, "COMBO", 0, nullptr, false }, { K_TJUDGE, { 179, 36, 53, 34 }, "JUDGE", 0, nullptr, false }
static const Key KEYS_COMBO[] = { COVER_TABS, { K_LEFT, { 8, 206, 54, 54 }, "", 0, &IMG_LEFT, false }, { K_RIGHT, { 178, 206, 54, 54 }, "", 0, &IMG_RIGHT, false },
    { K_CSHOW, { 8, 268, 109, 44 }, "", 1, nullptr, false }, { K_CBACK, { 123, 268, 109, 44 }, "BACK", 0, nullptr, false } };
static const Key KEYS_COVER[] = { COVER_TABS,
    { K_LEFT, { 8, 206, 54, 54 }, "", 0, &IMG_LEFT, false }, { K_RIGHT, { 178, 206, 54, 54 }, "", 0, &IMG_RIGHT, false },
    { K_CUP, { 8, 268, 48, 44 }, "", 0, &IMG_UP, false }, { K_CDOWN, { 60, 268, 48, 44 }, "", 0, &IMG_DOWN, false }, { K_CSHOW, { 112, 268, 60, 44 }, "", 1, nullptr, false }, { K_CBACK, { 176, 268, 56, 44 }, "BACK", 0, nullptr, false } };

static int     s_key;                        /* under the finger */
static int     s_rep;                        /* pictures it has been held, for the arrows */
static uint8_t s_glow[K_COUNT];              /* what is left of a press, 0..8 */

static const Key *keys(Screen s, int &n)
{
#define SET(k) n = sizeof k / sizeof *k; return k
    switch (s) {
    case CARD: if (s_codes) { SET(KEYS_CARD); } n = 0; return KEYS_CARD;
    case CODE: if (s_first) { SET(KEYS_FIRST); } SET(KEYS_CODE);
    case PICTURE: SET(KEYS_PICTURE);
    case RECENT: SET(KEYS_RECENT);
    case PROMPT: SET(KEYS_PROMPT);
    case NAME: SET(KEYS_NAME);
    case PIN: SET(KEYS_PIN);
    case SEARCH: SET(KEYS_SEARCH);
    case SESSION:
        if (s_finds && s_cards >= 0 && s_rivals >= 0) { if (s_rank.mode[0]) { SET(KEYS_SESSION_VR); } SET(KEYS_SESSION_V); }
        if (s_finds && s_cards >= 0) { if (s_rank.mode[0]) { SET(KEYS_SESSION_CR); } SET(KEYS_SESSION_C); }
        if (s_finds) { if (s_rank.mode[0]) { SET(KEYS_SESSION_SR); } SET(KEYS_SESSION_S); }
        if (s_rank.mode[0]) { SET(KEYS_SESSION_R); } SET(KEYS_SESSION);
    case CARDS:
        if (s_adding) { SET(KEYS_ADDING); }
        n = sizeof KEYS_CARDS / sizeof *KEYS_CARDS - !(s_cards > 0 || s_code == 1);
        return KEYS_CARDS;
    case RANK: SET(KEYS_RANK);
    case RIVALS: SET(KEYS_RIVALS);
    case OPTIONS:
        n = sizeof KEYS_OPTIONS / sizeof *KEYS_OPTIONS - !(s_nopt && s_opt[w_opt.at()].page);
        return KEYS_OPTIONS;
    case COVER: if (s_combo) { SET(KEYS_COMBO); } SET(KEYS_COVER);
    default: n = 0; return nullptr;
    }
}

/* SHOW: what is looked for, or with nothing asked for what was played last. */
static bool find_can(void) { return s_found >= 0 && (s_found > 0 || !s_find_any); }

/* Things come in from the right, one after the other. */
static int slide(int order)
{
    return (int)((1 - ease((t - 3 - order * 2) / 15.f)) * 250);
}

static void draw_keys(Screen s, int id, bool live)
{
    int        n;
    const Key *k = keys(s, n);

    for (int i = 0; i < n; i++) {
        const Key &q = k[i];
        int dx = live ? slide(1 + (q.r.y - 120) / 48) : 0, h = 0;
        const int  g  = live ? s_glow[q.id] : 0;
        const int  kind = q.id == (s_combo ? s_text ? K_TJUDGE : K_TCOMBO : s_lift ? K_TLIFT : K_TCOVER) || q.id == (s_rank_page < RANK_HALF ? K_TCLASSIC : K_TBMS) ? 1 : q.id == K_SSHOW && !find_can() ? 0 : q.kind;      /* the tab that is up */
        const bool on = live && s_key == q.id;
        while (KEY_HEIGHTS[h] != q.r.h) h++;
        /* now and then a light runs over the key that goes on */
        const int shine = kind == 1 && q.kind == 1 && live && q.r.w > 100 && t > 40 ? q.r.x - 30 + (int)((t + 100) % 200) * 6 : NO_SHINE;
        gfx_id(id + i * 5);
        gfx_wide(*KEY_ART[kind][h], q.r.x + dx, q.r.y, q.r.w, 32, shine);
        gfx_id(id + i * 5 + 1);
        if (on || g) gfx_wide(*KEY_ART_ON[kind][h], q.r.x + dx, q.r.y, q.r.w, on ? 32 : g * 4);
        gfx_id(id + i * 5 + 2);
        const int down = on ? 1 : 0;
        if (q.icon) {
            const Sprite *ic = q.icon;
            if (s == OPTIONS && s_nopt) {
                if (q.id == K_LEFT && s_opt[w_opt.at()].lo) ic = &IMG_LEFT_OFF;
                if (q.id == K_RIGHT && s_opt[w_opt.at()].hi) ic = &IMG_RIGHT_OFF;
            }
            gfx_sprite(*ic, q.r.x + dx + (q.r.w - ic->w) / 2, q.r.y + (q.r.h - ic->h) / 2 + down);
        } else if (q.id == K_PAGE) {
            gfx_text(HEAD20, s_opt[w_opt.at()].value, q.r.x + dx, q.r.w, q.r.y + 21 + down, CENTRE, WHITE);
            gfx_text(BODY12, "TAP TO SET", q.r.x + dx, q.r.w, q.r.y + 40 + down, CENTRE, rgb(0xc8f6ff));
        } else {
            const char *label = q.id == K_CSHOW ? (s_combo ? s_through[s_text] < 100 : s_covs[s_lift].on) ? "HIDE" : "SHOW" : q.id == K_SIDE ? s_side == 2 ? "PLAYER 2" : "PLAYER 1" : q.id == K_CDROP && s_sure ? "SURE?" : q.label;
            gfx_text(q.big ? HEAD20 : HEAD16, label, q.r.x + dx, q.r.w, q.r.y + q.r.h / 2 + down, CENTRE, q.id == K_SSHOW && !find_can() ? FAINT : WHITE);
        }
    }
}

static void type_name(void)
{
    const size_t n = strlen(s_typed);
    if (n < 20) {
        s_typed[n]     = CHARS[w_name.at()];
        s_typed[n + 1] = 0;
        s_typed_at     = t;
    }
}

static int digits(void) { return S == CODE ? 6 : 4; }
static void submit_pin(void)
{
    if (S == CODE) {
        if (strlen(s_pin) != 6) { ui_pin_bad("6 digits"); return; }
        s_busy = true;
        H.code(s_first ? CODE_FIRST : CODE_LOGIN, s_pin);
        return;
    }
    if (strlen(s_pin) != 4) { ui_pin_bad("4 digits"); return; }
    s_busy = true;
    if (s_setting) H.create(s_typed, s_pin); else H.pin(s_pin);
}

static void step_option(int d)
{
    const int i = w_opt.at();
    if (!s_nopt || (d < 0 ? s_opt[i].lo : s_opt[i].hi)) return;
    copy(s_old_value, s_opt[i].value);
    s_step_dir = d;
    H.step(i, d);
}

/* ---- the lane cover and the lift: every change is the game's at once ---- */
static void cover_row(void)                  /* their row in the options says whether one is on */
{
    for (int i = 0; i < s_nopt; i++) if (s_opt[i].page) s_opt[i].value = s_covs[0].on ? s_covs[1].on ? "BOTH" : "COVER" : s_covs[1].on ? "LIFT" : s_through[0] ? "COMBO" : s_through[1] ? "JUDGE" : "OFF";
}
/* Where the two would meet, the one that moves pushes the other. */
static void cover_at(int at)
{
    UiCover &c = s_covs[s_lift], &o = s_covs[!s_lift];
    at = clampi(at, COVER_MIN, c.on && o.on ? COVERS_MAX - COVER_MIN : COVER_MAX);
    if (at != c.at) { c.at = at; s_cov_new = true; }
    if (c.on && o.on && o.at > COVERS_MAX - at) { o.at = COVERS_MAX - at; s_cov_new = true; }
}
static void cover_skin(int d)
{
    UiCover &c = s_covs[s_lift];
    s_cov_was = c.skin;
    c.skin    = (c.skin + d + COVERS) % COVERS;
    s_cov_dir = d;
    s_cov_t   = 0;
    s_cov_new = true;
}
static void cover_tab(int lift) { s_combo = false; if (lift != s_lift) { s_lift = lift; s_cov_t = 1000; } }
static void combo_at(int through)
{
    through = clampi(through, 0, 100);
    if (through == s_through[s_text]) return;
    if (through == 100) s_through_was[s_text] = s_through[s_text];
    s_through[s_text] = through;
    s_cov_new = true;
    cover_row();
}
static void cover_tell(void)
{
    if (s_cov_wait) s_cov_wait--;
    if (!s_cov_new || s_cov_wait) return;
    s_cov_new  = false;
    s_cov_wait = 4;
    H.cover(s_covs, s_through[0], s_through[1]);
}

/* ---- the rank ---- */
#define RANK_LINES 4
#define RANK_Y     134
#define RANK_H     32
#define RANK_COLOURS 11
static const char *const RANK_NAMES[RANK_COLOURS] = { "WHITE", "ORANGE", "YELLOW", "GREEN", "BLUE", "PURPLE", "RED", "BRONZE", "SILVER", "GOLD", "RAINBOW" };

/* The page is its first song: 0..24 of the CLASSIC ones, 25..49 of the BMS ones. The rows
 * have no gap: the BMS ones begin where the CLASSIC ones end. */
static int rank_count(int half) { return half ? s_rank.rows - s_rank.hot : s_rank.hot; }
static void rank_turn(int to)
{
    const int half = to < 0 ? 0 : to >= 2 * RANK_HALF ? RANK_HALF : to;
    if (to < 0 || to >= 2 * RANK_HALF) return;
    if (half / RANK_HALF == s_rank_page / RANK_HALF && half % RANK_HALF >= rank_count(half / RANK_HALF)) return;
    if (half == s_rank_page) return;
    s_rank_dir  = half > s_rank_page ? 1 : -1;
    s_rank_page = half;
    s_rank_at   = 0;
}
/* The songs come four at a time, when their page is up. */
static void rank_ask(void)
{
    s_rank_at++;
    if (S != RANK || s_playing) return;
    if (s_rank_wait) { s_rank_wait--; return; }
    const int from = s_rank_page < RANK_HALF ? s_rank_page : s_rank_page - RANK_HALF + s_rank.hot;       /* those looked at first */
    for (int k = 0; k < s_rank.rows; k++) {
        const int i = (from + k) % s_rank.rows;
        if (!(s_have >> i & 1)) { H.rank(i); s_rank_wait = 60; return; }
    }
}
/* The rivals' page: five players, asked for when it is turned. */
static void rivals_turn(int to)
{
    if (to < 0 || (to && to >= s_players)) return;
    s_riv_page = to;
    s_riv_wait = 0;
    for (auto &r : s_rival) { r.here = false; r.at = 99; }
}
static void rivals_ask(void)
{
    if (s_riv_full) s_riv_full--;
    for (auto &r : s_rival) if (r.at < 99) r.at++;
    if (S != RIVALS || s_playing) return;
    if (s_riv_wait) { s_riv_wait--; return; }
    bool all = s_players >= 0;
    for (int k = 0; all && k < RIVAL_LINES && s_riv_page + k < s_players; k++) all = s_rival[k].here;
    if (!all) { H.rivals(s_riv_page); s_riv_wait = 60; }
}
static void rival_tap(int y)
{
    const int k = (y - RIVAL_Y) / RIVAL_H;
    if (y < RIVAL_Y || k >= RIVAL_LINES || !s_rival[k].here) return;
    auto &r = s_rival[k];
    if (!r.is && s_rivals >= RIVAL_MOST) { s_riv_full = 90; return; }
    r.is = !r.is;
    r.at = 0;
    s_rivals += r.is ? 1 : -1;
    H.rival(r.who, r.is);
}
static uint16_t rank_colour(int tier, int along = 0)
{
    static const uint16_t C[RANK_COLOURS] = { WHITE, rgb(0xff8f2a), YELLOW, rgb(0x52e06a), rgb(0x4d9bff), rgb(0xc07bff), RED, rgb(0xd08a52), rgb(0xc9d6e2), rgb(0xffc53a), 0 };
    static const uint16_t R[6] = { rgb(0xff5a6a), rgb(0xffa030), rgb(0xffe640), rgb(0x5dffa8), rgb(0x40c4ff), rgb(0xc98cff) };
    tier = clampi(tier, 0, RANK_COLOURS - 1);
    if (tier < RANK_COLOURS - 1) return C[tier];
    const int at = (along * 3 + now / 2) % (6 * 32);         /* the last one runs through them all */
    return gfx_mix(R[at / 32], R[(at / 32 + 1) % 6], at % 32);
}
static void points(char *b, size_t n, int tenths) { snprintf(b, n, "%d.%d", tenths / 10, tenths % 10); }

/* ---- the search ---- */
#define FIND_BAR_Y 36                        /* the two ranges: from here, */
#define FIND_BAR_H 52                        /* one to the next */
#define FIND_BAR_X 22                        /* a place 0's middle, */
#define FIND_BAR_W 196                       /* and so far to the last */
static int  find_x(const UiSearchRow &r, int at) { return FIND_BAR_X + (r.max ? at * FIND_BAR_W / r.max : 0); }
static void find_tell(void)                  /* a finger that slides: 15 times a second at most */
{
    if (s_find_mine) s_find_mine--;
    if (s_find_wait) s_find_wait--;
    if (s_find_new < 0 || s_find_wait) return;
    H.search(s_find_new, s_find[s_find_new].lo, s_find[s_find_new].hi);
    s_find_new  = -1;
    s_find_wait = 4;
}
/* The end that is nearer goes with the finger, from wherever on the row it is; where
 * both are at one place, the way it goes says which. One stops at the other. */
static void find_touch(bool down, int x, int y)
{
    if (down && !s_down) {
        const int i = (y - FIND_BAR_Y) / FIND_BAR_H;
        s_end = -1;
        if (y < FIND_BAR_Y || i >= SEARCH_RANGES || !s_find[i].max) return;
        const int a = abs(x - find_x(s_find[i], s_find[i].lo)), b = abs(x - find_x(s_find[i], s_find[i].hi));
        s_end      = s_find[i].lo == s_find[i].hi ? 2 : a <= b ? 0 : 1;
        s_end_row  = i;
        s_end_x    = x;
        s_end_from = s_end == 1 ? s_find[i].hi : s_find[i].lo;
        return;
    }
    if (s_end < 0) return;
    if (!down) { s_end = -1; return; }
    UiSearchRow &r = s_find[s_end_row];
    const int at = s_end_from + (int)lroundf((x - s_end_x) * (float)r.max / FIND_BAR_W);
    if (s_end == 2 && at != s_end_from) s_end = at > s_end_from;
    if (s_end == 2) return;
    const int to = s_end ? clampi(at, r.lo, r.max) : clampi(at, 0, r.hi);
    int      &was = s_end ? r.hi : r.lo;
    s_find_mine = 30;
    if (to == was) return;
    was = to;
    if (s_find_new >= 0 && s_find_new != s_end_row) s_find_wait = 0, find_tell();
    s_find_new = s_end_row;
}
static void find_step(int row, int way)
{
    copy(s_find_old, s_find[row].text);
    s_find_row = row;
    s_find_way = way;
    H.search(row, way, 0);
}

/* Where a player goes who is done here. */
static void home(void) { go(s_playing ? SONG : s_in ? SESSION : CARD); }

static void press(int id)
{
    s_glow[id] = 8;
    if (S == COVER && s_combo && (id == K_LEFT || id == K_RIGHT)) { combo_at(s_through[s_text] / 5 * 5 + (id == K_LEFT ? 5 : -5)); return; }
    if (S == COVER && (id == K_LEFT || id == K_RIGHT)) { cover_skin(id == K_LEFT ? -1 : 1); return; }
    switch (id) {
    case K_RANK: s_rank_page = s_rank.hot || !s_rank.rows ? 0 : RANK_HALF; s_rank_at = 1000; s_rank_wait = 0; go(RANK); break;
    case K_TCLASSIC: rank_turn(0); break;
    case K_SEARCH: s_find_at = 1000; H.search(SEARCH_ASK, 0, 0); go(SEARCH); break;
    case K_SL: case K_SL + 1: case K_SL + 2: find_step(id - K_SL + SEARCH_RANGES, -1); break;
    case K_SR: case K_SR + 1: case K_SR + 2: find_step(id - K_SR + SEARCH_RANGES, 1); break;
    case K_SBACK: home(); break;
    case K_SCLEAR: s_find_new = -1; s_find_mine = 0; H.search(SEARCH_CLEAR, 0, 0); break;
    case K_SSHOW: if (find_can()) { s_find_wait = 0; find_tell(); H.search(SEARCH_SHOW, 0, 0); } break;
    case K_TBMS: rank_turn(RANK_HALF); break;
    case K_RUP: rank_turn(s_rank_page - RANK_LINES); break;
    case K_RDOWN: rank_turn(s_rank_page + RANK_LINES); break;
    case K_RBACK: home(); break;
    case K_RIVALS: s_players = -1; s_riv_full = 0; rivals_turn(0); go(RIVALS); break;
    case K_VUP: rivals_turn(s_riv_page - RIVAL_LINES); break;
    case K_VDOWN: rivals_turn(s_riv_page + RIVAL_LINES); break;
    case K_VBACK: home(); break;
    case K_CUP:                              /* up is up: the cover less, the lift more */
    case K_CDOWN: cover_at(s_covs[s_lift].at + (s_rep >= 24 ? 3 : 1) * ((id == K_CDOWN) == !s_lift ? 1 : -1)); break;
    case K_TCOMBO: s_combo = true; s_text = 0; break;
    case K_TJUDGE: s_combo = true; s_text = 1; break;
    case K_CSHOW:
        if (s_combo) { combo_at(s_through[s_text] < 100 ? 100 : s_through_was[s_text]); break; }
        s_covs[s_lift].on = !s_covs[s_lift].on; s_cov_new = true; cover_at(s_covs[s_lift].at); cover_row(); break;
    case K_TCOVER: cover_tab(0); break;
    case K_TLIFT: cover_tab(1); break;
    case K_CBACK: go(OPTIONS); break;
    case K_CLEAR: s_nhist = s_count = 0; s_uid[0] = 0; copy(s_status, "cleared"); break;
    case K_BACK: go(CARD); break;
    case K_YES: s_typed[0] = 0; w_name.set(0); go(NAME); break;
    case K_NO: H.decline(); copy(s_status, "left unnamed"); home(); break;
    case K_UP: w_name.to((w_name.aim >= 0 ? w_name.aim : w_name.at()) - 1); break;
    case K_DOWN: w_name.to((w_name.aim >= 0 ? w_name.aim : w_name.at()) + 1); break;
    case K_ADD: type_name(); break;
    case K_DEL: if (s_typed[0]) s_typed[strlen(s_typed) - 1] = 0; break;
    case K_CANCEL: H.cancel(); s_uid[0] = 0; home(); break;
    case K_SIDE: ui_side(3 - s_side); H.side(s_side); break;
    case K_NEXT: {
        size_t n = strlen(s_typed);
        while (n && s_typed[n - 1] == ' ') s_typed[--n] = 0;
        if (!n) { s_error_at = 0; break; }
        copy(s_name, s_typed);
        s_setting = true; s_busy = false; s_pin[0] = s_error[0] = 0;
        go(PIN);
        break;
    }
    case K_PINDEL: s_error[0] = 0; if (s_pin[0]) s_pin[strlen(s_pin) - 1] = 0; break;
    case K_PINOK: if (!s_busy) submit_pin(); break;
    case K_PINCANCEL: H.cancel(); s_uid[0] = 0; copy(s_status, "cancelled"); home(); break;
    case K_OPTIONS: w_opt.set(0); go(OPTIONS); break;
    case K_OUT: H.sign_out(); break;
    case K_CODE: s_first = s_busy = false; s_pin[0] = s_error[0] = 0; s_alone = 0; go(CODE); break;
    case K_CODEBACK: s_pin[0] = s_error[0] = 0; s_busy = false; go(s_first ? PICTURE : CARD); break;
    case K_CNEW: H.code(CODE_NEW, ""); s_pin[0] = s_error[0] = s_name[0] = s_typed[0] = 0; s_busy = false; w_name.set(0); s_alone = 0; go(NAME); break;
    case K_CSETUP: s_sure = false; copy(s_cards_say, "ONE MOMENT"); H.code(CODE_SETUP, ""); break;
    case K_QBACK: s_sure = false; copy(s_cards_say, s_code ? "" : "NO PHONE CODE YET"); go(CARDS); break;
    case K_QNEXT: s_first = true; s_busy = false; s_pin[0] = s_error[0] = 0; go(CODE); break;
    case K_CARDS: s_sure = false; s_cards_say[0] = 0; go(CARDS); break;
    case K_CADD: s_sure = false; s_adding = true; s_cards_say[0] = 0; H.cards(CARDS_ADD); break;
    case K_CSTOP: s_adding = false; s_cards_say[0] = 0; H.cards(CARDS_STOP); break;
    case K_CDROP: s_cards_say[0] = 0; if (s_sure) H.cards(CARDS_DROP); s_sure = !s_sure; break;
    case K_CDONE: home(); break;
    case K_LEFT: step_option(-1); break;
    case K_RIGHT: step_option(1); break;
    case K_DONE: H.options_done(); go(SESSION); break;
    case K_PAGE: go(COVER); break;
    default:
        if (id >= K_PIN0 && id < K_PIN0 + 10 && !s_busy) {
            const size_t n = strlen(s_pin);
            if ((int)n >= digits()) break;
            s_error[0]   = 0;
            s_pin[n]     = '0' + id - K_PIN0;
            s_pin[n + 1] = 0;
            s_pip_at[n]  = t;
            if ((int)n == digits() - 1) submit_pin();
        }
    }
}

#define NAME_H 38
#define OPT_H  32
#define COVER_Y 76                           /* the lanes on the covers' page: from here, */
#define COVER_H 104                          /* so far to the line where nothing lifts it */
#define COMBO_X 76                           /* the combo's bar, */
#define COMBO_W 88                           /* from not there to all there */
static bool s_combo_drag;                    /* a finger has it */

/* A song's page is four bars, as big as the glass allows: nobody aims in a song.
 * A finger that slides on one, from wherever it is, moves it by as much; a tap
 * takes it away or brings it back. The covers' have their design at the right. */
#define BAR_Y   36
#define BAR_H   66
#define BAR_ROW 70                           /* from one to the next */
#define BAR_ART 176                          /* the design begins here, */
#define BAR_ART_W 56
#define BAR_PULL 180                         /* the way of a finger from 0 to 100 */
static int  s_bar = -1, s_bar_x, s_bar_from; /* under the finger: cover, lift, combo, judgement */
static bool s_bar_art, s_bar_moved;

static void bar_pick(int i) { if (i < 2) cover_tab(i); else s_text = i - 2; }
static bool bar_on(int i) { return i < 2 ? s_covs[i].on : s_through[i - 2] < 100; }
static int  bar_at(int i) { return i < 2 ? s_covs[i].at : 100 - s_through[i - 2]; }
static void bar_touch(bool down, int x, int y)
{
    if (down && !s_down) {
        const int i = (y - BAR_Y) / BAR_ROW;
        s_bar = -1;
        if (y < BAR_Y || i > 3) return;
        s_bar       = i;
        s_bar_art   = i < 2 && x >= BAR_ART - 2;
        s_bar_moved = false;
        s_bar_x     = x;
        s_bar_from  = bar_at(i);
        return;
    }
    if (s_bar < 0) return;
    bar_pick(s_bar);
    if (down) {
        if (!s_bar_moved && abs(x - s_bar_x) < 8) return;
        if (!s_bar_moved) {                  /* it begins where the finger is now, with no jump */
            s_bar_moved = true;
            s_bar_x     = x;
            if (s_bar < 2 && !s_covs[s_bar].on) { s_covs[s_bar].on = 1; s_cov_new = true; cover_row(); }
        }
        const int at = s_bar_from + (int)lroundf((x - s_bar_x) * 100.f / BAR_PULL);
        if (s_bar < 2) cover_at(at);
        else combo_at(100 - clampi((at + 2) / 5 * 5, 0, 100));
        return;
    }
    if (s_bar_moved) {
        if (s_bar >= 2 && !bar_on(s_bar) && s_bar_from > 0) s_through_was[s_text] = 100 - s_bar_from;     /* pulled away: back to what it was */
    } else if (s_bar_art) {
        cover_skin(1);
    } else if (s_bar < 2) {
        s_covs[s_bar].on = !s_covs[s_bar].on;
        s_cov_new = true;
        cover_at(s_covs[s_bar].at);
        cover_row();
    } else {
        combo_at(bar_on(s_bar) ? 100 : s_through_was[s_text]);
    }
    s_bar = -1;
}

void ui_touch(bool down, int x, int y)
{
    Wheel *w = S == NAME ? &w_name : S == OPTIONS ? &w_opt : nullptr;
    const int top = S == NAME ? 82 : 38, h = S == NAME ? 3 * NAME_H : 5 * OPT_H, pitch = S == NAME ? NAME_H : OPT_H;
    const int first = S == NAME ? 82 + NAME_H : 38 + 2 * OPT_H;       /* where the chosen row begins */
    int        n;
    const Key *k = keys(S, n);
    auto       under = [&](const Key &q) { return x >= q.r.x - 3 && x < q.r.x + q.r.w + 3 && y >= q.r.y - 2 && y < q.r.y + q.r.h + 2; };

    if (S == SONG || s_bar >= 0) bar_touch(down && S == SONG, x, y);
    if (S == SEARCH || s_end >= 0) find_touch(down && S == SEARCH, x, y);
    if (down && !s_down) {
        s_hit = true;
        s_key = K_NONE;
        s_rep = 0;
        for (int i = 0; i < n; i++) if (under(k[i])) s_key = k[i].id;
        if (w && y >= top && y < top + h) w->press(y);
        s_combo_drag = S == COVER && s_combo && !s_key && y >= 200 && y < 264;
        s_cov_drag = S == COVER && !s_combo && y >= COVER_Y && y < 200;      /* they can be pulled themselves, */
        if (s_cov_drag && s_covs[1].on && y >= COVER_Y + COVER_H * (100 - s_covs[1].at) / 100) cover_tab(1);     /* the one under the finger */
        else if (s_cov_drag && s_covs[0].on && y < COVER_Y + COVER_H * s_covs[0].at / 100) cover_tab(0);
        s_cov_y    = y;
        s_cov_from = s_covs[s_lift].at;
    }
    if (down && s_combo_drag) combo_at(100 - clampi((int)lroundf((x - COMBO_X) * 20.f / COMBO_W), 0, 20) * 5);
    if (!down) s_combo_drag = false;
    if (down && !s_down) {
    } else if (down && s_hit) {
        if (w && w->held) w->drag(y, pitch);
        if (s_cov_drag) cover_at(s_cov_from + (int)lroundf((s_lift ? s_cov_y - y : y - s_cov_y) * 100.f / COVER_H));
        if (s_key) {
            bool in = false;
            for (int i = 0; i < n; i++) in |= k[i].id == s_key && under(k[i]);
            if (!in) s_key = K_NONE;
        }
    } else if (!down && s_down) {
        const int key = s_hit ? s_key : K_NONE;
        s_key = K_NONE;
        if (w && w->held) w->release((int)floorf((float)(s_y - first) / pitch));
        if (s_hit) {
            if (key && s_rep < 24) press(key);
            else if (S == RIVALS && !key && wipe < 0) rival_tap(s_y);
            else if (S == CARD && s_y >= 278 && wipe < 0) go(RECENT);
        }
        s_hit = s_cov_drag = false;
    }
    s_down = down;
    if (down) { s_x = x; s_y = y; }
}

/* ---- the screens ------------------------------------------------------------------ */

/* Every tap of the finger and every card leaves a ring. */
static struct { int x, y, t; uint16_t c; } s_ring[4];
static void ring(int x, int y, uint16_t c)
{
    static int k;
    s_ring[k] = { x, y, 0, c };
    k = (k + 1) & 3;
}

static void heading(const char *title, const char *note, int id)
{
    gfx_id(id);
    gfx_text(HEAD20, title, 10, 200, 16, LEFT, WHITE, 32, t > 20 ? (int)((t - 20) % 260) * 4 - 30 : NO_SHINE);
    if (note) {
        gfx_text(BODY14, note, 120, 110, 16, RIGHT, CYAN);
    }
}

static void draw_card(int id)
{
    gfx_id(id);
    gfx_sprite(IMG_IDLE, 0, 0);
    /* the reader's field: rings that leave the pad, and a card held over it */
    for (int i = 0; i < 2; i++) {
        const int at = (int)((now + i * 60) % 120);
        gfx_id(id + 30 + i);
        gfx_ring(120, 176, 24 + at / 4, 2, CYAN, 26 - at * 26 / 120);
    }
    gfx_id(id + 32);
    gfx_sprite(IMG_CARD, 60, 66 + (int)lroundf(4 * sinf(now * .04f)));
    heading("TAP YOUR CARD", nullptr, id + 2);
    gfx_id(id + 5);
    gfx_text(BODY14, s_side == 2 ? "P2" : "P1", 180, 30, 16, RIGHT, CYAN);
    gfx_sprite(s_live ? IMG_LAMP : IMG_LAMP_OFF, 216, 9);
    if (s_uid[0]) {                          /* read, but nobody signed in */
        const int h = 4 + (int)(38 * ease(t / 14.f));
        gfx_id(id + 6);
        gfx_panel(20, 221 - h / 2, 200, h);
        if (h > 38) {
            gfx_text(HEAD16, s_name[0] ? s_name : "UNKNOWN CARD", 24, 192, 213, CENTRE, s_name[0] ? WHITE : YELLOW);
            gfx_text(BODY12, s_uid, 24, 192, 230, CENTRE, TEXTC);
        }
    }
    gfx_id(id + 10);
    gfx_wide(IMG_CAPSULE, 30, 254, 180);
    const bool idle = strcmp(s_status, "field on, no card") == 0 || strcmp(s_status, "waiting for a card") == 0;
    /* READY breathes */
    gfx_text(BODY14, s_trouble[0] ? s_trouble : idle ? "READY" : s_status, 40, 160, 265, CENTRE, s_trouble[0] ? RED : idle ? gfx_mix(rgb(0x1a6f96), rgb(0x7fe0ff), 16 + (int)(15.9f * sinf(now * .06f))) : CYAN);
    gfx_text(BODY12, "RECENT", 12, 60, 299, LEFT, DIM);
    char b[12];
    snprintf(b, sizeof b, "%d", s_count);
    gfx_text(HEAD16, b, 58, 30, 299, LEFT, CYAN);
    gfx_text(BODY12, s_nhist && !s_codes ? s_hist[0].uid : "", 84, 122, 299, RIGHT, TEXTC);
    gfx_sprite(IMG_UP, 212, 292 + (int)lroundf(1.6f * sinf(now * .08f)));
}

static void draw_recent(int id, bool live)
{
    char b[16];
    snprintf(b, sizeof b, s_count == 1 ? "1 CARD" : "%d CARDS", s_count);
    heading("RECENT", b, id + 1);
    const int dx = live ? slide(0) : 0;
    gfx_id(id + 4);
    gfx_panel(8 + dx, 40, 224, 172);
    if (!s_nhist) gfx_text(BODY14, "no card yet", 8 + dx, 224, 126, CENTRE, FAINT);
    for (int i = 0; i < s_nhist; i++) {
        const int x = 18 + (live ? slide(1 + i) : 0), y = 46 + i * 40;
        gfx_id(id + 6 + i * 3);
        gfx_text(BODY14, s_hist[i].uid, x, 204, y + 12, LEFT, i ? TEXTC : WHITE);
        gfx_text(BODY12, s_hist[i].kind, x, 204, y + 28, LEFT, DIM);
        if (i) gfx_rect(x, y, 204, 1, rgb(0x0e3148));
    }
}

static void draw_prompt(int id, bool live)
{
    heading("NEW CARD", nullptr, id + 1);
    const int dx = live ? slide(0) : 0;
    gfx_id(id + 4);
    gfx_panel(8 + dx, 42, 224, 156);
    gfx_sprite(IMG_CARD, 60 + dx, 52 + (int)lroundf(2.5f * sinf(now * .05f)));
    gfx_text(BODY16, s_uid, 14 + dx, 212, 146, CENTRE, WHITE);
    gfx_text(BODY14, "No profile on this card yet", 14 + dx, 212, 174, CENTRE, DIM);
}

static void draw_name(int id, bool live)
{
    char b[28];
    heading("ENTER YOUR NAME", nullptr, id + 1);
    const int dx = live ? slide(0) : 0, dx2 = live ? slide(1) : 0;
    const int shake = s_error_at < 20 ? (int)(sinf(s_error_at * 1.3f) * (20 - s_error_at) * .4f) : 0;
    const bool full = strlen(s_typed) >= 20;
    snprintf(b, sizeof b, "%s%s", s_typed, !full && (now / 24 & 1 || t - s_typed_at < 24) ? "_" : full ? "" : " ");
    gfx_id(id + 4);
    gfx_panel(8 + dx + shake, 38, 224, 38);
    gfx_text(strlen(s_typed) > 14 ? HEAD16 : HEAD20, b, 14 + dx + shake, 212, 57, CENTRE, gfx_mix(CYAN, 0xFFFF, live ? 24 - 2 * (t - s_typed_at) : 0));
    gfx_panel(8 + dx2, 82, 224, 3 * NAME_H);
    gfx_band(8 + dx2, 82 + NAME_H, 224, NAME_H);
    gfx_sprite(IMG_POINT, 80 + dx2, 134);
    const Rect o = gfx_clip({ (int16_t)(10 + dx2), 84, 220, 3 * NAME_H - 4 });
    for (int i = clampi((int)w_name.pos - 2, 0, w_name.n - 1); i < w_name.n && i < w_name.pos + 3; i++) {
        const float d = fabsf(i - w_name.pos);
        const int   y = 82 + NAME_H + NAME_H / 2 + (int)lroundf((i - w_name.pos) * NAME_H);
        char        c[2] = { CHARS[i], 0 };
        const bool  sp = CHARS[i] == ' ';
        gfx_id(id + 14 + i);
        gfx_text(sp ? HEAD16 : d < .5f ? HEAD28 : HEAD20, sp ? "SPACE" : c, 8 + dx2, 224, y, CENTRE, gfx_mix(WHITE, FAINT, (int)(d * 44)), clampi((int)(48 - d * 24), 0, 32));
    }
    gfx_unclip(o);
}

static void draw_pin(int id, bool live)
{
    heading(s_setting ? "CHOOSE A PIN" : "ENTER YOUR PIN", nullptr, id + 1);
    const int dx = live ? slide(0) : 0;
    const int shake = s_error_at < 24 ? (int)(sinf(s_error_at * 1.2f) * (24 - s_error_at) * .5f) : 0;
    gfx_id(id + 4);
    gfx_panel(8 + dx, 38, 224, 78);
    gfx_text(HEAD20, s_name, 14 + dx, 212, 54, CENTRE, CYAN);
    for (int i = 0; i < 4; i++) {
        const bool on = i < (int)strlen(s_pin);
        const int  age = on ? t - s_pip_at[i] : 99;
        /* a digit makes its record jump; while the PIN is looked at they run */
        const int  up = s_busy ? (int)lroundf(-3 * fmaxf(0, sinf(now * .25f - i * .8f))) : age < 10 ? (int)lroundf(-5 * sinf(age * .314f)) : 0;
        gfx_id(id + 6 + i);
        gfx_sprite(s_error[0] ? IMG_PIP_BAD : on ? IMG_PIP_ON : IMG_PIP_OFF, 52 + i * 36 + dx + shake, 67 + up);
    }
    gfx_id(id + 10);
    if (s_error[0] || s_trouble[0]) gfx_text(BODY14, s_trouble[0] ? s_trouble : s_error, 14 + dx, 212, 104, CENTRE, RED);
}

static void draw_code(int id, bool live)
{
    heading(s_first ? "THE CODE YOU SEE" : "PHONE CODE", nullptr, id + 1);
    const int dx = live ? slide(0) : 0;
    const int shake = s_error_at < 24 ? (int)(sinf(s_error_at * 1.2f) * (24 - s_error_at) * .5f) : 0;
    gfx_id(id + 4);
    gfx_panel(8 + dx, 38, 224, 78);
    gfx_text(BODY14, "FROM YOUR AUTHENTICATOR APP", 12 + dx, 216, 51, CENTRE, CYAN);
    for (int i = 0; i < 6; i++) {
        const bool on = i < (int)strlen(s_pin);
        const char one[2] = { on ? s_pin[i] : '-', 0 };
        const int  up = s_busy ? (int)lroundf(-3 * fmaxf(0, sinf(now * .25f - i * .8f))) : 0;
        gfx_id(id + 6 + i);
        gfx_text(HEAD28, one, 20 + i * 32 + (i > 2 ? 8 : 0) + dx + shake, 32, 78 + up, CENTRE, s_error[0] ? RED : on ? WHITE : FAINT);
    }
    gfx_id(id + 14);
    if (s_error[0] || s_trouble[0]) gfx_text(BODY14, s_trouble[0] ? s_trouble : s_error, 14 + dx, 212, 104, CENTRE, RED);
}

/* Black on white, with the white edge it needs, as large as the screen has room for. */
static void draw_picture(int id)
{
    heading("SCAN IT WITH THE APP", nullptr, id + 1);
    gfx_id(id + 4);
    gfx_rect(7, 34, 226, 226, 0xFFFF);
    gfx_id(id + 5);
    gfx_qr(s_qr, s_qr_serial, 7 + 20, 34 + 20, QR_SIDE, 5);
}

static void draw_session(int id, bool live)
{
    char b[48];
    heading("WELCOME", nullptr, id + 1);
    const int dx = live ? slide(0) : 0, dx2 = live ? slide(2) : 0;
    gfx_id(id + 4);
    gfx_sprite(IMG_PLATE, 8 + dx, 40);
    const Rect o = gfx_clip({ (int16_t)(10 + dx), 42, 220, 88 });
    gfx_record(204 + dx, 92, (int)(now * 1.4f));
    gfx_unclip(o);
    const size_t n = strlen(s_name);
    gfx_text(n > 14 ? HEAD16 : n > 10 ? HEAD20 : HEAD28, s_name, 20 + dx, 200, 83, LEFT, WHITE, 32, live && t > 16 && t < 80 ? (t - 16) * 5 : NO_SHINE);
    /* the count runs up */
    const int plays = live ? (int)(s_plays * ease((t - 14) / 40.f) + .5f) : s_plays;
    snprintf(b, sizeof b, plays == 1 ? "1 PLAY" : "%d PLAYS", plays);
    gfx_text(BODY14, b, 20 + dx, 120, 109, LEFT, CYAN);
    if (s_rank.mode[0]) {                    /* between the stripes and the record */
        points(b, sizeof b, s_rank.pts);
        gfx_id(id + 14);
        gfx_text(HEAD16, b, 98 + dx, 58, 57, RIGHT, rank_colour(s_rank.tier));
    }
    gfx_id(id + 16);
    gfx_panel(8 + dx2, 140, 224, 58);
    if (s_rank.plus > 0) {
        char d[16];
        points(d, sizeof d, s_rank.plus);
        snprintf(b, sizeof b, s_rank_up ? "RANK UP  +%s" : "RANK +%s", d);
        gfx_text(BODY14, b, 100 + dx2, 122, 154, RIGHT, s_rank_up ? rank_colour(s_rank.tier) : GREEN, 32, s_rank_up ? (int)(now % 120) * 3 : NO_SHINE);
    }
    gfx_text(BODY12, "LAST PLAY", 18 + dx2, 120, 154, LEFT, DIM);
    copy(b, s_last[0] ? s_last : "no plays recorded");
    if (live && t < 64) b[clampi((t - 20) * 3 / 4, 0, 39)] = 0;      /* written letter by letter */
    gfx_text(BODY16, b, 18 + dx2, 204, 177, LEFT, s_last[0] ? WHITE : FAINT);
}

static void draw_cards(int id, bool live)
{
    char b[24];
    const int dx = live ? slide(0) : 0, dx2 = live ? slide(2) : 0, n = s_cards < 0 ? 0 : s_cards;
    heading("CARDS", nullptr, id + 1);
    gfx_id(id + 4);
    gfx_panel(8 + dx, 40, 224, 84);
    gfx_text(HEAD20, s_name, 18 + dx, 204, 62, CENTRE, WHITE);
    snprintf(b, sizeof b, n == 1 ? "1 CARD ADDED" : n ? "%d CARDS ADDED" : "NO OTHER CARD", n);
    gfx_text(BODY16, b, 18 + dx, 204, 84, CENTRE, n ? CYAN : DIM);
    gfx_text(BODY12, s_code ? "AND A PHONE CODE" : "ALL WITH THE SAME PIN", 18 + dx, 204, 106, CENTRE, DIM);
    gfx_id(id + 12);
    gfx_panel(8 + dx2, 136, 224, 60);
    const char *say = s_adding && !s_cards_say[0] ? "TAP THE OTHER CARD" : s_cards_say[0] ? s_cards_say : s_sure ? s_code == 2 ? "ONLY THE PHONE CODE STAYS" : "ONLY THE FIRST CARD STAYS" : "A CARD, A PHONE, A CODE";
    gfx_text(gfx_text_width(HEAD16, say) > 204 ? BODY14 : HEAD16, say, 18 + dx2, 204, 166, CENTRE, s_adding ? gfx_mix(rgb(0x1a6f96), rgb(0x7fe0ff), 16 + (int)(15.9f * sinf(now * .09f))) : s_cards_say[0] ? WHITE : DIM);
}

static void draw_rank(int id, bool live)
{
    char b[24];
    const int dx = live ? slide(0) : 0, dx2 = live ? slide(2) : 0;
    const char *mode = s_rank.mode;
    for (int i = 0; i < (int)(sizeof MODES / sizeof *MODES); i++) if (strcmp(mode, MODES[i].file) == 0) mode = MODES[i].name;
    heading("RANK", mode, id + 1);
    const uint16_t c = rank_colour(s_rank.tier);
    gfx_id(id + 4);
    gfx_panel(8 + dx, 38, 224, 52);
    points(b, sizeof b, s_rank.pts);
    gfx_text(HEAD28, b, 18 + dx, 130, 58, LEFT, c, 32, live && s_rank.tier >= 8 && t > 30 ? (t - 30) % 200 * 4 : NO_SHINE);
    gfx_text(HEAD16, RANK_NAMES[clampi(s_rank.tier, 0, RANK_COLOURS - 1)], 122 + dx, 100, 52, RIGHT, c);
    if (s_rank.next) {
        char d[16];
        points(d, sizeof d, s_rank.next);
        snprintf(b, sizeof b, "NEXT %s", d);
        gfx_text(BODY12, b, 122 + dx, 100, 67, RIGHT, DIM);
    }
    gfx_rect(18 + dx, 79, 204, 4, rgb(0x0e3148));
    const int w = (int)(204 * clampi(s_rank.pct, 0, 100) / 100 * (live ? ease((t - 14) / 40.f) : 1.f));
    if (w > 0) gfx_rect(18 + dx, 79, w, 4, c);

    gfx_id(id + 14);
    gfx_panel(8 + dx2, RANK_Y - 1, 224, RANK_LINES * RANK_H + 2);
    const Rect o = gfx_clip({ (int16_t)(10 + dx2), RANK_Y, 220, RANK_LINES * RANK_H });
    const int half = s_rank_page / RANK_HALF, first = s_rank_page % RANK_HALF, count = rank_count(half), from = half ? s_rank.hot : 0;
    const int slip = live ? (int)((1 - ease(s_rank_at / 12.f)) * 90) * s_rank_dir : 0;
    if (!count) gfx_text(BODY14, s_rank.rows ? "none yet" : "clear a song to begin", 8 + dx2, 224, RANK_Y + RANK_LINES * RANK_H / 2, CENTRE, FAINT);
    for (int k = 0; k < RANK_LINES && first + k < count; k++) {
        static const char *const DIFF[4] = { "NM", "HD", "SHD", "EX" };
        const int i = from + first + k, x = 14 + dx2, y = RANK_Y + k * RANK_H + slip;
        gfx_id(id + 20 + k * 6);
        if (k) gfx_rect(x, y, 212, 1, rgb(0x0e3148));
        if (!(s_have >> i & 1)) { gfx_text(BODY14, "...", x, 100, y + 16, LEFT, FAINT); continue; }
        const UiRankRow &r = s_row[i];
        snprintf(b, sizeof b, "%d", first + k + 1);
        gfx_text(BODY12, b, x, 16, y + 16, LEFT, CYAN);
        const Rect p = gfx_clip({ (int16_t)(x + 19), (int16_t)y, 142, RANK_H });
        gfx_text(BODY14, r.song, x + 19, 300, y + 11, LEFT, WHITE);
        gfx_unclip(p);
        snprintf(b, sizeof b, "%s %d   %d.%02d%%", DIFF[r.diff & 3], r.level, r.ach / 100, r.ach % 100);
        gfx_text(BODY12, b, x + 19, 142, y + 24, LEFT, DIM);
        points(b, sizeof b, r.pts);
        gfx_text(HEAD16, b, x + 162, 50, y + 16, RIGHT, half ? TEXTC : YELLOW);
    }
    gfx_unclip(o);
}

static void draw_rivals(int id, bool live)
{
    char b[24];
    snprintf(b, sizeof b, s_riv_full ? "%d AT MOST" : "%d OF 3", s_riv_full ? RIVAL_MOST : clampi(s_rivals, 0, RIVAL_MOST));
    heading("RIVALS", nullptr, id + 1);
    gfx_id(id + 2);
    gfx_text(BODY16, b, 120, 110, 16, RIGHT, s_riv_full ? YELLOW : s_rivals > 0 ? CYAN : DIM);
    const int dx = live ? slide(0) : 0;
    gfx_id(id + 4);
    gfx_panel(8 + dx, RIVAL_Y - 1, 224, RIVAL_LINES * RIVAL_H + 2);
    if (s_players == 0) gfx_text(BODY14, "nobody else yet", 8 + dx, 224, RIVAL_Y + RIVAL_LINES * RIVAL_H / 2, CENTRE, FAINT);
    for (int k = 0; k < RIVAL_LINES && (s_players < 0 ? !k : s_riv_page + k < s_players); k++) {
        const auto &r = s_rival[k];
        const int   x = 14 + dx, y = RIVAL_Y + k * RIVAL_H;
        gfx_id(id + 10 + k * 6);
        if (r.here && (r.is || r.at < 12)) gfx_rect(10 + dx, y + 1, 220, RIVAL_H - 2, CYAN, r.at < 12 ? 16 - r.at : 5);
        gfx_id(id + 11 + k * 6);
        if (k) gfx_rect(x, y, 212, 1, rgb(0x0e3148));
        gfx_id(id + 12 + k * 6);
        gfx_text(r.here ? HEAD20 : BODY14, r.here ? r.name : "...", x + 4, 150, y + RIVAL_H / 2, LEFT, !r.here ? FAINT : r.is ? WHITE : TEXTC);
        if (r.here) gfx_text(BODY14, r.is ? "RIVAL" : "ADD", x + 140, 68, y + RIVAL_H / 2, RIGHT, r.is ? CYAN : DIM);
    }
}

static void draw_search(int id, bool live)
{
    char b[24];
    snprintf(b, sizeof b, s_found < 0 ? "CHOOSE A MODE" : !s_find_any ? "LAST PLAYED" : s_found == 1 ? "1 SONG" : s_found ? "%d SONGS" : "NO SONG", s_found);
    heading("SEARCH", nullptr, id + 1);
    gfx_id(id + 2);
    gfx_text(BODY16, b, 100, 130, 16, RIGHT, s_found > 0 && s_find_any ? CYAN : DIM);
    for (int i = 0; i < SEARCH_ROWS; i++) {
        const UiSearchRow &r = s_find[i];
        const int  dx = live ? slide(i) : 0;
        const bool all = r.max ? r.lo == 0 && r.hi == r.max : strcmp(r.text, "ANY") == 0;
        const uint16_t c = all ? DIM : WHITE;
        if (i < SEARCH_RANGES) {
            const int y = FIND_BAR_Y + i * FIND_BAR_H, x0 = find_x(r, r.lo) + dx, x1 = find_x(r, r.hi) + dx;
            gfx_id(id + 4 + i * 12);
            gfx_panel(8 + dx, y, 224, 48);
            gfx_text(BODY14, r.label, 18 + dx, 70, y + 13, LEFT, DIM);
            gfx_text(HEAD16, r.text, 80 + dx, 142, y + 13, RIGHT, c);
            gfx_rect(FIND_BAR_X + dx, y + 32, FIND_BAR_W, 4, rgb(0x0e3148));
            gfx_id(id + 9 + i * 12);
            if (x1 > x0) gfx_rect(x0, y + 32, x1 - x0, 4, all ? rgb(0x12659c) : CYAN);
            for (int e = 0; e < 2; e++) {
                const bool held = live && s_end == e && s_end_row == i;
                gfx_id(id + 10 + i * 12 + e);
                gfx_rect((e ? x1 : x0) - 5, y + 24, 10, 20, held ? WHITE : all ? rgb(0x2a7fb5) : CYAN);
            }
            continue;
        }
        const int   y = FIND_Y + (i - SEARCH_RANGES) * FIND_H, x = 64 + dx;
        const float u = live && s_find_row == i ? ease(s_find_at / 10.f) : 1;
        auto        font = [](const char *s) -> const Font & { return gfx_text_width(HEAD16, s) > 104 ? BODY14 : HEAD16; };
        gfx_id(id + 28 + (i - SEARCH_RANGES) * 8);
        gfx_panel(x, y, 112, 40);
        gfx_text(BODY12, r.label, x, 112, y + 10, CENTRE, DIM);
        const Rect o = gfx_clip({ (int16_t)(x + 2), (int16_t)(y + 16), 108, 22 });
        gfx_id(id + 30 + (i - SEARCH_RANGES) * 8);
        if (u < 1) gfx_text(font(s_find_old), s_find_old, x - (int)(u * 112) * s_find_way, 112, y + 27, CENTRE, DIM, 32 - (int)(u * 28));
        gfx_id(id + 31 + (i - SEARCH_RANGES) * 8);
        gfx_text(font(r.text), r.text, x + (int)((1 - u) * 112) * s_find_way, 112, y + 27, CENTRE, c);
        gfx_unclip(o);
    }
}

static void draw_options(int id, bool live)
{
    heading("OPTION", s_name, id + 1);
    const int dx = live ? slide(0) : 0, dx2 = live ? slide(3) : 0, mid = 38 + 2 * OPT_H + OPT_H / 2;
    gfx_id(id + 4);
    gfx_panel(8 + dx, 38, 224, 5 * OPT_H);
    gfx_band(8 + dx, 38 + 2 * OPT_H - 3, 224, 38);
    gfx_sprite(IMG_POINT, 18 + dx + (int)lroundf(1.5f * sinf(now * .12f)), mid - 5);
    Rect o = gfx_clip({ (int16_t)(10 + dx), 40, 220, 5 * OPT_H - 4 });
    for (int i = clampi((int)w_opt.pos - 3, 0, s_nopt); i < s_nopt && i < w_opt.pos + 4; i++) {
        const float d = fabsf(i - w_opt.pos);
        const int   y = mid + (int)lroundf((i - w_opt.pos) * OPT_H), a = clampi((int)(58 - d * 18), 0, 32);
        gfx_id(id + 10 + i * 2);
        gfx_text(d < .5f ? HEAD20 : BODY14, s_opt[i].label, 34 + dx, 190, y, LEFT, gfx_mix(WHITE, DIM, (int)(d * 50)), a);
        if (d >= .5f) gfx_text(BODY12, s_opt[i].value, 128 + dx, 94, y, RIGHT, FAINT, a);
    }
    gfx_unclip(o);
    gfx_id(id + 60);
    gfx_panel(66 + dx2, 206, 108, 54);
    if (s_nopt && !s_opt[w_opt.at()].page) {
        o = gfx_clip({ (int16_t)(68 + dx2), 208, 104, 50 });
        const float u = ease(s_step_at / 12.f);
        const char *v = s_opt[w_opt.at()].value;
        auto        font = [](const char *s) -> const Font & { return gfx_text_width(HEAD20, s) > 100 ? HEAD16 : HEAD20; };
        if (u < 1) gfx_text(font(s_old_value), s_old_value, 68 + dx2 - (int)(u * 106) * s_step_dir, 104, 233, CENTRE, CYAN, 32 - (int)(u * 28));
        gfx_id(id + 62);
        gfx_text(font(v), v, 68 + dx2 + (int)((1 - u) * 106) * s_step_dir, 104, 233, CENTRE, CYAN);
        gfx_unclip(o);
    }
}

/* The lanes of the cover's page: a turntable, five keys and a pedal, and a few beats that go round. */
static const struct { uint8_t x, w, kind; } LANES[] = { { 0, 44, 0 }, { 44, 28, 1 }, { 72, 24, 2 }, { 96, 28, 1 }, { 124, 24, 2 }, { 148, 28, 1 }, { 176, 44, 3 } };
static const struct { uint8_t t, lane; } BEATS[] = { { 0, 1 }, { 10, 2 }, { 20, 3 }, { 30, 4 }, { 40, 5 }, { 40, 0 }, { 60, 1 }, { 60, 5 }, { 80, 3 }, { 80, 6 }, { 100, 2 }, { 100, 4 }, { 120, 0 }, { 120, 3 }, { 130, 4 }, { 140, 5 }, { 150, 2 } };
#define ROUND 160

static void draw_lanes(int id, int x, int top, int line)
{
    static const uint16_t KIND[] = { rgb(0xff5a6a), rgb(0xf2fbff), rgb(0x35a8ff), rgb(0xffd21a) };
    const int at = (int)(now % ROUND);

    gfx_id(id);
    gfx_panel(8 + x, top, 224, 202 - top);
    x   += 10;
    top += 2;
    const Rect o = gfx_clip({ (int16_t)x, (int16_t)top, 220, (int16_t)(200 - top) });
    gfx_rect(x, top, 220, 200 - top, rgb(0x03060a));
    for (const auto &l : LANES) if (l.x) gfx_rect(x + l.x, top, 1, line - top, rgb(0x16242f));
    gfx_rect(x, line - 2, 220, 4, RED);
    int k = 0;
    for (const auto &b : BEATS) {
        const auto &l = LANES[b.lane];
        const int   to = (b.t - at + ROUND) % ROUND;
        gfx_id(id + 20 + k++);
        if (to < 90) gfx_rect(x + l.x + 2, line - to * 2 - 4, l.w - 3, 8, KIND[l.kind]);
    }
    gfx_unclip(o);
}

static void draw_cover(int id, bool live)
{
    char b[24];
    const UiCover &c = s_covs[s_lift];
    const int dx = live ? slide(0) : 0, dx2 = live ? slide(2) : 0, x = 10 + dx, foot = COVER_Y + COVER_H;
    const int line = foot - (s_covs[1].on ? (s_covs[1].at * COVER_H + 50) / 100 : 0);

    heading(s_combo ? s_text ? "JUDGEMENT" : "COMBO" : "LANE COVER", s_side == 2 ? "PLAYER 2" : "PLAYER 1", id + 1);
    draw_lanes(id + 180, dx, COVER_Y - 2, line);
    /* the lift first; the one the page is not at shows only when it is on */
    for (int k = 1; k >= 0; k--) {
        const UiCover &q = s_covs[k];
        if (!q.on && (s_combo || k != s_lift)) continue;
        const int   h = (q.at * COVER_H + 50) / 100, a = q.on ? 32 : 7;
        const int   y = k ? foot - h + 4 : COVER_Y + h - COVER_ART[0][0]->h;
        const float u = k == s_lift ? ease(s_cov_t / 12.f) : 1;
        const Rect  o = gfx_clip({ (int16_t)x, (int16_t)(k ? y : COVER_Y), 220, (int16_t)(k ? 200 - y : h) });
        gfx_id(id + 250 + k * 2);
        if (live && u < 1) gfx_sprite(*COVER_ART[k][s_cov_was], x - (int)(u * 220) * s_cov_dir, y, a);
        gfx_id(id + 251 + k * 2);
        gfx_sprite(*COVER_ART[k][q.skin], x + (live ? (int)((1 - u) * 220) * s_cov_dir : 0), y, a);
        gfx_unclip(o);
    }
    if (s_combo) {
        const int through = s_through[s_text], a = (100 - s_through[0]) * 32 / 100, j = (100 - s_through[1]) * 32 / 100;
        gfx_id(id + 256);
        if (a) gfx_text(HEAD16, "COMBO", x, 220, COVER_Y + 24, CENTRE, YELLOW, a);
        gfx_id(id + 257);
        if (a) gfx_text(HEAD28, "128", x, 220, COVER_Y + 48, CENTRE, WHITE, a);
        gfx_id(id + 258);
        if (j) gfx_text(HEAD20, "KOOL", x, 220, COVER_Y + 78, CENTRE, CYAN, j);
        gfx_id(id + 60);
        gfx_panel(66 + dx2, 206, 108, 54);
        snprintf(b, sizeof b, through < 100 ? "%d%%" : "HIDDEN", 100 - through);
        gfx_text(HEAD16, b, 68 + dx2, 104, 223, CENTRE, through < 100 ? CYAN : DIM);
        const int w = (100 - through) * COMBO_W / 100;
        gfx_rect(COMBO_X + dx2, 242, COMBO_W, 6, rgb(0x16242f));
        if (w) gfx_rect(COMBO_X + dx2, 242, w, 6, CYAN);
        gfx_rect(COMBO_X + dx2 + w - 2, 238, 4, 14, WHITE);
        return;
    }
    gfx_id(id + 60);
    gfx_panel(66 + dx2, 206, 108, 54);
    gfx_text(HEAD16, COVER_NAMES[c.skin], 68 + dx2, 104, 225, CENTRE, CYAN);
    snprintf(b, sizeof b, c.on ? "%d%%" : "%d%%  HIDDEN", c.at);
    gfx_text(BODY14, b, 68 + dx2, 104, 246, CENTRE, c.on ? WHITE : DIM);
}

static void draw_song(int id, bool live)
{
    static const char *const NAMES[4] = { "COVER", "LIFT", "COMBO", "JUDGE" };
    char b[16];

    snprintf(b, sizeof b, "GREEN %d", s_green);
    const Rect o = gfx_clip({ 0, 0, 136, 34 });
    heading(s_song, nullptr, id + 1);
    gfx_unclip(o);
    gfx_id(id + 2);
    gfx_text(BODY14, s_green ? b : s_side == 2 ? "PLAYER 2" : "PLAYER 1", 136, 94, 16, RIGHT, CYAN);
    for (int i = 0; i < 4; i++) {
        const int  dx = live ? slide(i) : 0, x = 8 + dx, y = BAR_Y + i * BAR_ROW, w = i < 2 ? BAR_ART - 12 : 224;
        const bool on = bar_on(i), held = live && s_bar == i && s_down;
        const int  full = bar_at(i) * (w - 4) / 100;
        gfx_id(id + 10 + i * 10);
        gfx_panel(x, y, w, BAR_H);
        gfx_id(id + 11 + i * 10);
        if (full) gfx_rect(x + 2, y + 2, full, BAR_H - 4, on ? held && !s_bar_art ? rgb(0x1f8fd0) : rgb(0x12659c) : rgb(0x16242f));
        gfx_id(id + 12 + i * 10);
        gfx_rect(x + 2 + (full > 4 ? full - 4 : 0), y + 2, 4, BAR_H - 4, on ? CYAN : DIM);
        gfx_id(id + 13 + i * 10);
        gfx_text(HEAD20, NAMES[i], x + 12, 90, y + BAR_H / 2, LEFT, on ? WHITE : DIM);
        if (on) snprintf(b, sizeof b, "%d%%", bar_at(i));
        gfx_id(id + 14 + i * 10);
        gfx_text(on ? HEAD28 : HEAD20, on ? b : "OFF", x + w - 84, 74, y + BAR_H / 2, RIGHT, on ? WHITE : DIM);
        if (i > 1) continue;
        /* the design, a slice of it: another at a tap */
        const Sprite &art = *COVER_ART[i][s_covs[i].skin];
        const int     ax  = BAR_ART + dx;
        gfx_id(id + 15 + i * 10);
        gfx_panel(ax, y, BAR_ART_W, BAR_H);
        const Rect c = gfx_clip({ (int16_t)(ax + 2), (int16_t)(y + 2), BAR_ART_W - 4, BAR_H - 4 });
        gfx_id(id + 16 + i * 10);
        gfx_sprite(art, ax + BAR_ART_W / 2 - 110, i ? y + 2 : y + BAR_H - 2 - art.h, held && s_bar_art ? 16 : 32);
        gfx_unclip(c);
    }
}

static void draw(Screen s, bool live)
{
    const int id = (live ? 0 : 400) + 20;
    gfx_id(id);
    if (s != CARD) gfx_sprite(IMG_MENU, 0, 0);
    switch (s) {
    case CARD: draw_card(id); break;
    case RECENT: draw_recent(id, live); break;
    case PROMPT: draw_prompt(id, live); break;
    case NAME: draw_name(id, live); break;
    case PIN: draw_pin(id, live); break;
    case SESSION: draw_session(id, live); break;
    case OPTIONS: draw_options(id, live); break;
    case SONG: draw_song(id, live); break;
    case COVER: draw_cover(id, live); break;
    case RANK: draw_rank(id, live); break;
    case RIVALS: draw_rivals(id, live); break;
    case CARDS: draw_cards(id, live); break;
    case CODE: draw_code(id, live); break;
    case PICTURE: draw_picture(id); break;
    case SEARCH: draw_search(id, live); break;
    }
    draw_keys(s, id + 100, live);
}

static bool repeats(int k) { return k == K_UP || k == K_DOWN || k == K_LEFT || k == K_RIGHT || k == K_CUP || k == K_CDOWN || k == K_RUP || k == K_RDOWN || (k >= K_SL && k < K_SL + 6); }

void ui_frame(void)
{
    now++;
    t++;
    s_error_at++;
    s_step_at++;
    for (auto &g : s_glow) if (g) g--;
    /* A card nobody goes on with: after a minute the next one can be read. */
    s_alone = s_down ? 0 : s_alone + 1;
    if (s_alone > 3600 && (S == PIN || S == PROMPT || S == NAME)) press(K_PINCANCEL);
    if (s_alone > 3600 && S == CODE && !s_first) press(K_CODEBACK);
    if (s_down && s_key) {
        /* An arrow held down goes on by itself. */
        if (++s_rep >= 24 && s_rep % 6 == 0 && repeats(s_key)) press(s_key);
        else if (s_rep >= 24 && !repeats(s_key)) s_rep = 23;
    }
    w_name.tick();
    w_opt.tick();
    s_cov_t++;
    cover_tell();
    rank_ask();
    rivals_ask();
    s_find_at++;
    find_tell();

    gfx_begin();
    /* The new screen comes down over the old one behind a bright line. */
    const int line = wipe < 0 ? GH : (int)(GH * (wipe + 1) / WIPE);
    Rect o = gfx_clip({ 0, 0, GW, (int16_t)line });
    draw(S, true);
    gfx_unclip(o);
    if (wipe >= 0) {
        o = gfx_clip({ 0, (int16_t)line, GW, (int16_t)(GH - line) });
        draw(was, false);
        gfx_unclip(o);
        gfx_id(900);
        gfx_rect(0, line - 2, GW, 2, rgb(0x9fe8ff));
        if (++wipe == WIPE) wipe = -1;
    }
    for (int i = 0; i < 4; i++) {
        auto &r = s_ring[i];
        gfx_id(910 + i);
        if (r.c && r.t < 20) { gfx_ring(r.x, r.y, 6 + (int)(ease(r.t / 20.f) * 40), 3, r.c, 32 - r.t * 3 / 2); r.t++; }
    }
}

/* ---- what the reader and the game say ------------------------------------------------ */

void ui_init(const UiHost &h)
{
    H = h;
    w_name.n = sizeof CHARS - 1;
}

void ui_trouble(const char *s) { copy(s_trouble, s); }
void ui_status(const char *s, bool live) { copy(s_status, s); s_live = live; }

void ui_card(const char *uid, const char *kind, const char *name)
{
    copy(s_uid, uid); copy(s_kind, kind); copy(s_name, name);
    memmove(&s_hist[1], &s_hist[0], sizeof s_hist - sizeof s_hist[0]);
    copy(s_hist[0].uid, uid); copy(s_hist[0].kind, kind);
    if (s_nhist < 4) s_nhist++;
    s_count++;
    s_live = true;
    s_pin[0] = s_error[0] = 0;
    s_setting = s_busy = false;
    ring(120, 150, name[0] ? CYAN : YELLOW);
    s_alone = 0;
    go(name[0] ? PIN : PROMPT);
}

void ui_known(const char *name)
{
    const bool making = S == PROMPT || S == NAME || (S == PIN && s_setting);

    if (!making && S != PIN) return;
    copy(s_name, name);
    if (!making) return;
    s_pin[0] = s_error[0] = s_typed[0] = 0;
    s_setting = s_busy = false;
    s_alone = 0;
    go(PIN);
}

void ui_pin_bad(const char *s)
{
    copy(s_error, s);
    s_error_at = 0;
    s_pin[0]   = 0;
    s_busy     = false;
}

void ui_pin_locked(void)
{
    copy(s_status, "too many attempts");
    s_pin[0] = s_error[0] = 0;
    s_busy = false;
    home();
}

void ui_session(const char *name, int plays, const char *last)
{
    copy(s_name, name); copy(s_last, last);
    s_plays = plays;
    s_busy  = false;
    s_pin[0] = s_typed[0] = 0;
    s_in = true;
    s_finds = false;                         /* the game says so, if it has one */
    s_cards = s_rivals = -1;
    s_code = 0;
    ring(120, 81, GREEN);
    home();
}

void ui_cards(int added, const char *text, bool waiting)
{
    if (added >= 0) s_cards = added;
    if (S != CARDS) return;
    s_adding = s_adding && waiting;
    copy(s_cards_say, text ? text : "");
}

void ui_rivals(int mine, int all)
{
    s_rivals = clampi(mine, 0, RIVAL_MOST);
    if (all >= 0) s_players = all;
}
void ui_rival_row(int at, const char *who, const char *name, bool is)
{
    const int k = at - s_riv_page;
    if (k < 0 || k >= RIVAL_LINES) return;
    copy(s_rival[k].who, who);
    copy(s_rival[k].name, name);
    s_rival[k].is   = is;
    s_rival[k].here = true;
}

void ui_code_on(void) { s_codes = true; }
void ui_code_has(int code) { s_code = code; }
void ui_code_picture(const char *uri)
{
    if (!s_in || (S != CARDS && S != SESSION)) return;
    if (!qr_make(uri, s_qr)) { ui_code_say("NOT POSSIBLE"); return; }
    s_qr_serial = (s_qr_serial + 1) & 1023;
    go(PICTURE);
}
void ui_code_say(const char *s)
{
    if (S == CODE) ui_pin_bad(s);
    else if (S == CARDS) copy(s_cards_say, s);
}
void ui_code_done(const char *s)
{
    s_busy = false;
    if (S != CODE && S != PICTURE) return;
    s_pin[0] = s_error[0] = 0;
    s_sure = false;
    copy(s_cards_say, s);
    go(CARDS);
}

void ui_last(const char *last) { copy(s_last, last); }

void ui_options(const UiOption *o, int n)
{
    s_nopt = n > 20 ? 20 : n;
    if (S == OPTIONS && strcmp(s_old_value, o[w_opt.at()].value) != 0 && s_old_value[0]) s_step_at = 0;
    memcpy(s_opt, o, s_nopt * sizeof *o);
    w_opt.n = s_nopt ? s_nopt : 1;
    cover_row();
}

void ui_signed_out(void)
{
    s_uid[0] = s_name[0] = s_last[0] = 0;
    copy(s_status, "signed out");
    s_in = false;
    s_rank = {};
    s_have = 0;
    s_rank_up = false;
    s_finds = false;
    s_end = s_find_new = -1;
    s_cards = s_rivals = -1;
    s_code = 0;
    s_adding = s_busy = false;
    if (S == RANK || S == RIVALS || S == SEARCH || S == CARDS || S == CODE || S == PICTURE) go(CARD);
    if (s_playing && S == SONG) return;      /* the song goes on, and its covers */
    s_through_was[0] = s_through_was[1] = 0;
    s_combo = false;
    ui_cover(COVERS_FIRST, 0, 0);                   /* the next player's is their own */
    go(CARD);
}

void ui_side(int side) { s_side = side == 2 ? 2 : 1; }

void ui_song(bool on, const char *song)
{
    s_playing = on;
    if (!on) {
        s_green = 0;
        s_bar   = -1;
        if (S == SONG) home();
        return;
    }
    if (!song) return;
    copy(s_song, song);
    if (S == OPTIONS || S == COVER) H.options_done();
    if (S != PROMPT && S != NAME && S != PIN) go(SONG);
}

void ui_cover(const UiCover *two, int combo, int judge)
{
    s_through[0] = clampi(combo, 0, 100);
    s_through[1] = clampi(judge, 0, 100);
    for (int k = 0; k < 2; k++) s_covs[k] = { two[k].on != 0, clampi(two[k].skin, 0, COVERS - 1), clampi(two[k].at, COVER_MIN, COVER_MAX) };
    s_cov_new = false;
    cover_row();
}

/* The rows are asked for again: any of them may be another. */
void ui_rank(const UiRank &r)
{
    s_rank_up   = r.plus > 0 && s_rank.mode[0] && strcmp(r.mode, s_rank.mode) == 0 && r.tier > s_rank.tier;
    s_rank      = r;
    s_rank.rows = clampi(r.rows, 0, RANK_ROWS);
    s_rank.hot  = clampi(r.hot, 0, s_rank.rows);
    s_have      = 0;
    s_rank_wait = 0;
    if (S == RANK) s_rank_page = s_rank_page / RANK_HALF * RANK_HALF;
}

void ui_rank_row(int at, const UiRankRow &r)
{
    if (at < 0 || at >= s_rank.rows) return;
    s_row[at] = r;
    s_have   |= 1ull << at;
    if (s_rank_wait > 4) s_rank_wait = 4;    /* the ones after these */
}

void ui_search(int found, bool any)
{
    s_finds    = true;
    s_found    = found < 0 ? -1 : found;
    s_find_any = any;
}

void ui_search_row(int at, const UiSearchRow &r)
{
    if (at < 0 || at >= SEARCH_ROWS) return;
    UiSearchRow &q = s_find[at];
    const int lo = q.lo, hi = q.hi;
    if (at == s_find_row && S == SEARCH && s_find_way && strcmp(q.text, r.text) != 0) { s_find_at = 0; copy(s_find_old, q.text); }
    q     = r;
    q.max = at < SEARCH_RANGES ? clampi(r.max, 0, 1000) : 0;
    q.hi  = clampi(r.hi, 0, q.max);
    q.lo  = clampi(r.lo, 0, q.hi);
    if (s_find_mine && at == s_end_row && hi <= q.max) { q.lo = lo; q.hi = hi; }     /* it is behind the finger */
}

void ui_green(int number) { s_green = clampi(number, 0, 99999); }

int ui_page(void) { return S; }

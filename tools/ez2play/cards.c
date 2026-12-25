/* ez2play/cards.c - a player's card: their options brought to a credit, and
 * kept after it.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * ez2/cardprofile.h says what is kept and where; ez2reader (tools/ez2reader.c)
 * is the wire to the reader. Here is WHEN:
 *
 *   - lines are read once a frame of a menu (frame_pace), never in a song;
 *   - a card's options are put in place ONCE a credit, on the way into a
 *     select: what the player then changes is theirs, as without a card;
 *   - they are taken back, and the file written, as each stage ends;
 *   - the credit's end signs the card out. So does a minute on the title with
 *     nobody starting.
 *
 * With no card nothing here does anything: the credit starts from the game's
 * defaults, as the cabinet's does. One card, player one's: a second reader is
 * for later. Never in faithful mode. */
#include "ez2play.h"

#include "../../ez2/cardprofile.h"
#include "../../ez2/cfgdir.h"

#define TOAST_FRAMES 200
#define TITLE_WAIT_MS 60000.0

static struct {
    int           on;                   /* a reader, or the key that stands for one */
    int           fake;
    int           in;                   /* somebody is signed in */
    int           credit;               /* past the title */
    int           opts_done, done;      /* this credit has the options (the
                                         * course select's half first) */
    double        since;
    const char   *root;
    char          uid[64], path[2048];
    ez2_card      card;
    ez2_card_opts opts;                 /* as the reader has them */
    EzTexture    *toast;
    int           toast_w, toast_left;
    EzTexture    *seat;                 /* the name in the seat plate's place */
    char          seat_name[EZ2_RANK_NAME + 1];
    int           seat_cv2;
    EzSound      *snd;
    int           snd_tried;
} C;

/* ---- what the player sees ---------------------------------------------------- */

#define TOAST_H   26                    /* design pixels */
#define TOAST_MAX 300
#define TOAST_UP  4                     /* its picture's size against them */

static void toast(const char *text)
{
    static unsigned char rgb[TOAST_MAX * TOAST_UP * TOAST_H * TOAST_UP * 3];
    static unsigned char rgba[TOAST_MAX * TOAST_UP * TOAST_H * TOAST_UP * 4];
    const int w = TOAST_MAX * TOAST_UP, h = TOAST_H * TOAST_UP;
    char font[1024];
    int i, x, right = 0;

    if (C.toast)
        ezTextureFree(C.toast);
    C.toast = 0;
    memset(rgb, 0, sizeof rgb);
    if (!ez2_ttf_find(font, sizeof font) ||
        !ez2_ttf_render_box(font, text, rgb, w, h, 0, 18 * TOAST_UP, 10.0f * TOAST_UP, 2, w))
        return;
    for (i = 0; i < w * h; i++) {
        rgba[i * 4 + 0] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = 0xff;
        rgba[i * 4 + 3] = rgb[i * 3];
        x = i % w;
        if (rgb[i * 3] && x > right)
            right = x;
    }
    C.toast = ezTextureFromPixels(rgba, w, h);
    C.toast_w = right / TOAST_UP + 1;
    C.toast_left = TOAST_FRAMES;
}

static void toast_draw(void)
{
    int src, dst, cw = 640, ch = 480, box;
    float a, x;
    unsigned k;

    if (!C.toast || C.toast_left <= 0 || (g_screen && strcmp(g_screen, "play") == 0))
        return;
    C.toast_left--;
    a = C.toast_left < 20 ? (float)C.toast_left / 20.0f
      : C.toast_left > TOAST_FRAMES - 10 ? (float)(TOAST_FRAMES - C.toast_left) / 10.0f : 1.0f;
    k = (unsigned)(a * 255.0f);
    ezGetBlend(&src, &dst);
    ezPushAnchor(EZ_ANCHOR_CANVAS);
    ezGetCanvas(&cw, &ch);
    box = C.toast_w + 28;
    x = (float)(cw - box) * 0.5f;
    ezSetCombiner(0);
    ezSetBlend(5, 6);
    ezBindTexture(0, 0);
    ezDrawRect(x, 6.0f, x + (float)box, 6.0f + TOAST_H, (k * 200 / 255) << 24 | 0x000a14);
    ezDrawRect(x, 5.0f + TOAST_H, x + (float)box, 6.0f + TOAST_H, k << 24 | 0x00bdff);
    ezBindTexture(0, C.toast);
    ezDrawTex(C.toast, x + 14.0f, 6.0f, (float)TOAST_MAX, (float)TOAST_H, k << 24 | 0xffffff);
    ezBindTexture(0, 0);
    ezPopAnchor();
    ezSetBlend(src, dst);
}

/* THE SEAT PLATE. The game writes PLAYER 1 at the bottom left of its menus; with
 * a card it is the player's name, in the same place and height and lettered the
 * same way: white in a black outline, or CV2Mix's white in a pink glow. */
#define SEAT_W    128                   /* design pixels, from the lettering's left */
#define SEAT_H    32
#define SEAT_UP   4
#define SEAT_PAD  4                     /* room for the outline */
#define SEAT_NEAR 3                     /* how far the outline or glow reaches */

static float seat_step(float d, float at)      /* 1 inside `at`, 0 a pixel beyond */
{
    float v = (at - d) * SEAT_UP + 0.5f;

    return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
}

static void seat_make(const char *name, int cv2)
{
    enum { W = SEAT_W * SEAT_UP, H = SEAT_H * SEAT_UP, R = SEAT_NEAR * SEAT_UP };
    static unsigned char rgb[W * H * 3], rgba[W * H * 4];
    static float across[W * H];         /* squared distance to ink on the row */
    char font[1024];
    int x, y, k;

    if (C.seat)
        ezTextureFree(C.seat);
    C.seat = 0;
    snprintf(C.seat_name, sizeof C.seat_name, "%s", name);
    C.seat_cv2 = cv2;
    memset(rgb, 0, sizeof rgb);
    if (!ez2_ttf_find(font, sizeof font) ||
        !ez2_ttf_render_box(font, name, rgb, W, H, SEAT_PAD * SEAT_UP,
                            (int)(21.6f * SEAT_UP), (cv2 ? 10.0f : 11.5f) * SEAT_UP, 2,
                            (SEAT_W - 2 * SEAT_PAD) * SEAT_UP))
        return;
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++) {
            float best = 1e6f;

            for (k = -R; k <= R; k++)
                if (x + k >= 0 && x + k < W && rgb[(y * W + x + k) * 3] > 127 &&
                    (float)(k * k) < best)
                    best = (float)(k * k);
            across[y * W + x] = best;
        }
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++) {
            float ink = rgb[(y * W + x) * 3] / 255.0f, best = 1e6f, d, a, glow;
            unsigned char *p = rgba + (y * W + x) * 4;

            for (k = -R; k <= R; k++)
                if (y + k >= 0 && y + k < H && across[(y + k) * W + x] + (float)(k * k) < best)
                    best = across[(y + k) * W + x] + (float)(k * k);
            d = sqrtf(best) / SEAT_UP;
            glow = cv2 && d < 2.5f ? 1.0f - d / 2.5f : 0.0f;
            a = cv2 ? glow : seat_step(d, 1.2f);
            p[0] = (unsigned char)(cv2 ? 255.0f : 255.0f * ink);
            p[1] = (unsigned char)(cv2 ? 70.0f + 185.0f * ink : 255.0f * ink);
            p[2] = (unsigned char)(cv2 ? 225.0f + 30.0f * ink : 255.0f * ink);
            p[3] = (unsigned char)(255.0f * (a > ink ? a : ink));
        }
    C.seat = ezTextureFromPixels(rgba, W, H);
}

/* 1 = drawn: the plate must not be. */
int cards_seat_draw(int cv2)
{
    int src, dst;
    float x = cv2 ? 22.5f : 17.0f, y = cv2 ? 447.5f : 445.5f;      /* its first letter's */

    cv2 = cv2 != 0;
    if (!C.in || !C.card.name[0])
        return 0;
    if (cv2 != C.seat_cv2 || strcmp(C.seat_name, C.card.name) != 0)
        seat_make(C.card.name, cv2);
    if (!C.seat)
        return 0;
    ezGetBlend(&src, &dst);
    ezSetCombiner(0);
    ezSetBlend(5, 6);
    ezBindTexture(0, C.seat);
    ezDrawTex(C.seat, x - SEAT_PAD, y, (float)SEAT_W, (float)SEAT_H, 0xffffffff);
    ezBindTexture(0, 0);
    ezSetBlend(src, dst);
    return 1;
}

static void chime(void)
{
    if (!C.snd_tried) {
        char at[2048];

        C.snd_tried = 1;
        if (C.root && ez2_vfs_resolve(C.root, "system\\ModeSelect\\NoticeTap.ssf", at, sizeof at))
            C.snd = ezSoundLoad(at);
    }
    if (C.snd) {
        ezSoundStop(C.snd);
        ezSoundPlay(C.snd, 0);
    }
}

/* ---- the reader's lines ------------------------------------------------------- */

static void send(size_t n, const char *line)
{
    if (n)
        ezPluginSend(line);
}

static void save_card(void)
{
    if (!C.path[0])
        return;
    if (!ez2_vfs_makedirs(C.path) || !ez2_card_save(C.path, &C.card))
        fprintf(stderr, "card: the settings could not be saved (%s)\n", C.path);
}

static void sign_out(int tell)
{
    char line[EZ2_CARD_LINE + 1];

    if (!C.in)
        return;
    if (tell)
        send(ez2_card_msg_signout(line, sizeof line), line);
    C.in = 0;
    puts("card: signed out");
}

static void sign_in(const ez2_card_event *e)
{
    char leaf[64], sub[80], text[64], line[EZ2_CARD_LINE + 1];
    int known;

    if (C.in && strcmp(C.uid, e->uid) == 0)
        return;
    if (!ez2_card_leaf(e->uid, leaf, sizeof leaf))
        return;
    snprintf(sub, sizeof sub, "cards/%s", leaf);
    if (!ez2_cfgfile(sub, C.path, sizeof C.path))
        C.path[0] = 0;
    snprintf(C.uid, sizeof C.uid, "%s", e->uid);
    known = ez2_card_load(C.path, &C.card);
    C.opts = e->opts;
    ez2_card_take(&C.card, &C.opts);
    if (!C.card.name[0])
        ez2_card_name(e->name, C.card.name);
    C.in = 1;
    C.opts_done = C.done = 0;
    C.since = ezTimeMsF();
    if (C.card.name[0])
        snprintf(text, sizeof text, "WELCOME %s%s", known ? "BACK " : "", C.card.name);
    else
        snprintf(text, sizeof text, known ? "CARD READ" : "NEW CARD");
    printf("card: %s signed in (%s)\n", known ? "a known card" : "a new card", sub);
    send(ez2_card_msg_text(line, sizeof line, "accepted", text), line);
    toast(text);
    chime();
}

void cards_open(const char *root, int fake)
{
    memset(&C, 0, sizeof C);
    if (ez2_faithful())
        return;
    C.fake = fake;
    C.root = root;
    C.on = 1;
    ezCardKeyArm(fake);
    ezOverlayHook(toast_draw);
}

void cards_close(void)
{
    if (!C.on)
        return;
    sign_out(1);
    ezOverlayHook(0);
    ezCardKeyArm(0);
    if (C.toast)
        ezTextureFree(C.toast);
    if (C.seat)
        ezTextureFree(C.seat);
    if (C.snd)
        ezSoundFree(C.snd);
    memset(&C, 0, sizeof C);
}

void cards_tick(void)
{
    char line[2048];
    int guard = 0;

    if (!C.on) {
        /* read all the same, or a program that talks fills its pipe */
        while (guard++ < 16 && ezPluginRead(line, sizeof line))
            ;
        return;
    }
    while (guard++ < 16 && ezPluginRead(line, sizeof line)) {
        ez2_card_event e;

        if (!ez2_card_event_parse(line, &e))
            continue;
        if (e.what == EZ2_CARD_SIGNIN) {
            sign_in(&e);
        } else if (C.in && strcmp(C.uid, e.uid) == 0) {
            if (e.what == EZ2_CARD_SIGNOUT) {
                sign_out(0);
            } else if (e.opts.have) {
                /* changed on the reader's screen: at the next select */
                C.opts = e.opts;
                ez2_card_take(&C.card, &C.opts);
                C.opts_done = C.done = 0;
            }
        }
    }
    while (C.fake && ezCardKeyTake()) {
        if (C.in) {
            sign_out(1);
            toast("CARD OUT");
        } else {
            ez2_card_event e;

            memset(&e, 0, sizeof e);
            snprintf(e.uid, sizeof e.uid, "TESTCARD");
            sign_in(&e);
        }
    }
    if (C.in && !C.credit && ezTimeMsF() - C.since > TITLE_WAIT_MS)
        sign_out(1);
}

/* ---- the credit ----------------------------------------------------------------- */

void cards_credit(int on)
{
    if (!on && C.credit)
        sign_out(1);
    if (on != C.credit)
        C.since = ezTimeMsF();
    C.credit = on;
}

/* The option layer's own, for the course select or the song select: once. */
void cards_apply_opts(const char *mode_name, SelectOpts *o)
{
    ez2_mode m = ez2_mode_from_name(mode_name);

    if (!C.in || C.opts_done)
        return;
    C.opts_done = 1;
    o->note_style = C.card.note_skin;
    o->fader      = C.card.fader;
    o->panel      = C.card.panel;
    o->bga        = C.card.bga;
    if (C.opts.v[EZ2_CARDOPT_ORDER] > 0 && C.opts.v[EZ2_CARDOPT_ORDER] < EZ2_OPT_COUNT)
        o->order = C.opts.v[EZ2_CARDOPT_ORDER];
    if (C.opts.v[EZ2_CARDOPT_AUTO] > 0 && C.opts.v[EZ2_CARDOPT_AUTO] <= 3)
        o->auto_assist = C.opts.v[EZ2_CARDOPT_AUTO];
    if (m >= 0 && m < EZ2_MODE_COUNT && C.card.style[m] < ez2_mode_style_count(m))
        g_mix_style = C.card.style[m];
    g_judge_change = C.card.judge;
}

/* On the way into each stage's select (or course stage). */
void cards_apply(const char *mode_name, SelectState *st)
{
    ez2_mode m = ez2_mode_from_name(mode_name);
    SelectOpts o;

    if (!C.in || C.done)
        return;
    select_opts_get(&o, st);
    cards_apply_opts(mode_name, &o);
    select_opts_set(st, &o);
    C.done = 1;
    st->opt_catcher   = C.card.catcher;
    st->opt_catchskin = C.card.catch_skin;
    st->cv2_note      = C.card.note_cv2;
    if (C.card.speed_cv2 >= 0) {
        st->cv2_speed = C.card.speed_cv2;
        st->cv2_speed_first = C.card.speed_cv2 + 1;     /* CV2's page sets its own on its first frame */
    }
    if (m == EZ2_MODE_CATCH && C.card.speed_catch)
        st->opts[0].speed_pct = C.card.speed_catch;
    else if (m != EZ2_MODE_CATCH && m != EZ2_MODE_CV2 && C.card.speed)
        st->opts[0].speed_pct = C.card.speed;
    printf("card: options applied\n");
}

/* A stage was played on these: into the card, its file and the reader. The
 * speed goes back to `st` too, so the next stage starts at it. */
void cards_stage(const char *mode_name, SelectState *st, const PlayResult *r)
{
    ez2_mode m = ez2_mode_from_name(mode_name);
    char line[EZ2_CARD_LINE + 1];

    if (!C.in || !C.done)
        return;
    C.card.judge = g_judge_change != 0;
    if (m >= 0 && m < EZ2_MODE_COUNT)
        C.card.style[m] = g_mix_style;
    if (m == EZ2_MODE_CV2) {
        C.card.note_cv2  = st->cv2_note;
        C.card.speed_cv2 = r->rung != r->rung_first ? r->rung : st->cv2_speed;
    } else {
        C.card.fader = st->opt_c8;
        C.card.bga   = st->opt_bga;
        if (m == EZ2_MODE_CATCH) {
            C.card.catcher     = st->opt_catcher;
            C.card.catch_skin  = st->opt_catchskin;
            C.card.speed_catch = r->speed_pct;
        } else {
            C.card.note_skin = st->opt_a4 % 12;
            C.card.panel     = st->opt_ee4;
            C.card.speed     = r->speed_pct;
        }
        st->opts[0].speed_pct = r->speed_pct;
    }
    C.card.stages++;
    save_card();
    ez2_card_give(&C.card, &C.opts);
    send(ez2_card_msg_options(line, sizeof line, &C.opts), line);
    send(ez2_card_msg_result(line, sizeof line, r->id.stem[0] ? r->id.stem : r->id.song,
                             r->sc.score, ez2_score_grade(&r->sc, r->t1), r->place), line);
}

/* The name entry's: what it opens with, and what was typed. */
void cards_name(char *name, size_t n)
{
    if (C.in && !name[0] && C.card.name[0])
        snprintf(name, n, "%s", C.card.name);
}

void cards_named(const char *name)
{
    char t[EZ2_RANK_NAME + 1];

    if (!C.in || strcmp(name, EZ2_RANK_DEFAULT_NAME) == 0)
        return;
    ez2_card_name(name, t);
    if (t[0] && strcmp(t, C.card.name) != 0) {
        snprintf(C.card.name, sizeof C.card.name, "%s", t);
        save_card();
    }
}

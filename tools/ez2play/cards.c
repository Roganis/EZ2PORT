/* ez2play/cards.c - a player's card: their options brought to a credit, and
 * kept after it.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * ez2/cardprofile.h says what is kept and where; ez2reader (tools/ez2reader.c)
 * is the wire to the reader. Here is WHEN:
 *
 *   - lines are read once a frame of a menu (frame_pace). In a song only the
 *     readers' speed keys count; what else comes then waits for the next menu;
 *   - a card's options are put in place ONCE a credit, on the way into a
 *     select: what the player then changes is theirs, as without a card;
 *   - they are taken back, and the file written, as each stage ends;
 *   - the credit's end signs the card out. So does a minute on the title with
 *     nobody starting.
 *
 * TWO SIDES. A reader says which side of the cabinet it is on, and its card is
 * that player's: options, panel skin, speed and name, and nothing of the other
 * one's. A lone player's card is their own side's, or else the other's, as with
 * one reader for the cabinet. In their song it is that reader alone which has the
 * song's page and is listened to: the other one stays as it was, nobody playing
 * there. JUDGEMENT CHANGE and the auto assist are the
 * stage's and not a side's: player one's card has the say.
 *
 * ONE SET OF PLAYERS FOR BOTH READERS: a card that is tapped is answered at once,
 * in a song too, with what the game has of its player (ez2/cardprofile.h), so that
 * nobody registers twice. What the readers had by themselves is asked for when
 * one says `hello`.
 *
 * With no card nothing here does anything: the credit starts from the game's
 * defaults, as the cabinet's does. Never in faithful mode. */
#include "ez2play.h"

#include "../../ez2/cardprofile.h"
#include "../../ez2/cfgdir.h"
#include "../../ez2/keymap.h"
#include "../../ez2/skill.h"
#include "../../ez2/songsearch.h"

#include <sys/stat.h>

#define TOAST_FRAMES 200
#define TITLE_WAIT_MS 60000.0

typedef struct Side {
    int           in;                   /* somebody is signed in */
    int           opts_done, done;      /* this credit has the options (the
                                         * course select's half first) */
    double        since;
    char          uid[64], path[2048];
    ez2_card      card;
    ez2_card_opts opts;                 /* as the reader has them */
    EzTexture    *seat;                 /* the name in the seat plate's place */
    char          seat_name[EZ2_RANK_NAME + 1];
    int           seat_cv2;
    float         seat_w;               /* the lettering's, design pixels */
    int           said;                 /* the dial, as its reader last heard it */
    int           green;                /* and the green number */
    ez2_covers    cover;                /* the lane cover and the lift: the card's, or this credit's */
    int           cover_new;            /* set since the card's file was written */
    ez2_skill_book book;                /* the plays its rank is made of, `plays` their file */
    char          plays[2048];
    int           book_ok;              /* it was read whole, and may be written */
    int           looked[EZ2_MODE_COUNT];       /* its charts were compared, this credit */
    int           look;                 /* being compared: the plays still to come */
    int           look_new, look_out;   /* files that are newer; charts that are others */
    ez2_skill_rank rank;                /* the mode's being played */
    ez2_mode      rank_mode;
    int           looks;                /* SEARCH was pressed: their tab is there, whatever the strip */
    ez2_search    shown;                /* the search the song list has: SHOW took it from the card's */
    int           brought, brought_from;        /* the last song is in it; what it was before, */
    int           brought_song;         /* and what the song is worth by itself */
} Side;

#define WAITING 16

static struct {
    int         on;                     /* a reader, or the key that stands for one */
    int         fake;
    int         credit;                 /* past the title */
    const char *root;
    const char *exe;                    /* the rank's: the mode being chosen in, */
    const ez2_songdb *db;               /* and its songs, 0 outside of one */
    ez2_mode    db_mode;
    struct {                            /* the search's: in every mode with a song list */
        const ez2_songdb *db;
        ez2_mode mode;
        float   *bpm;                   /* one an entry: an added song's table has none, and its chart is asked */
        int      next;                  /* the first not asked yet */
        int      show;                  /* a side + 1: SHOW was pressed, and the song list not told */
        int      open;                  /* the same: SEARCH was */
        unsigned turn;                  /* one more when what is shown may be more songs than it was */
        double   said;
    } find;
    Side        side[EZ2_PLAYERS];
    int         of[EZ_PLUGINS];         /* a program's side + 1; 0 = never heard */
    int         told[EZ_PLUGINS];       /* ...and it said so itself */
    int         paged[EZ_PLUGINS];      /* it has the song's page up */
    int         ask[EZ_PLUGINS];        /* to be asked for the players it has */
    int         playing;
    int         duo;                    /* two play it, however the song was started */
    double      play_at;                /* the last look, and the last word */
    double      said_at;
    int         nwait;                  /* lines that came in a song */
    struct { int from; char line[1024]; } wait[WAITING];
    int         setup;                  /* the test menu's page has the readers */
    int         tapped;                 /* a program + 1 */
    struct {
        double heard, asked;            /* 0 = never; 0 = not waiting */
        int    says;                    /* the side on its own screen */
    } rd[EZ_PLUGINS];
    EzTexture  *toast;
    int         toast_w, toast_left;
    EzSound    *snd;
    int         snd_tried;
} C;

/* The card a player plays on, 0 for none. */
static Side *player(int p)
{
    int own = g_seat ? 1 : 0;

    if (g_p2_join)
        return C.side[p].in ? &C.side[p] : 0;
    return p ? 0 : C.side[own].in ? &C.side[own] : C.side[!own].in ? &C.side[!own] : 0;
}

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
#define SEAT_X2   623.0f                /* where PLAYER 2 ends */
#define SEAT_NEAR 3                     /* how far the outline or glow reaches */

static float seat_step(float d, float at)      /* 1 inside `at`, 0 a pixel beyond */
{
    float v = (at - d) * SEAT_UP + 0.5f;

    return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
}

static void seat_make(Side *s, const char *name, int cv2)
{
    enum { W = SEAT_W * SEAT_UP, H = SEAT_H * SEAT_UP, R = SEAT_NEAR * SEAT_UP };
    static unsigned char rgb[W * H * 3], rgba[W * H * 4];
    static float across[W * H];         /* squared distance to ink on the row */
    char font[1024];
    int x, y, k;

    if (s->seat)
        ezTextureFree(s->seat);
    s->seat = 0;
    snprintf(s->seat_name, sizeof s->seat_name, "%s", name);
    s->seat_cv2 = cv2;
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
    for (x = W - 1; x > 0; x--) {       /* the ink's end, for the right-hand one */
        for (y = 0; y < H && rgb[(y * W + x) * 3] <= 127; y++)
            ;
        if (y < H)
            break;
    }
    s->seat_w = (float)(x + 1) / SEAT_UP - SEAT_PAD;
    s->seat = ezTextureFromPixels(rgba, W, H);
}

/* 1 = drawn: the plate must not be. */
int cards_seat_draw(int p, int cv2)
{
    int src, dst;
    float x = cv2 ? 22.5f : 17.0f, y = cv2 ? 447.5f : 445.5f;      /* its first letter's */
    Side *s = player(p);

    cv2 = cv2 != 0;
    if (!s || !s->card.name[0])
        return 0;
    if (cv2 != s->seat_cv2 || strcmp(s->seat_name, s->card.name) != 0)
        seat_make(s, s->card.name, cv2);
    if (!s->seat)
        return 0;
    if (p)                              /* PLAYER 2 ends where 1 begins, mirrored */
        x = (cv2 ? 616.5f : SEAT_X2) - s->seat_w;
    ezGetBlend(&src, &dst);
    ezSetCombiner(0);
    ezSetBlend(5, 6);
    ezBindTexture(0, s->seat);
    ezDrawTex(s->seat, x - SEAT_PAD, y, (float)SEAT_W, (float)SEAT_H, 0xffffffff);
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

/* To a side's reader; to everybody while none has been heard. */
static void send(const Side *s, size_t n, const char *line)
{
    int want = (int)(s - C.side) + 1, k, any = 0;

    for (k = 0; n && k < EZ_PLUGINS; k++) {
        any |= C.of[k];
        if (C.of[k] == want)
            ezPluginSendTo(k, line);
    }
    if (n && !any)
        ezPluginSend(line);
}

static void save_card(Side *s)
{
    if (!s->path[0])
        return;
    if (!ez2_vfs_makedirs(s->path) || !ez2_card_save(s->path, &s->card))
        fprintf(stderr, "card: the settings could not be saved (%s)\n", s->path);
}

/* The options its reader has now, into the file: the other reader's are from there. */
static void player_keep(Side *s)
{
    memcpy(s->card.reader.opts, s->opts.v, sizeof s->card.reader.opts);
    save_card(s);
}

/* THE LANE COVER, and the lift with it, is a side's own, card or none: a card keeps it, and a player
 * without one has it for the credit. Set on the reader (`cover`), which hears of
 * it only where it may have another: a sign-in, a sign-out, a song's start. */
static void cover_say(const Side *s)
{
    char line[EZ2_CARD_LINE + 1];

    send(s, ez2_card_msg_cover(line, sizeof line, &s->cover), line);
}

static void cover_off(Side *s)
{
    memset(&s->cover, 0, sizeof s->cover);
    ez2_covers_clamp(&s->cover);
    s->cover_new = 0;
}

static void cover_take(Side *s, const ez2_card_event *e)
{
    const int combo = s->cover.combo, judge = s->cover.judge;

    s->cover = e->covers;
    if (!e->combo)
        s->cover.combo = combo;
    if (!e->judge)
        s->cover.judge = judge;
    if (s->in) {
        s->card.covers = s->cover;
        s->cover_new = 1;               /* written with what comes next: a key held is many */
    }
}

/* Whose cover player `p` plays under. */
static Side *cover_side(int p)
{
    Side *s = player(p);

    return s ? s : &C.side[g_p2_join || C.duo ? p : g_seat ? 1 : 0];
}

static void sign_out(Side *s, int tell)
{
    char line[EZ2_CARD_LINE + 1];

    if (!s->in)
        return;
    if (s->cover_new)
        save_card(s);
    cover_off(s);
    if (tell)
        send(s, ez2_card_msg_signout(line, sizeof line), line);
    ez2_skill_free(&s->book);
    s->rank.n = s->look = s->brought = 0;
    s->in = 0;
    ezLogf("card: signed out (side %d)\n", (int)(s - C.side) + 1);
}

/* ---- the rank ------------------------------------------------------------------ */

static void rank_say(const Side *s, ez2_mode m, int pts, int max, int plus, const ez2_skill_rank *r)
{
    char line[EZ2_CARD_LINE + 1];

    send(s, ez2_card_msg_rank(line, sizeof line, m, pts, max, plus, r ? r->n : 0, r ? r->hot : 0), line);
}

/* As it was last worked out; the songs come with the first song select. */
static void book_open(Side *s, const char *leaf)
{
    char sub[96];

    snprintf(sub, sizeof sub, "cards/%.*s.plays", (int)strcspn(leaf, "."), leaf);
    if (!ez2_cfgfile(sub, s->plays, sizeof s->plays))
        s->plays[0] = 0;
    s->book_ok = ez2_skill_load(s->plays, &s->book) && s->plays[0];
    if (!s->book_ok)
        fprintf(stderr, "card: the rank's file cannot be read, and is left as it is (%s)\n", s->plays);
    memset(s->looked, 0, sizeof s->looked);
    s->look = 0;
    memset(&s->rank, 0, sizeof s->rank);
    if (s->book.mode >= 0)
        rank_say(s, (ez2_mode)s->book.mode, s->book.pts[s->book.mode], s->book.max[s->book.mode], 0, 0);
}

static void book_save(Side *s)
{
    if (s->book_ok && (!ez2_vfs_makedirs(s->plays) || !ez2_skill_save(s->plays, &s->book)))
        fprintf(stderr, "card: the rank could not be saved (%s)\n", s->plays);
}

/* The two files of a chart as the disk lists them: nothing is read. 0 = no chart. */
static uint64_t chart_stamp(const char *path)
{
    char ini[2048];
    struct stat a, b;
    uint64_t h;

    if (stat(path, &a) != 0)
        return 0;
    h = (uint64_t)a.st_mtime * UINT64_C(1000003) + (uint64_t)a.st_size;
    if (ez2_vfs_sibling(path, "ini", ini, sizeof ini) && stat(ini, &b) == 0)
        h = h * UINT64_C(1000003) + (uint64_t)b.st_mtime * UINT64_C(8191) + (uint64_t)b.st_size;
    return h ? h : 1;
}

/* What it is to its player (ez2_skill_chart), from its files. 0 = not to be read. */
static uint64_t chart_is(const char *path, const char *exe, ez2_mode m)
{
    char sibling[2048];
    ez2_song_ini ini;
    ez2_chart c;
    unsigned char *bytes, *text = 0;
    size_t n = 0;
    uint64_t h = 0;

    bytes = ez2_file_read_decrypted(path, exe, EZ2_KEY_EZ, &n);
    if (!bytes)
        return 0;
    if (ez2_chart_parse(bytes, n, &c) == EZ2_CHART_OK) {
        ez2_song_ini_defaults(&ini);
        if (ez2_vfs_sibling(path, "ini", sibling, sizeof sibling) &&
            (text = ez2_file_read_decrypted(sibling, exe, EZ2_KEY_INI, &n)) != 0)
            ez2_song_ini_parse((const char *)text, n, &ini);
        h = ez2_skill_chart(&c, m, &ini);
        ez2_chart_free(&c);
    }
    free(text);
    free(bytes);
    return h;
}

/* A CHART THAT IS ANOTHER NOW takes its old plays out. One whose files are as they
 * were is not read, and one that is not there today keeps its plays, which count
 * for nothing until it is back. For `ms` at most: it is done between the frames of
 * the song select. 1 = all were looked at. */
static int book_look(Side *s, double ms)
{
    const double t0 = ezTimeMsF();
    ez2_song_chart ch[EZ2_SONGDB_STEPS];
    int k, n;

    while (s->look > 0) {
        const int i = --s->look;
        ez2_skill_play *p = &s->book.p[i];
        const ez2_song_entry *e = p->mode == (int)C.db_mode ? ez2_songdb_find(C.db, p->key) : 0;
        uint64_t stamp, is;

        n = e ? ez2_songdb_charts(C.root, e, ez2_mode_name(C.db_mode), 1, ch, EZ2_SONGDB_STEPS) : 0;
        for (k = 0; k < n && ch[k].tier != p->tier; k++)
            ;
        if (k < n && (stamp = chart_stamp(ch[k].path)) != 0 && stamp != p->stamp &&
            (is = chart_is(ch[k].path, C.exe, C.db_mode)) != 0) {
            if (is == p->chart) {
                p->stamp = stamp;
                s->look_new++;
            } else {
                ez2_skill_drop(&s->book, i);
                s->look_out++;
            }
        }
        if (s->look > 0 && ezTimeMsF() - t0 >= ms)
            return 0;
    }
    return 1;
}

static void rank_work_out(Side *s, ez2_mode m, const ez2_songdb *db)
{
    ez2_skill_work_out(&s->book, m, db, &s->rank);
    s->rank_mode = m;
}

static int rank_keep(Side *s)
{
    const int m = (int)s->rank_mode, was = s->book.mode != m || s->book.pts[m] != s->rank.pts ||
                                           s->book.max[m] != s->rank.max;

    s->book.mode   = m;
    s->book.pts[m] = s->rank.pts;
    s->book.max[m] = s->rank.max;
    return was;
}

static void rank_look(Side *s, double ms)
{
    if (!C.db || !s->in || !s->look || !book_look(s, ms))
        return;
    if (s->look_out) {
        ezLogf("rank: %d charts are others now - their old scores are out\n", s->look_out);
        rank_work_out(s, C.db_mode, C.db);
        rank_keep(s);
        rank_say(s, C.db_mode, s->rank.pts, s->rank.max, 0, &s->rank);
    }
    if (s->look_out || s->look_new)
        book_save(s);
}

static void rank_open(Side *s)
{
    const ez2_mode m = C.db_mode;

    if (s->looked[m])
        return;
    s->looked[m] = 1;
    s->look      = s->book.n;
    s->look_new  = s->look_out = 0;
    rank_work_out(s, m, C.db);
    if (rank_keep(s))
        book_save(s);
    rank_say(s, m, s->rank.pts, s->rank.max, 0, &s->rank);
}

/* A song's title as text, if it has one (the plates that are drawn from words). */
static const char *title_of(const char *key)
{
    char rel[80];

    snprintf(rel, sizeof rel, "system/songname/%s.abm", key);
    return ez2_textspec_words(rel);
}

/* ---- the search ----------------------------------------------------------------- */

static ez2_search_in find_in(const Side *s, const ez2_songdb *db, ez2_mode m)
{
    ez2_search_in in;

    memset(&in, 0, sizeof in);
    in.db    = db;
    in.mode  = m;
    in.book  = &s->book;
    in.bpm   = C.find.db == db && C.find.mode == m ? C.find.bpm : 0;
    in.title = title_of;
    return in;
}

static void find_say(const Side *s)
{
    char line[EZ2_CARD_LINE + 1];
    int n = -1, *view;

    if (C.find.db && (view = (int *)malloc((size_t)(C.find.db->count + 1) * sizeof *view)) != 0) {
        ez2_search_in in = find_in(s, C.find.db, C.find.mode);

        n = ez2_search_run(&s->card.search, &in, view, C.find.db->count);
        free(view);
    }
    send(s, ez2_card_msg_search(line, sizeof line, n, ez2_search_any(&s->card.search)), line);
}

static void find_row(const Side *s, int row)
{
    char line[EZ2_CARD_LINE + 1];

    send(s, ez2_card_msg_search_row(line, sizeof line, &s->card.search, row), line);
}

static void find_all(const Side *s)
{
    int i;

    for (i = 0; i < EZ2_SEARCH_ROWS; i++)
        find_row(s, i);
    find_say(s);
}

/* The mode's songs, 0 = no song list is up. */
static void find_open(const ez2_songdb *db, ez2_mode m)
{
    int k;

    if (db && (m < 0 || m >= EZ2_MODE_COUNT || m == EZ2_MODE_CV2 || (m >= EZ2_MODE_5RADIO && m <= EZ2_MODE_14RADIO)))
        db = 0;                         /* no tab to show it in */
    if (db == C.find.db && (!db || m == C.find.mode))
        return;
    free(C.find.bpm);
    C.find.bpm  = db && db->count > 0 ? (float *)calloc((size_t)db->count, sizeof *C.find.bpm) : 0;
    C.find.db   = db;
    C.find.mode = m;
    C.find.next = 0;
    C.find.show = C.find.open = 0;
    for (k = 0; k < EZ2_PLAYERS; k++)
        if (C.side[k].in)
            find_say(&C.side[k]);
}

static int asks_bpm(const ez2_search *q)
{
    return q->range[1][0] > 0 || q->range[1][1] < ez2_search_max(EZ2_SEARCH_BPM);
}

/* The tempo in a chart's head. The converters write them plain; another is read whole. */
static float chart_bpm(const char *path)
{
    unsigned char h[0x90], *all;
    FILE *f = fopen(path, "rb");
    size_t n = f ? fread(h, 1, sizeof h, f) : 0;
    ez2_chart c;
    float bpm = 0.0f;

    if (f)
        fclose(f);
    if (n == sizeof h && memcmp(h, "EZFF", 4) == 0) {
        memcpy(&bpm, h + 0x88, sizeof bpm);
        return bpm;
    }
    all = ez2_file_read_decrypted(path, C.exe, EZ2_KEY_EZ, &n);
    if (all && ez2_chart_parse(all, n, &c) == EZ2_CHART_OK) {
        bpm = c.bpm;
        ez2_chart_free(&c);
    }
    free(all);
    return bpm;
}

/* The added songs' tempos, for `ms` at most, once somebody asks for one. */
static void find_tempos(double ms)
{
    const double t0 = ezTimeMsF();
    const ez2_songdb *db = C.find.db;
    int k, want = 0, showing = 0, got = 0;

    if (!db || !C.find.bpm || C.find.next >= db->count)
        return;
    for (k = 0; k < EZ2_PLAYERS; k++) {
        const Side *s = &C.side[k];
        const int on = s->in && s->card.search_on && asks_bpm(&s->shown);

        showing |= on;
        want |= on || (s->in && asks_bpm(&s->card.search));
    }
    if (!want)
        return;
    while (C.find.next < db->count && ezTimeMsF() - t0 < ms) {
        const int i = C.find.next++;
        ez2_song_chart ch;

        if (db->entries[i].steps[0].b > 0.0f || db->entries[i].steps[0].level <= 0)
            continue;
        if (ez2_songdb_charts(C.root, &db->entries[i], ez2_mode_name(C.find.mode), 1, &ch, 1) > 0)
            C.find.bpm[i] = chart_bpm(ch.path);
        got = 1;
    }
    if (C.find.next >= db->count && showing)
        C.find.turn++;
    if (C.find.next >= db->count || (got && ezTimeMsF() - C.find.said > 300.0)) {
        C.find.said = ezTimeMsF();
        for (k = 0; k < EZ2_PLAYERS; k++)
            if (C.side[k].in && asks_bpm(&C.side[k].card.search))
                find_say(&C.side[k]);
    }
}

/* What the page asks for. The song list goes to their tab when the page is opened
 * (the owner, 2026-12-30), and has the songs found once SHOW is pressed. */
static void find_take(Side *s, const ez2_card_event *e)
{
    ez2_search *q = &s->card.search, was = *q;

    if (!s->in)
        return;
    if (e->clear)
        ez2_search_clear(q);
    else if (e->at >= 0 && e->turn)
        ez2_search_step(q, e->at, e->turn);
    else if (e->at >= 0)
        ez2_search_set(q, e->at, e->lo, e->hi);
    if (!ez2_search_same(q, &was))
        s->cover_new = 1;               /* into the file with what comes next */
    if (e->show) {
        s->shown = *q;
        s->card.search_on = ez2_search_any(q);
        s->cover_new = 0;
        save_card(s);
        C.find.show = (int)(s - C.side) + 1;
        ezLogf("card: a search is shown (side %d)\n", C.find.show);
        return;
    }
    if (e->at < 0 && !e->clear) {       /* the page was opened */
        s->looks = 1;
        if (C.find.db && !C.find.show)
            C.find.open = (int)(s - C.side) + 1;
    }
    if (e->at >= 0 && !e->clear) {
        find_row(s, e->at);
        find_say(s);
    } else {
        find_all(s);
    }
}

int cards_show(int *found)
{
    const int side = (C.find.show ? C.find.show : C.find.open) - 1;
    int p;

    *found = C.find.show != 0;
    C.find.show = C.find.open = 0;
    for (p = 0; side >= 0 && p < EZ2_PLAYERS; p++)
        if (player(p) == &C.side[side])
            return p;
    return -1;
}

int cards_searching(void)
{
    int p, any = 0;

    for (p = 0; p < EZ2_PLAYERS; p++)
        any |= player(p) && (player(p)->card.search_on || player(p)->looks);
    return any;
}

unsigned cards_found_turn(void)
{
    return C.find.turn;
}

unsigned cards_found_tiers(int p, const ez2_song_entry *e)
{
    const Side *s = player(p);
    ez2_search_in in;
    int i;

    /* every chart will do when it is not a chart that was asked for */
    if (!s || !s->card.search_on || !C.find.db || !e ||
        (!s->shown.plays && s->shown.range[0][0] == 0 && s->shown.range[0][1] == ez2_search_max(EZ2_SEARCH_LEVEL)))
        return 0;
    for (i = 0; i < C.find.db->count && strcmp(C.find.db->entries[i].key, e->key) != 0; i++)
        ;
    in = find_in(s, C.find.db, C.find.mode);
    return i < C.find.db->count ? ez2_search_tiers(&s->shown, &in, i) : 0;
}

/* ---- the mode being chosen in ----------------------------------------------------- */

void cards_rank(const char *mode_name, const char *exe, const ez2_songdb *db)
{
    ez2_mode m = db ? ez2_mode_from_name(mode_name) : EZ2_MODE_CATCH;
    int k;

    if (db)
        C.exe = exe;
    find_open(db, m);
    if (!ez2_skill_mode(m))
        db = 0;
    for (k = 0; k < EZ2_PLAYERS; k++)
        if (C.side[k].look && (!db || C.db_mode != m)) {       /* left in the middle: again next time */
            C.side[k].looked[C.db_mode] = 0;
            C.side[k].look = 0;
        }
    C.db      = db;
    C.db_mode = m;
    for (k = 0; k < EZ2_PLAYERS && db; k++) {
        Side *s = player(k);

        if (s)
            rank_open(s);
    }
}

void cards_rank_play(const char *mode_name, const char *exe, const ez2_songdb *db, const char *song,
                     const char *path, const char *path2, const PlayResult *r)
{
    ez2_mode m = ez2_mode_from_name(mode_name);
    int k;

    if (!ez2_skill_mode(m) || r->quit || r->stage_failed || r->auto_assist || !song || !song[0])
        return;
    for (k = 0; k < (r->duo ? EZ2_PLAYERS : 1); k++) {
        const ez2_score *sc = k ? &r->sc2 : &r->sc;
        const char *own = k && path2 && path2[0] ? path2 : path;
        long notes = k ? r->t2 : r->t1;
        Side *s = player(k);
        ez2_skill_play p;
        int was;

        if (!s || !s->done || sc->failed || notes <= 0)
            continue;
        memset(&p, 0, sizeof p);
        p.mode  = (int)m;
        p.tier  = k ? (int)r->tier2 : (int)r->id.tier;
        p.ach   = ez2_skill_ach(ez2_score_rate(sc, notes), sc->max_combo, notes);
        p.grade = ez2_score_grade(sc, notes) + 1;
        p.stamp = chart_stamp(own);
        p.chart = chart_is(own, exe, m);
        snprintf(p.key, sizeof p.key, "%s", song);
        if (!p.chart || p.tier < 0 || p.tier >= EZ2_SONGDB_STEPS)
            continue;
        C.db      = db;
        C.exe     = exe;
        C.db_mode = m;
        rank_open(s);                   /* a card that came with the song */
        rank_look(s, 1e9);
        rank_work_out(s, m, db);
        was = s->rank.pts;
        if (ez2_skill_put(&s->book, &p)) {
            rank_work_out(s, m, db);
            rank_keep(s);
            book_save(s);
        }
        s->brought      = 1;
        s->brought_from = was;
        {
            const ez2_song_entry *e = ez2_songdb_find(db, song);

            s->brought_song = e ? ez2_skill_points(e->steps[p.tier].level, p.ach) : 0;
        }
        ezLogf("rank: %s, %d.%02d%% - %d.%d points (+%d.%d)\n", song, p.ach / 100, p.ach % 100,
               s->rank.pts / 10, s->rank.pts % 10, (s->rank.pts - was) / 10, (s->rank.pts - was) % 10);
        rank_say(s, m, s->rank.pts, s->rank.max, s->rank.pts - was, &s->rank);
        if (s->card.search.plays)
            find_say(s);
    }
}

int cards_rank_brought(int p, int *song, int *was, int *now, int *max)
{
    const Side *s = player(p);
    const char *demo = getenv("EZ2_RANK_DEMO");         /* "song,before,after,most": for a picture of it */
    int d[4];

    if (demo && sscanf(demo, "%d,%d,%d,%d", &d[0], &d[1], &d[2], &d[3]) == 4) {
        if (song) *song = d[0];
        if (was) *was = d[1];
        if (now) *now = d[2];
        if (max) *max = d[3];
        return 1;
    }
    if (!s || !s->brought)
        return 0;
    if (song) *song = s->brought_song;
    if (was) *was = s->brought_from;
    if (now) *now = s->rank.pts;
    if (max) *max = s->rank.max;
    return 1;
}

/* Four songs of it, when the reader asks: it asks again for the next. */
static void rank_rows(const Side *s, int at)
{
    char line[EZ2_CARD_LINE + 1], title[40];
    int i, k;

    for (i = at; s->in && i < s->rank.n && i < at + 4; i++) {
        const ez2_skill_row *r = &s->rank.row[i];
        const char *w;

        w = title_of(r->key);
        for (k = 0; w && w[k]; k++)     /* its screen has the plain letters */
            if ((unsigned char)w[k] < 32 || (unsigned char)w[k] > 126)
                break;
        if (w && w[k])
            w = 0;
        snprintf(title, sizeof title, "%s", w && w[0] ? w : r->key);
        send(s, ez2_card_msg_rank_row(line, sizeof line, i, r, title), line);
    }
}

/* ---- the players, for every reader ------------------------------------------------ */

/* A card's file: its leaf, and where it is ("" = nowhere). 0 = not a card. */
static int card_file(const char *uid, char leaf[64], char *path, size_t n)
{
    char sub[80];

    if (!ez2_card_leaf(uid, leaf, 64))
        return 0;
    snprintf(sub, sizeof sub, "cards/%s", leaf);
    if (!ez2_cfgfile(sub, path, n))
        path[0] = 0;
    return 1;
}

/* A card is on reader `from`, which waits for this before it says that nobody has
 * made a profile with it. An older one passes over the answer. */
static void player_tell(int from, const char *uid)
{
    char leaf[64], path[2048], line[EZ2_CARD_LONG + 1];
    ez2_card c;

    if (card_file(uid, leaf, path, sizeof path) &&
        ez2_card_msg_player(line, sizeof line, uid, ez2_card_load(path, &c) ? &c : 0))
        ezPluginSendTo(from, line);
}

/* One of the players a reader has. */
static void player_learn(const ez2_card_event *e)
{
    char leaf[64], path[2048];
    ez2_card c;
    int k, known;

    for (k = 0; k < EZ2_PLAYERS; k++)
        if (C.side[k].in && strcmp(C.side[k].uid, e->uid) == 0)
            return;                     /* playing: the sign-in said it */
    if (!card_file(e->uid, leaf, path, sizeof path) || !path[0])
        return;
    known = ez2_card_load(path, &c);
    if (!ez2_card_learn(&c, e, known))
        return;
    ezLogf("card: a reader's player, for the other one too (cards/%s)\n", leaf);
    if (!ez2_vfs_makedirs(path) || !ez2_card_save(path, &c))
        fprintf(stderr, "card: a player could not be saved (%s)\n", path);
}

static void sign_in(Side *s, const ez2_card_event *e)
{
    Side *other = &C.side[s == C.side];
    char leaf[64], text[64], path[2048], line[EZ2_CARD_LONG + 1];
    int known, stale;

    if (s->in && strcmp(s->uid, e->uid) == 0)
        return;
    if (!card_file(e->uid, leaf, path, sizeof path))
        return;
    if (other->in && strcmp(other->uid, e->uid) == 0)
        sign_out(other, 1);             /* the player changed sides */
    snprintf(s->path, sizeof s->path, "%s", path);
    snprintf(s->uid, sizeof s->uid, "%s", e->uid);
    known = ez2_card_load(s->path, &s->card);
    /* A reader that shares its players, and had not heard of this one's last credit:
     * the answer to its tap came too late. */
    stale = known && e->has_pin && e->plays <= s->card.reader.plays;
    if (stale) {
        memcpy(s->opts.v, s->card.reader.opts, sizeof s->opts.v);
        s->opts.have = 1;
        ez2_card_give(&s->card, &s->opts);
        send(s, ez2_card_msg_player(line, sizeof line, e->uid, &s->card), line);
    } else {
        s->opts = e->opts;
        ez2_card_take(&s->card, &s->opts);
        ez2_card_take_skins(&s->card, &e->skins);
        if (ez2_card_learn(&s->card, e, known))
            player_keep(s);
    }
    ez2_covers_clamp(&s->card.covers);
    if (!s->card.name[0])
        ez2_card_name(e->name, s->card.name);
    s->in = 1;
    s->opts_done = s->done = 0;
    s->since = ezTimeMsF();
    if (s->card.name[0])
        snprintf(text, sizeof text, "WELCOME %s%s", known ? "BACK " : "", s->card.name);
    else
        snprintf(text, sizeof text, known ? "CARD READ" : "NEW CARD");
    ezLogf("card: %s signed in (cards/%s, side %d)\n", known ? "a known card" : "a new card", leaf,
           (int)(s - C.side) + 1);
    send(s, ez2_card_msg_text(line, sizeof line, "accepted", text), line);
    if (known && !stale && !e->skins.have)
        send(s, ez2_card_msg_skins(line, sizeof line, &s->card), line);
    s->cover = s->card.covers;
    s->cover_new = 0;
    cover_say(s);
    book_open(s, leaf);
    s->shown = s->card.search;
    s->looks = 0;
    find_all(s);
    toast(text);
    chime();
}

/* WHICH SIDE a program's lines are for: the one it says (`hello`), and before
 * that, or from an older reader, the first nobody has. Two that say the same
 * side cannot both be right: the later one gets the other. */
static Side *side_of(int from, const ez2_card_event *e)
{
    int k, taken = 0, by = -1, was = C.of[from], want = was;

    for (k = 0; k < EZ_PLUGINS; k++)
        if (k != from && C.of[k])
            taken |= C.of[k];
    if (e->what == EZ2_CARD_HELLO) {
        want = e->side;
        for (k = 0; k < EZ_PLUGINS; k++)
            if (k != from && C.of[k] == want)
                by = k;
        if (by >= 0 && C.told[by]) {
            ezLogf("card: two readers are set to side %d - one is taken for the other side\n", want);
            want = 3 - want;
        } else if (by >= 0) {
            sign_out(&C.side[C.of[by] - 1], 1);
            C.of[by] = 3 - want;
            C.side[C.of[by] - 1].said = 0;
        }
        C.told[from] = 1;
    } else if (!want) {
        want = taken == 1 ? 2 : 1;
    }
    if (want != was) {
        if (was)
            sign_out(&C.side[was - 1], 1);
        C.of[from] = want;
        ezLogf("card: a reader on side %d\n", want);
    }
    if (e->what == EZ2_CARD_HELLO)
        C.side[want - 1].said = 0;      /* it may have just come up, in a song */
    return &C.side[want - 1];
}

static void take_line(int from, const char *line)
{
    ez2_card_event e;
    Side *s;

    if (!ez2_card_event_parse(line, &e))
        return;
    if (e.what == EZ2_CARD_TAP) {       /* not yet anybody */
        player_tell(from, e.uid);
        return;
    }
    if (e.what == EZ2_CARD_PLAYER) {
        player_learn(&e);
        return;
    }
    if (e.what == EZ2_CARD_HELLO)
        C.ask[from] = 1;
    if (e.what == EZ2_CARD_UPDATE) {
        char said[64];

        if (e.pct < 0 || e.pct == 100)
            snprintf(said, sizeof said, "%s", e.pct < 0 ? "CARD READER NOT UPDATED" : "CARD READER UPDATED");
        else
            snprintf(said, sizeof said, "UPDATING CARD READER %d%%  DO NOT UNPLUG", e.pct);
        toast(said);
        if (e.pct > 0)
            C.toast_left = TOAST_FRAMES - 10;       /* the same one, going on */
        return;
    }
    s = side_of(from, &e);
    if (e.what == EZ2_CARD_SIGNIN) {
        sign_in(s, &e);
    } else if (e.what == EZ2_CARD_COVER) {
        cover_take(s, &e);
    } else if (e.what == EZ2_CARD_RANK) {
        rank_rows(s, e.at);
    } else if (e.what == EZ2_CARD_SEARCH) {
        find_take(s, &e);
    } else if (s->in && strcmp(s->uid, e.uid) == 0) {
        if (e.what == EZ2_CARD_SIGNOUT) {
            sign_out(s, 0);
        } else if (e.what == EZ2_CARD_OPTIONS && e.opts.have) {
            /* changed on the reader's screen: at the next select */
            s->opts = e.opts;
            ez2_card_take(&s->card, &s->opts);
            ez2_card_take_skins(&s->card, &e.skins);
            player_keep(s);
            s->opts_done = s->done = 0;
        }
    }
}

static void setup_line(int from, const char *line);

void cards_open(const char *root, int fake)
{
    memset(&C, 0, sizeof C);
    if (ez2_faithful())
        return;
    C.fake = fake;
    C.root = root;
    C.on = 1;
    cover_off(&C.side[0]);
    cover_off(&C.side[1]);
    ezCardKeyArm(fake);
    ezOverlayHook(toast_draw);
}

void cards_close(void)
{
    int k;

    if (!C.on)
        return;
    for (k = 0; k < EZ2_PLAYERS; k++) {
        sign_out(&C.side[k], 1);
        if (C.side[k].seat)
            ezTextureFree(C.side[k].seat);
    }
    ezOverlayHook(0);
    ezCardKeyArm(0);
    if (C.toast)
        ezTextureFree(C.toast);
    if (C.snd)
        ezSoundFree(C.snd);
    free(C.find.bpm);
    memset(&C, 0, sizeof C);
}

/* F9: player one's card, then with two seated player two's, then both out. */
static void fake_tap(void)
{
    Side *s = !C.side[0].in ? &C.side[0] : g_p2_join && !C.side[1].in ? &C.side[1] : 0;
    ez2_card_event e;

    if (!s) {
        sign_out(&C.side[0], 1);
        sign_out(&C.side[1], 1);
        toast("CARD OUT");
        return;
    }
    memset(&e, 0, sizeof e);
    snprintf(e.uid, sizeof e.uid, s == C.side ? "TESTCARD" : "TESTCARD2");
    sign_in(s, &e);
}

void cards_tick(void)
{
    char line[2048];
    int guard = 0, from, k;

    if (!C.on) {
        /* read all the same, or a program that talks fills its pipe */
        while (guard++ < 16 && ezPluginRead(line, sizeof line))
            ;
        return;
    }
    if (C.setup) {
        while (guard++ < 16 && ezPluginReadFrom(&from, line, sizeof line))
            setup_line(from, line);
        return;
    }
    for (k = 0; k < C.nwait; k++)
        take_line(C.wait[k].from, C.wait[k].line);
    C.nwait = 0;
    while (guard++ < 16 && ezPluginReadFrom(&from, line, sizeof line))
        take_line(from, line);
    for (k = 0; k < EZ_PLUGINS; k++)
        if (C.ask[k]) {
            C.ask[k] = 0;
            if (ez2_card_msg_players(line, sizeof line))
                ezPluginSendTo(k, line);
        }
    while (C.fake && ezCardKeyTake())
        fake_tap();
    find_tempos(3.0);
    for (k = 0; k < EZ2_PLAYERS && C.db; k++) {
        Side *s = player(k);

        if (s) {
            rank_open(s);               /* one that came with the songs already up */
            rank_look(s, 2.0);
        }
    }
    for (k = 0; k < EZ2_PLAYERS; k++)
        if (C.side[k].in && !C.credit && ezTimeMsF() - C.side[k].since > TITLE_WAIT_MS)
            sign_out(&C.side[k], 1);
}

/* ---- whose reader is which ------------------------------------------------------- */

/* THE TEST MENU'S PAGE. A tap of any card names player 1's reader, and the other
 * is player 2's. Each is told and keeps it in itself, so neither the plugs nor
 * the computer matter afterwards. The page asks them all for a `hello` every
 * second, which is how it knows what is there. */
#define SETUP_ASK_MS  1000.0
#define SETUP_GONE_MS 2600.0

static void setup_line(int from, const char *line)
{
    ez2_card_event e;

    if (!ez2_card_event_parse(line, &e))
        return;
    if (e.what == EZ2_CARD_HELLO) {
        /* not while it is being told, and not each second the same */
        if (!C.of[from] || (!C.rd[from].asked && C.rd[from].says != e.side))
            (void)side_of(from, &e);
        C.rd[from].says = e.side;
        if (e.side == C.of[from])
            C.rd[from].asked = 0.0;
    } else if (e.what == EZ2_CARD_TAP) {
        C.tapped = from + 1;
    } else {
        return;
    }
    C.rd[from].heard = ezTimeMsF();
}

static int setup_here(int k)
{
    return C.rd[k].heard > 0.0 && ezTimeMsF() - C.rd[k].heard < SETUP_GONE_MS;
}

/* Reader `k` is player `side`'s, and any other one there the other player's. */
static void setup_give(int k, int side)
{
    char line[EZ2_CARD_LINE + 1];
    int i;

    for (i = 0; i < EZ_PLUGINS; i++) {
        if (i != k && !setup_here(i))
            continue;
        C.of[i] = i == k ? side : 3 - side;
        C.told[i] = 1;
        C.rd[i].asked = ezTimeMsF();
        if (ez2_card_msg_side(line, sizeof line, C.of[i]))
            ezPluginSendTo(i, line);
    }
    ezLogf("card: readers set, player %d's was tapped or swapped\n", side);
}

void cards_setup_page(int frame_limit, const char *shot)
{
    char line[EZ2_CARD_LINE + 1], msg[96] = "";
    int running = 1, frames = 0, done = 0, restart = 0, k;
    double ask = 0.0;

    if (C.on) {
        for (k = 0; k < EZ2_PLAYERS; k++)
            sign_out(&C.side[k], 1);
        memset(C.rd, 0, sizeof C.rd);
        C.tapped = 0;
        C.setup = 1;
    }
    while (running && ezPlatformPump()) {
        EzInputEvent ev[32];
        int nev, i, p, here = 0, off = !C.on;
        const char *say;

        if (C.on && ezTimeMsF() - ask >= SETUP_ASK_MS) {
            ask = ezTimeMsF();
            if (ez2_card_msg_hello(line, sizeof line))
                ezPluginSend(line);
        }
        for (k = 0; k < EZ_PLUGINS; k++)
            here += setup_here(k);
        if (C.tapped) {
            k = C.tapped - 1;
            C.tapped = 0;
            if (!done) {
                done = 1;
                setup_give(k, 1);
                snprintf(msg, sizeof msg, here > 1 ? "Done. Tap on either one to check it."
                         : "Done. When the other one is connected, do this again.");
            } else {
                snprintf(msg, sizeof msg, "That is PLAYER %d's reader.", C.of[k]);
                /* again, for the page its screen opened for the card */
                if (ez2_card_msg_side(line, sizeof line, C.of[k]))
                    ezPluginSendTo(k, line);
            }
            chime();
        }

        ezBeginFrame();
        ezSetCombiner(0);
        ezSetBlend(2, 1);
        fill_screen(0xff101018);
        ezSetTextScale(g_font_ok ? 1 : 2);
        ezDrawText(24, 20, "CARD READERS   (not in the original)", 0xffffc040);
        for (p = 1; p <= EZ2_PLAYERS && !off; p++) {
            char row[128];
            unsigned col = 0xff707070;

            say = "no reader";
            for (k = 0; k < EZ_PLUGINS; k++) {
                if (!setup_here(k) || C.of[k] != p)
                    continue;
                col = 0xff40ff80;
                say = "connected";
                if (C.rd[k].says != p && ezTimeMsF() - C.rd[k].asked > 2000.0) {
                    col = 0xffffc040;
                    say = !C.rd[k].says ? "connected, but it cannot keep its side"
                        : p == 1 ? "connected, but it says PLAYER 2 itself"
                                 : "connected, but it says PLAYER 1 itself";
                }
            }
            snprintf(row, sizeof row, "PLAYER %d", p);
            ezDrawText(60, 90 + 34 * (p - 1), row, 0xffffffff);
            ezDrawText(200, 90 + 34 * (p - 1), say, col);
        }
        if (off) {
            ezDrawText(60, 90, restart ? "Turned on. Restart the game, then come back here."
                                       : "The card readers are turned off.", 0xffffffff);
        } else if (!here) {
            ezDrawText(60, 200, "No reader answers. Check its USB cable.", 0xffffffff);
        } else if (!done) {
            ezDrawText(60, 200, "Tap any card on PLAYER 1's reader.", 0xffffffff);
            ezDrawText(60, 226, here > 1 ? "The other one becomes PLAYER 2's."
                                         : "Only one reader is connected.", 0xffb0b0c0);
        } else {
            ezDrawText(60, 200, msg, 0xffffffff);
        }
        ezDrawText(24, SCREEN_H - 52,
                   off ? restart ? "FX2 back" : "FX1 turn them on   FX2 back"
                       : "FX1 start again   FX3 swap the two   FX2 or TEST back", 0xff707070);
        ezEndFrame();
        if (frame_limit > 0 && frames == frame_limit - 1)
            take_shot(shot);
        ezPresent();
        frames++;
        if (frame_limit > 0 && frames >= frame_limit)
            running = 0;
        frame_pace();

        nev = menu_events(ev, 32, TT_NONE);
        for (i = 0; i < nev; i++) {
            if (!ev[i].down)
                continue;
            if (ev[i].channel == EZ_IN_EFFECT2 || ev[i].channel == EZ_IN_TEST) {
                running = 0;
            } else if (ev[i].channel == EZ_IN_EFFECT1 && !off) {
                done = 0;
            } else if (ev[i].channel == EZ_IN_EFFECT1 && !restart && g_cfg_path[0]) {
                snprintf(g_cfg_saved.card_reader, sizeof g_cfg_saved.card_reader, "auto");
                ez2_vfs_makedirs(g_cfg_path);
                restart = ez2_portcfg_save(g_cfg_path, &g_cfg_saved);
            } else if (ev[i].channel == EZ_IN_EFFECT3 && !off) {
                for (k = 0; k < EZ_PLUGINS && !(setup_here(k) && C.of[k]); k++)
                    ;
                if (k < EZ_PLUGINS) {
                    setup_give(k, 3 - C.of[k]);
                    done = 1;
                    snprintf(msg, sizeof msg, "Swapped. Tap on either one to check it.");
                }
            }
        }
    }
    if (C.setup) {
        C.setup = 0;
        if (ez2_card_msg_signout(line, sizeof line))
            ezPluginSend(line);         /* one who signed in on its screen meanwhile */
        for (k = 0; k < EZ_PLUGINS; k++)
            C.ask[k] = C.of[k] != 0;    /* what it said of its players went by */
    }
}

/* ---- in a song: the speed ------------------------------------------------------- */

#define PLAY_LOOK_MS 8.0
#define PLAY_SAY_MS  60.0               /* a dial being spun is not sent at every step */

/* Whose song reader `k` has: a player, or -1 for nobody. One player's is the reader
 * with their card, or their side's, or the only one there is. */
static int plays_on(int k)
{
    int want, i;

    if (!C.of[k])
        return -1;
    if (C.duo)
        return C.of[k] - 1;
    want = (int)(cover_side(0) - C.side) + 1;
    for (i = 0; i < EZ_PLUGINS; i++)
        if (C.of[i] == want)
            return C.of[k] == want ? 0 : -1;
    return 0;
}

int cards_play_tick(const char *song, const int pct[EZ2_PLAYERS], const int green[EZ2_PLAYERS],
                    int duo, int rungs, int step[EZ2_PLAYERS])
{
    char line[1024], out[EZ2_CARD_LINE + 1];
    double now;
    int guard = 0, from, k, any = 0;

    if (!C.on)
        return 0;
    now = ezTimeMsF();
    if (C.playing && now - C.play_at < PLAY_LOOK_MS)
        return 0;
    C.duo = duo;
    if (!C.playing) {
        C.playing = 1;
        C.said_at = 0.0;
        for (k = 0; k < EZ2_PLAYERS; k++)
            C.side[k].said = C.side[k].green = 0;
        for (k = 0; k < EZ_PLUGINS; k++) {
            C.paged[k] = 0;
            if (plays_on(k) >= 0 && ez2_card_msg_cover(out, sizeof out, &cover_side(plays_on(k))->cover))
                ezPluginSendTo(k, out);
        }
    }
    C.play_at = now;
    step[0] = step[1] = 0;
    while (guard++ < 8 && ezPluginReadFrom(&from, line, sizeof line)) {
        ez2_card_event e;

        if (!ez2_card_event_parse(line, &e))
            continue;
        if (e.what == EZ2_CARD_SPEED) {
            int p;

            (void)side_of(from, &e);
            p = plays_on(from);
            if (e.step && p >= 0) {
                step[p] += !rungs ? e.step : e.step < 0 ? -1 : 1;
                any = 1;
            }
        } else if (e.what == EZ2_CARD_COVER) {
            (void)side_of(from, &e);
            if (plays_on(from) >= 0)
                cover_take(cover_side(plays_on(from)), &e);
        } else if (e.what == EZ2_CARD_HELLO) {
            (void)side_of(from, &e);
            C.ask[from] = 1;
        } else if (e.what == EZ2_CARD_TAP) {
            player_tell(from, e.uid);   /* one small file, and somebody waits */
        } else if (e.what == EZ2_CARD_PLAYER) {
            C.ask[from] = 1;            /* these can: again at the next menu */
        } else if (C.nwait < WAITING) {
            /* a card: its file, its welcome and its chime are not for now */
            C.wait[C.nwait].from = from;
            snprintf(C.wait[C.nwait++].line, sizeof C.wait[0].line, "%s", line);
        }
    }
    if (now - C.said_at >= PLAY_SAY_MS)
        for (k = 0; k < EZ_PLUGINS; k++) {
            const int p = plays_on(k);
            Side *s = p >= 0 ? &C.side[C.of[k] - 1] : 0;
            int v = s ? pct[p] : 0;

            if (!s && C.paged[k]) {     /* the player's own came up meanwhile */
                if (ez2_card_msg_speed(out, sizeof out, 0, 0, 0))
                    ezPluginSendTo(k, out);
                C.paged[k] = 0;
            }
            if (s && s->said && s->green != green[p]) {
                s->green = green[p];
                if (ez2_card_msg_green(out, sizeof out, s->green))
                    ezPluginSendTo(k, out);
                C.said_at = now;
            }
            if (!s || s->said == v)
                continue;
            if (ez2_card_msg_speed(out, sizeof out, s->said ? 0 : song, v, rungs))
                ezPluginSendTo(k, out);
            C.paged[k] = 1;
            s->said = v;
            C.said_at = now;
        }
    return any;
}

void cards_play_end(void)
{
    char line[EZ2_CARD_LINE + 1];
    int k;

    if (!C.playing)
        return;
    C.playing = C.duo = 0;
    for (k = 0; k < EZ_PLUGINS; k++)
        if (C.of[k] && ez2_card_msg_speed(line, sizeof line, 0, 0, 0))
            ezPluginSendTo(k, line);
}

/* ---- the credit ----------------------------------------------------------------- */

void cards_credit(int on)
{
    int k;

    for (k = 0; k < EZ2_PLAYERS; k++) {
        if (!on && C.credit) {
            sign_out(&C.side[k], 1);
            if (C.on && (C.side[k].cover.cover.on || C.side[k].cover.lift.on ||
                         C.side[k].cover.combo || C.side[k].cover.judge)) {   /* a player with no card */
                cover_off(&C.side[k]);
                cover_say(&C.side[k]);
            }
        }
        if (on != C.credit)
            C.side[k].since = ezTimeMsF();
    }
    C.credit = on;
}

/* The option layer's own, for the course select or the song select: once. */
void cards_apply_opts(const char *mode_name, SelectOpts *o)
{
    ez2_mode m = ez2_mode_from_name(mode_name);
    Side *s = player(0);

    if (s && !s->opts_done) {
        s->opts_done = 1;
        if (g_p2_join)
            select_opts_part(o);        /* a card is one side's */
        o->note_style = s->card.note_skin;
        o->fader      = s->card.fader;
        o->panel      = s->card.panel;
        o->bga        = s->card.bga;
        if (s->opts.v[EZ2_CARDOPT_ORDER] > 0 && s->opts.v[EZ2_CARDOPT_ORDER] < EZ2_OPT_COUNT)
            o->order = s->opts.v[EZ2_CARDOPT_ORDER];
        if (s->opts.v[EZ2_CARDOPT_AUTO] > 0 && s->opts.v[EZ2_CARDOPT_AUTO] <= 3)
            o->auto_assist = s->opts.v[EZ2_CARDOPT_AUTO];
        if (m >= 0 && m < EZ2_MODE_COUNT && s->card.style[m] < ez2_mode_style_count(m))
            g_mix_style = s->card.style[m];
        g_judge_change = s->card.judge;
    }
    s = player(1);
    if (s && !s->opts_done) {
        s->opts_done = 1;
        if (m == EZ2_MODE_CV2)
            return;                     /* its four dials: cards_apply */
        o->p2.note_style = s->card.note_skin;
        o->p2.fader      = s->card.fader;
        o->p2.panel      = s->card.panel;
        o->p2_bga        = s->card.bga;
        o->p2.black      = s->card.bga > 0;
        if (s->opts.v[EZ2_CARDOPT_ORDER] > 0 && s->opts.v[EZ2_CARDOPT_ORDER] < EZ2_OPT_COUNT)
            o->p2.order = s->opts.v[EZ2_CARDOPT_ORDER];
        if (m >= 0 && m < EZ2_MODE_COUNT && s->card.style[m] < ez2_mode_style_count(m))
            g_mix_style2 = s->card.style[m];
    }
}

/* On the way into each stage's select (or course stage). */
void cards_apply(const char *mode_name, SelectState *st)
{
    ez2_mode m = ez2_mode_from_name(mode_name);
    Side *s, *t;
    ez2_player_opts *two = &st->opts[1];
    SelectOpts o;

    if (C.on)
        cards_tick();                   /* one that came while this was loading */
    s = player(0);
    t = player(1);
    if (!(s && !s->done) && !(t && !t->done))
        return;
    select_opts_get(&o, st);
    cards_apply_opts(mode_name, &o);
    select_opts_set(st, &o);
    if (s && !s->done) {
        s->done = 1;
        if (g_p2_join) {                /* 2P's dial stays where it was */
            if (m == EZ2_MODE_CV2) {
                two->speed_index = two->speed_index < 0 ? 1 : two->speed_index;
                two->note_style  = st->cv2_note;
            } else if (two->speed_pct <= 0) {
                two->speed_pct = st->opts[0].speed_pct > 0 ? st->opts[0].speed_pct
                                                           : EZ2_SPEED_PCT_DEFAULT;
            }
        }
        st->opt_catcher   = s->card.catcher;
        st->opt_catchskin = s->card.catch_skin;
        st->cv2_note      = s->card.note_cv2;
        if (s->card.speed_cv2 >= 0) {
            st->cv2_speed = s->card.speed_cv2;
            st->cv2_speed_first = s->card.speed_cv2 + 1;    /* CV2's page sets its own on its first frame */
        }
        if (m == EZ2_MODE_CATCH) {
            st->opts[0].note_speed = s->card.note_speed_catch;
            if (s->card.speed_catch)
                st->opts[0].speed_pct = s->card.speed_catch;
        } else if (m != EZ2_MODE_CV2) {
            st->opts[0].note_speed = s->card.note_speed;
            if (s->card.speed)
                st->opts[0].speed_pct = s->card.speed;
        }
    }
    if (t && !t->done) {
        t->done = 1;
        if (m == EZ2_MODE_CV2) {
            two->note_style = t->card.note_cv2;
            if (t->card.speed_cv2 >= 0)
                two->speed_index = t->card.speed_cv2;
        } else {
            two->note_speed = t->card.note_speed;
            if (t->card.speed)
                two->speed_pct = t->card.speed;
        }
    }
    ezLogf("card: options applied\n");
}

/* The card's new state, into its file and its reader. */
static void stage_done(Side *s, const PlayResult *r, const ez2_score *sc, long total, int place)
{
    char line[EZ2_CARD_LINE + 1];

    s->card.stages++;
    s->cover_new = 0;
    ez2_card_give(&s->card, &s->opts);
    player_keep(s);
    send(s, ez2_card_msg_options(line, sizeof line, &s->opts), line);
    send(s, ez2_card_msg_skins(line, sizeof line, &s->card), line);
    send(s, ez2_card_msg_result(line, sizeof line, r->id.stem[0] ? r->id.stem : r->id.song,
                                sc->score, ez2_score_grade(sc, total), place), line);
}

/* THE BOOSTS ARE ONE SOUND FOR BOTH PLAYERS: player 1's card has them, or player
 * 2's when it is the only one. */
static Side *boosts_from(void)
{
    Side *s = player(0);

    if (!s || !s->done)
        s = player(1);
    return s && s->done ? s : 0;
}

int cards_in(void)
{
    return C.on && (C.side[0].in || C.side[1].in);
}

const ez2_covers *cards_cover(int p)
{
    static const ez2_covers none;

    return C.on ? &cover_side(p)->cover : &none;
}

void cards_boosts(int *bass, int *treble)
{
    const Side *s = boosts_from();

    *bass   = s ? s->card.bass : 0;
    *treble = s ? s->card.treble : 0;
}

const char *cards_last_song(const char *mode_name, int *cat)
{
    ez2_mode m = ez2_mode_from_name(mode_name);
    Side *s;

    if (C.on)
        cards_tick();                   /* one that came while this was loading */
    s = player(0);
    if (!s || m < 0 || m >= EZ2_MODE_COUNT || !s->card.last[m][0])
        return 0;
    *cat = s->card.last_cat[m] == EZ2_CARD_CAT_OWN ? EZ2_TAB_PLAYER : s->card.last_cat[m];
    return s->card.last[m];
}

int cards_reader(void)
{
    int k, any = C.fake;

    if (C.on)
        cards_tick();
    for (k = 0; k < EZ_PLUGINS; k++)
        any |= C.of[k];
    return C.on && any;
}

unsigned cards_who(void)
{
    unsigned h = 2166136261u;
    int p;

    h = (h ^ (unsigned)(g_p2_join * 2 + g_seat + 1)) * 16777619u;
    for (p = 0; p < EZ2_PLAYERS; p++) {
        const Side *s = player(p);
        const char *c;

        for (c = s ? s->uid : "-"; *c; c++)
            h = (h ^ (unsigned char)*c) * 16777619u;
        for (c = s ? s->card.name : ""; *c; c++)
            h = (h ^ (unsigned char)*c) * 16777619u;
        h = (h ^ 0x100u) * 16777619u;
    }
    return h;
}

void cards_tab_name(int p, char *name, size_t n)
{
    const Side *s = player(p);

    if (s && s->card.name[0])
        snprintf(name, n, "%s", s->card.name);
    else
        snprintf(name, n, "PLAYER %d", (g_p2_join ? p : g_seat ? 1 : 0) + 1);
}

/* Once each, and only what the mode has: a song can have left the library. */
static void played_add(const ez2_songdb *db, const ez2_keymap *m, char *had, const char *key, int *view, int *n,
                       int max)
{
    int at = key[0] ? ez2_keymap_get(m, key) : -1;

    if (at < 0 || had[at] || *n >= max || db->entries[at].steps[0].level <= 0)
        return;
    had[at] = 1;
    view[(*n)++] = at;
}

int cards_played(int p, const char *mode_name, const ez2_songdb *db, int *view, int max)
{
    ez2_mode m = ez2_mode_from_name(mode_name);
    const Side *s = player(p);
    ez2_keymap map;
    char *had;
    int i, n = 0;

    if (!s || m < 0 || m >= EZ2_MODE_COUNT || db->count <= 0 || !ez2_keymap_init(&map, db->count))
        return 0;
    if (s->card.search_on) {
        ez2_search_in in = find_in(s, db, m);

        n = ez2_search_run(&s->shown, &in, view, max);
        if (n > 0) {
            ez2_keymap_free(&map);
            return n;
        }
    }
    had = (char *)calloc((size_t)db->count, 1);
    for (i = 0; had && i < db->count; i++)
        ez2_keymap_put(&map, db->entries[i].key, i);
    if (had) {
        for (i = 0; i < EZ2_CARD_RECENT; i++)
            played_add(db, &map, had, s->card.recent[m][i], view, &n, max);
        /* what a card had before it kept these, and what is older than they are */
        played_add(db, &map, had, s->card.last[m], view, &n, max);
        for (i = s->book.n - 1; i >= 0; i--)
            if (s->book.p[i].mode == (int)m)
                played_add(db, &map, had, s->book.p[i].key, view, &n, max);
    }
    free(had);
    ez2_keymap_free(&map);
    return n;
}

/* A stage was played on these: into the cards, their files and the readers. The
 * speed goes back to `st` too, so the next stage starts at it. */
void cards_stage(const char *mode_name, SelectState *st, const PlayResult *r, const char *song)
{
    ez2_mode m = ez2_mode_from_name(mode_name);
    Side *s = player(0);
    ez2_player_opts two = st->opts[1];
    Side *b = boosts_from();
    int k;

    C.side[0].brought = C.side[1].brought = 0;
    if (b) {
        /* the other card's own stand until somebody presses one */
        const int touched = r->bass != b->card.bass || r->treble != b->card.treble;

        for (k = 0; k < EZ2_PLAYERS; k++) {
            Side *c = player(k);

            if (c && c->done && (c == b || touched)) {
                c->card.bass   = r->bass;
                c->card.treble = r->treble;
            }
        }
    }
    for (k = 0; k < EZ2_PLAYERS && song; k++) {
        Side *c = player(k);

        if (c && c->done && m >= 0 && m < EZ2_MODE_COUNT && strlen(song) < sizeof c->card.last[m]) {
            snprintf(c->card.last[m], sizeof c->card.last[m], "%s", song);
            c->card.last_cat[m] = st->cat >= EZ2_TAB_PLAYER ? EZ2_CARD_CAT_OWN : st->cat;
            ez2_card_played(&c->card, m, song);
        }
    }
    if (s && s->done) {
        s->card.judge = g_judge_change != 0;
        if (m >= 0 && m < EZ2_MODE_COUNT)
            s->card.style[m] = g_mix_style;
        if (m == EZ2_MODE_CV2) {
            s->card.note_cv2  = st->cv2_note;
            s->card.speed_cv2 = r->rung != r->rung_first ? r->rung : st->cv2_speed;
        } else {
            s->card.fader = st->opt_c8;
            s->card.bga   = st->opt_bga;
            if (m == EZ2_MODE_CATCH) {
                s->card.catcher     = st->opt_catcher;
                s->card.catch_skin  = st->opt_catchskin;
                s->card.speed_catch = r->speed_pct;
                s->card.note_speed_catch = r->note_speed;
            } else {
                s->card.note_skin = st->opt_a4 % 12;
                s->card.panel     = st->opt_ee4;
                s->card.speed     = r->speed_pct;
                s->card.note_speed = r->note_speed;
            }
            st->opts[0].speed_pct = r->speed_pct;
            st->opts[0].note_speed = r->note_speed;
        }
        stage_done(s, r, &r->sc, r->t1, r->place);
    }
    s = player(1);
    if (!s || !s->done || !r->duo)
        return;
    if (m == EZ2_MODE_CV2) {
        s->card.note_cv2 = (two.note_style >= 0 ? two.note_style : st->cv2_note) % 2;
        s->card.speed_cv2 = st->opts[1].speed_index = r->rung2;
    } else {
        /* an option the shared layer set last is 1P's counter (playeropts.h) */
        s->card.note_skin = (two.note_style >= 0 ? two.note_style : st->opt_a4) % 12;
        s->card.fader     = two.fader >= 0 ? two.fader : st->opt_c8;
        s->card.panel     = two.panel >= 0 ? two.panel : st->opt_ee4;
        s->card.bga       = st->p2_bga >= 0 ? st->p2_bga : st->opt_bga;
        s->card.speed     = st->opts[1].speed_pct = r->speed_pct2;
        s->card.note_speed = st->opts[1].note_speed = r->note_speed2;
        if (m >= 0 && m < EZ2_MODE_COUNT)
            s->card.style[m] = mix_style(1);
    }
    stage_done(s, r, &r->sc2, r->t2, r->place2);
}

/* The name entry's: what it opens with, and what was typed. */
void cards_name(int side, char *name, size_t n)
{
    Side *s = player(side);

    if (s && !name[0] && s->card.name[0])
        snprintf(name, n, "%s", s->card.name);
}

void cards_named(int side, const char *name)
{
    char t[EZ2_RANK_NAME + 1];
    Side *s = player(side);

    if (!s || strcmp(name, EZ2_RANK_DEFAULT_NAME) == 0)
        return;
    ez2_card_name(name, t);
    if (t[0] && strcmp(t, s->card.name) != 0) {
        snprintf(s->card.name, sizeof s->card.name, "%s", t);
        save_card(s);
    }
}

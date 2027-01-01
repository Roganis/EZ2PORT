/* demo.c - a song that plays itself between two rounds of the title.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * THE PORT'S OWN: the cabinet only loops its title. After a minute of it with
 * nobody there, one of the game's own easy 5K Standard songs, drawn at random,
 * plays by itself for half a minute, on both sides, and the title is back. A START, a coin, a
 * card or TEST ends it at once, and a START is not asked for twice: the title
 * takes it as its own.
 *
 * It is the ordinary play screen (PlayOpts.demo), which then judges for nobody:
 * nothing is saved, placed or told to a reader. */
#include "ez2play.h"

#define EASY      5                     /* the table's level: 124 songs of the game's 436 */
#define DEMO_MODE "StreetMix"
#define BELOW_METER 50.0f               /* the prompt's own place has the battle's meter */

static struct {
    int            read;                /* the table was asked for */
    ez2_songdb     db;                  /* the game's songs alone, nobody's own */
    unsigned char *had;                 /* played since the last round of them all */
    ez2_bga_clip  *press, *coin;
    unsigned       seed;
    int            wait_s, play_s;
} D = { .wait_s = 60, .play_s = 30 };

int g_title_start;

int demo_wait_frames(void)
{
    static int asked;
    const char *e;

    if (!asked) {
        asked = 1;
        e = getenv("EZ2_DEMO_SECONDS");         /* "WAIT,PLAY", for the test */
        if (e && sscanf(e, "%d,%d", &D.wait_s, &D.play_s) >= 1) {
            if (D.wait_s < 1) D.wait_s = 1;
            if (D.play_s < 1) D.play_s = 1;
        }
    }
    return g_cfg.attract_song && !ez2_faithful() ? D.wait_s * 60 : 0;
}

/* xorshift; the clock at the first title says where it begins */
static unsigned draw(void)
{
    if (!D.seed)
        D.seed = ((unsigned)time(0) * 2654435761u ^ (unsigned)ezTimeMs()) | 1u;
    D.seed ^= D.seed << 13;
    D.seed ^= D.seed >> 17;
    D.seed ^= D.seed << 5;
    return D.seed;
}

static int fits(const ez2_song_entry *e)
{
    return e->steps[0].level > 0 && e->steps[0].level <= EASY;
}

/* One not played since every other was; -1 = none left. */
static int draw_song(void)
{
    int i, n = 0, at;

    for (i = 0; i < D.db.count; i++)
        n += fits(&D.db.entries[i]) && !D.had[i];
    if (!n)
        return -1;
    at = (int)(draw() % (unsigned)n);
    for (i = 0; i < D.db.count; i++)
        if (fits(&D.db.entries[i]) && !D.had[i] && at-- == 0)
            break;
    D.had[i] = 1;
    return i;
}

/* PRESS START comes and goes over a song, as the mode select's own does and at
 * its pace (100 frames), but never away. On the title it stands still: that is
 * the game's. */
void demo_draw(int tick)
{
    const int press = ez2_credit_enough(&g_credit) || !D.coin;
    ez2_bga_clip *c = press ? D.press : D.coin;

    if (c && ez2_bga_clip_frames(c) > 0) {
        ezPushShiftY(BELOW_METER);
        ez2_bga_clip_draw_faded(c, tick % ez2_bga_clip_period(c),
                                press ? 0.65f + 0.35f * cosf((float)(tick % 100) * (6.2831853f / 100.0f)) : 1.0f);
        ezPopAnchor();
    }
}

static ez2_bga_clip *prompt(const char *root, const char *ref)
{
    char path[2048];

    return ez2_vfs_resolve(root, ref, path, sizeof path) ? ez2_bga_clip_open(path) : 0;
}

int run_demo(const char *root, const char *exe, int bga, const char *shot)
{
    ez2_song_chart ch[EZ2_SONGDB_STEPS];
    static PlayResult res;              /* two rankings and more: not on the stack */
    PlayOpts o;
    char path[2048];
    int i = -1, tries, n = 0;

    if (!D.read) {
        D.read = 1;
        /* song.bin itself, not ez2_songdb_open_for_mode: that adds the songs a
         * player has put in beside the game's */
        if (ez2_vfs_resolve(root, "system\\" DEMO_MODE "\\song.bin", path, sizeof path) &&
            ez2_songdb_load(path, exe, &D.db) != EZ2_SONGDB_OK)
            D.db.count = 0;
        D.had = D.db.count > 0 ? calloc((size_t)D.db.count, 1) : 0;
    }
    if (!D.had)
        return DEMO_OVER;
    for (tries = 0; tries < 8 && n < 1; tries++) {
        i = draw_song();
        if (i < 0) {
            memset(D.had, 0, (size_t)D.db.count);
            i = draw_song();
        }
        if (i < 0)
            return DEMO_OVER;
        n = ez2_songdb_charts(root, &D.db.entries[i], DEMO_MODE, 1, ch, EZ2_SONGDB_STEPS);
        if (n > 0 && ch[0].tier != 0)
            n = 0;                      /* its easy chart is not there */
    }
    if (n < 1)
        return DEMO_OVER;

    memset(&o, 0, sizeof o);
    memset(&res, 0, sizeof res);
    o.root = root;
    o.exe = exe;
    o.shot = shot;
    o.chart_path = ch[0].path;
    o.rank_key = D.db.entries[i].key;
    o.mode_name = DEMO_MODE;
    o.table_level = ch[0].level;
    o.players = 2;                      /* so whoever comes by sees that two can play (the owner) */
    o.bga = bga;
    o.auto_play = 1;
    o.frame_limit = -1;
    o.gauge_in = -1.0f;
    o.catch_skin = o.catch_player = -1;
    ez2_player_opts_defaults(&o.opts[0]);
    o.opts[0].note_speed = 400;
    o.opts[1] = o.opts[0];
    o.round = 1;                        /* the first stage's "set your speed" is for a player */
    o.demo = D.play_s;

    D.press = prompt(root, "system\\title\\Common\\pressstart.str");
    D.coin = prompt(root, "system\\title\\Common\\InsertCoin.str");
    g_seat = g_p2_join = 0;
    ezInputSeat(0);
    ezInputSolo(EZ_SOLO_OFF);           /* either START */
    reset_chart_state();
    g_screen = "demo";
    trace_screen();
    ezLogf("demo: %s%s\n", D.db.entries[i].key, title_sings() ? "" : ", silent as the title is");
    if (play_chart(&o, &res) != 0)
        res.demo_out = DEMO_OVER;
    ezp_volume_apply();                 /* it went out softly */
    ez2_bga_clip_free(D.press);
    ez2_bga_clip_free(D.coin);
    D.press = D.coin = 0;
    return res.demo_out;
}

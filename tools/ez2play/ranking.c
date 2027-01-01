/* ez2play/ranking.c - the ranking screen and name entry.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 */
#include "ez2play.h"

#include "../../ez2/cfgdir.h"
#include "../../ez2/rankgrade.h"
#include "../../ez2/screenspec.h"
#include "../../ez2/vfs.h"

/* THE ART BY ROLE (screens/ranking.ini, ez2/screenspec.h): every themeable path
 * this file opens goes through SR(), which answers the manifest's path for
 * the role keyed by that literal, or the literal itself. The roles are
 * GENERATED from these literals (tools/screenroles.py), so the manifest is
 * the complete table of what the screen draws; the rules stay here. */
static ez2_screen_spec *g_spec;
#define SR(lit) screen_role_ref(g_spec, (lit))


/* ---- the letters of the machine's scores (ez2/rankgrade.h): read once, written with each */

static ez2_rankgrades g_grades;
static int            g_grades_read;

static int grades_open(char *path, size_t n)
{
    if (ez2_faithful() || !ez2_cfgfile("rankgrades.txt", path, n))
        return 0;
    if (!g_grades_read)
        ez2_rankgrades_load(&g_grades, path);
    g_grades_read = 1;
    return 1;
}

void rank_grade_put(const char *mode, const char *key, int tier, int score, int grade, const ez2_ranking *t)
{
    char path[2048];

    if (grades_open(path, sizeof path) && ez2_rankgrades_put(&g_grades, mode, key, tier, score, grade, t) &&
        (!ez2_vfs_makedirs(path) || !ez2_rankgrades_save(&g_grades, path)))
        fprintf(stderr, "ranking: the letter of a score could not be saved (%s)\n", path);
}

void rank_grades(const char *mode, const char *key, int tier, const ez2_ranking *t, int out[EZ2_RANK_SLOTS])
{
    char path[2048];
    int i;
    const int on = grades_open(path, sizeof path);

    for (i = 0; i < EZ2_RANK_SLOTS; i++)
        out[i] = on ? ez2_rankgrades_of(&g_grades, mode, key, tier, t->slots[i].score) : 0;
}

void rank_art_load(RankArt *a)
{
    static const char order[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789<>()*^_/-;. eb";
    char p[80];
    int i;

    memset(a, 0, sizeof *a);
    for (i = 0; i < 128; i++)
        a->map[i] = -1;
    for (i = 0; i < 10; i++) {
        snprintf(p, sizeof p, SR("system\\ranking\\white_entry_%1d.bmp"), i);
        a->place[i] = screen_texture_load(g_spec, p);
        snprintf(p, sizeof p, SR("system\\ranking\\font\\scfont_%1d.bmp"), i);
        a->score[i] = screen_texture_load(g_spec, p);
    }
    a->place[10] = screen_texture_load(g_spec, SR("system\\ranking\\white_entry_10.bmp"));
    for (i = 0; i < 50 && order[i]; i++) {
        snprintf(p, sizeof p, SR("system\\ranking\\font\\nrf_%02d.bmp"), i);
        a->glyph[i] = screen_texture_load(g_spec, p);
        a->map[(unsigned char)order[i]] = (signed char)i;
    }
}

void rank_art_free(RankArt *a)
{
    int i;

    for (i = 0; i < 11; i++) if (a->place[i]) ezTextureFree(a->place[i]);
    for (i = 0; i < 50; i++) if (a->glyph[i]) ezTextureFree(a->glyph[i]);
    for (i = 0; i < 10; i++) if (a->score[i]) ezTextureFree(a->score[i]);
    memset(a, 0, sizeof *a);
}

/* m4574c0, transcribed: `c` is the ZERO-BASED place. */
void rank_row(const RankArt *a, const ez2_mode_ranking *mr,
                     float x, float y, int c, int white, int alpha)
{
    unsigned color = ((unsigned)alpha << 24) | (white ? 0xffffffu : 0x646464u);
    float cx = x, gx;
    int place = 1000, n = 4, i, q, digit, score;

    ezSetBlend(2, 2);
    do {
        q = (c + 1) / place;
        digit = q % 10;
        if ((q > 0 || place == 1) && a->place[digit])
            draw_texture(a->place[digit], cx, y, 20.0f, 37.0f, color);
        cx += 20.0f;
        place /= 10;
    } while (--n != 0);

    cx -= 5.0f;
    if (a->place[10])
        draw_texture(a->place[10], cx, y, 20.0f, 37.0f, color);
    cx += 12.0f;

    gx = cx;
    for (i = 0; i < 8; i++) {
        unsigned char ch = (c >= 0 && c < EZ2_MODERANK_SLOTS &&
                            i < (int)strlen(mr->name[c]))
                               ? (unsigned char)mr->name[c][i] : 0;

        if (ch && ch < 128 && a->map[ch] >= 0 && a->glyph[(int)a->map[ch]])
            draw_texture(a->glyph[(int)a->map[ch]], gx + 10.0f, y,
                         16.0f, 16.0f, color);
        gx += 16.0f;
    }

    y += 18.0f;
    gx = cx;
    place = 1000000;
    score = (c >= 0 && c < EZ2_MODERANK_SLOTS) ? mr->score[c] : 0;
    n = 7;
    do {
        digit = score / place;
        if (digit > 10)
            digit = 0;
        if (a->score[digit % 10])
            draw_texture(a->score[digit % 10], gx + 10.0f, y,
                         19.0f, 18.0f, color);
        score -= digit * place;
        gx += 18.0f;
        place /= 10;
    } while (--n != 0);
}

/* One column - m459870 @0x459870, BOTH halves. The function is one source
 * written twice, switched on countListA(): a single field gets base 189, a
 * bottom edge of 465 and two rows of lead; two fields get 129 / 451 / three
 * rows of lead plus the pair of masking bars that clip the strips above 129
 * and below 444. `sel` is that side's own place, drawn WHITE, and `alpha`
 * is the screen's fade-in - both were fixed in the port before. */
static void rank_column(const RankArt *a, const ez2_mode_ranking *mr,
                        float x, float t, int sel, int alpha, int two_up)
{
    float base = two_up ? 129.0f : 189.0f;
    float edge = two_up ? 451.0f : 465.0f;
    float pin  = two_up ? 138.0f : 92.0f;
    int   lead = two_up ? 3 : 2;
    int   row = (int)t / 46 - lead;
    float y = (float)((int)(t * 0.0217391308f) * 46) + (base - t);

    if (pin > t) {
        y = base;
        row = 0;
    }
    while (edge > y) {
        if (row >= 0 && row < EZ2_MODERANK_SLOTS)
            rank_row(a, mr, x, y, row, row == sel, alpha);
        y += 46.0f;
        row++;
    }
    if (two_up) {
        /* m459870's tail2: the two-up copy paints over the strips the
         * columns would otherwise run into. */
        ezSetBlend(9, 1);
        ezPushAnchor(EZ_ANCHOR_CANVAS);
        {
            int cw = SCREEN_W, ch = SCREEN_H;
            ezGetCanvas(&cw, &ch);
            ezFillRect(0, 0, cw, 129, 0xff000000);
            ezFillRect(0, 444, cw, ch - 444, 0xff000000);
        }
        ezPopAnchor();
        ezSetBlend(5, 6);
    }
}

/* ---- the ranking board and the name entry as a skin's data ---------------
 * (SKIN-EDITOR-ROADMAP.md A2, A3). Both read ranking.ini, so one skin draws
 * both: `Menu page` 0 is the board, 1 the name entry. The board's rows are
 * the list `Ranking` - offset the row from the top of the scrolled window,
 * values score / place / 1 for the session's own row / the rows' alpha
 * 0..255, word name (the 16 named rows). The entry's wheel is the list
 * `Letters` - offset from the picked letter in letters, values 1 for the
 * picked one / the glyph's number. */
static void ranking_scene_feed(menu_scene *m, const ez2_mode_ranking *mr, const char *mode_name,
                               float t, int place, int alpha, int two_up)
{
    ez2_scene *s = menu_scene_raw(m);
    EzsItem items[16];
    int first = (int)(t / 46.0f), c, n = 0;

    menu_scene_signal(m, EZS_SIG_MENU_PAGE, 0.0f);
    menu_scene_signal(m, EZS_SIG_MODE, (float)ez2_mode_from_name(mode_name));
    menu_scene_signal(m, EZS_SIG_RANK_PLACE,
                      place < EZ2_MODERANK_SLOTS ? (float)(place + 1) : 0.0f);
    menu_scene_signal(m, EZS_SIG_RANK_SCROLL, t / 46.0f);
    menu_scene_signal(m, EZS_SIG_P2 + EZS_SIG_SEATED, two_up ? 1.0f : 0.0f);
    if (!s || !ez2_scene_wants_list(s, "Ranking"))
        return;
    /* rank_column's rows: pinned until the scroll passes its two rows of
     * lead (92), then scrolling with it - row c at 189 + 46c - (t - 92) */
    for (c = first - 2; c < first + 12 && n < 16; c++) {
        if (c < 0 || c >= EZ2_MODERANK_SLOTS)
            continue;
        memset(&items[n], 0, sizeof items[n]);
        items[n].offset = (float)c - (t > 92.0f ? t : 92.0f) / 46.0f;
        items[n].index = c;
        items[n].value[0] = (float)mr->score[c];
        items[n].value[1] = (float)(c + 1);
        items[n].value[2] = c == place ? 1.0f : 0.0f;
        items[n].value[3] = (float)alpha;
        n++;
    }
    ez2_scene_list(s, "Ranking", items, n);
    for (c = 0; c < n; c++)
        ez2_scene_item_word(s, "Ranking", c, "name", mr->name[items[c].index]);
}

/* A picker glyph as a word for a skin (`{item.letter}`): the character, or
 * the slots' names - END and DEL (the charset's 'e' and 'b'), SPACE. */
static const char *entry_letter_word(const char *charset, int i)
{
    static char one[50][2];

    if (i < 0 || i >= 50)
        return "";
    switch (charset[i]) {
    case 'e': return "END";
    case 'b': return "DEL";
    case ' ': return "SPACE";
    default:
        one[i][0] = charset[i];
        one[i][1] = 0;
        return one[i];
    }
}

/* THE TWO FACES OF ONE SCREEN (RankingDirector, on g_1b2f024). `channel` 0 is
 * the keys modes' name entry. A course's key is the radio runners' face, once
 * at the course's end (moderunner.cpp:1124): the COURSE'S OWN board,
 * ranking_<mode>_<channel>.bin, fades in at the right with the total already
 * in its row, scrolls to that row, and the name is typed into it - whatever
 * the last song did in its own five. The port showed the mode's board for four
 * seconds, asked for a name only when the last song had placed, and wrote the
 * total nowhere (the owner, cabinet 2026-12-23). The caller writes.
 *
 * NAME_KNOWN for `seat`: `name_io` is a card's, and nobody is asked. The
 * course's board stays, with the name in its row, for NAME_SHOWN seconds or
 * until a white key or START. */
#define NAME_SHOWN 5

/* TotalUp_int.str and TotalUp_Loop.str without what asks for a name: the box and
 * the keys' panel are rows 1 to 4, and the words are the upper part of the
 * board's own heading, 12 and 15. */
static void draw_board_known(ez2_bga_clip *c, int frame)
{
    ez2_bga_blit b;
    int i, n = ez2_bga_clip_layers(c);

    for (i = 5; i < n; i++) {
        if (!ez2_bga_clip_blit(c, frame, i, &b) || b.clear || b.tex == 0)
            continue;
        if (i == 12 || i == 15) {
            const float cut = 60.0f / 128.0f, h = b.xy[7] - b.xy[1];

            b.xy[1] += h * cut;
            b.xy[3] += h * cut;
            b.uv[1] += b.uv[3] * cut;
            b.uv[3] *= 1.0f - cut;
        }
        ezSetCombiner(b.stage);
        ezSetBlend(b.src, b.dst);
        ezBindTexture(0, b.tex);
        ezDrawQuad(b.xy, b.uv, b.argb);
    }
    ezBindTexture(0, 0);
    ezSetCombiner(0);
    ezSetBlend(5, 6);
}

int run_name_entry(const char *root, const char *mode_name,
                          const char *channel, int seat, char *name_io, size_t name_n, long session_score,
                          int frame_limit, const char *shot)
{
    int scene_drew = 0;
    /* both panels write (core.c); or, with two seated, only `seat`'s own */
    const int wide = seat < 0 && menu_wide(mode_name), known = seat == NAME_KNOWN;
    g_screen = channel ? "ranking" : "name"; trace_screen();
    g_spec = screen_spec_reload(g_spec, "ranking.ini");
    /* A theme's scene, as on the ranking board: the movie carries the words
     * "PLEASE ENTER YOUR NAME", so it stays native in the middle and the
     * scene takes the side columns. */
    menu_scene *msc = menu_skin_open(g_spec);
    int msc_pos = -1, msc_wi = -1;
    /* The game's own picker charset - kEntryChars @0x4ae454, fifty
     * characters, one per r_fon_%02d glyph; 48 and 49 are the END and DEL
     * slots the wheel clamps to, never typed. */
    static const char charset[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789<>()*^_/-;. eb";
    ez2_mode_ranking mr;
    char name[EZ2_RANK_NAME + 1], snd[2048];
    EzSound *bgm = 0, *sfx_turn = 0, *sfx_move = 0, *sfx_ok = 0;
    /* THE BOARD, the course face's column (m459870 at x = 400): ninety-nine
     * rows, this session's own one white, the letters landing in it as they
     * are typed. `1p_name.str` is the bar beside it. */
    RankArt art;
    int place, calpha = 0;
    float t = 0.0f;           /* f109b58, the course board's scroll */
    int cstate = 1;           /* update2's states 1 fade, 2 scroll, 3 entry */
    int entry_at = -1;        /* the face's frame its entry opened on */
    EzSound *sfx_fall = 0;
    ez2_bga_clip *bgclip = 0;
    /* m459bc0's two copies: the name's column, how much of the wheel shows,
     * and the clock's two digits (update @0x45a290) */
    const float name_x = channel ? 34.0f : 159.0f;
    const float wheel_to = channel ? 120.0f : 150.0f;
    const float ones_x = channel ? 333.0f : 196.0f;
    const float tens_x = channel ? 322.0f : 186.0f;
    /* THE VRANKING FACE - RankingDirector's ctor @0x457a90 under
     * g_1b2f024 (rankingctor.cpp:843-866): Bg\Vranking_bg.spv behind,
     * VRanking\VrankingBG_1.str over it (once, held), vranking_int.str
     * once then vranking_loop.str looped - both with
     * VRanking\Modeicon\icon_<mode>.bmp in cell 8 (update @0x45a290's
     * first two lines) - 1p_name.str looped, and TT_RankCusor.str parked
     * at (x - 10, 209) under the wheel (m459bc0 @0x459bc0). The port drew
     * the plain ranking set here (SCREEN-AUDIT.md 7.4). */
    ez2_bga_clip *bg1 = 0, *intro = 0, *loop = 0, *namepanel = 0, *cursor = 0;
    ez2_bga_video *bgvid = 0;
    EzTexture *tfont[10];
    /* f109ddc = 0x28: forty seconds, one down per sixty ticks; at zero
     * rank.wav plays and the name confirms as typed (rankingtick.cpp:
     * 175-188). Two 32x32 digits of VRanking\Font\time_%d at (186,330)
     * and (196,330), additive (rankingupdate.cpp:183-196). */
    int secs = 40, subsec = 0;
    /* THE GAME'S OWN PICKER (m45aaf0 @0x45aaf0 / the overlay m459bc0
     * @0x459bc0): a glyph WHEEL on a 5000-unit eased ring picks, the white
     * keys TYPE - a typewriter, not a per-slot editor. `wi` is the wheel
     * index into the 50 r_fon glyphs (48 = END, 49 = DEL - the specials the
     * eighth character clamps the wheel to), `wt` the eased scroll. */
    EzTexture *rfon[50];
    float wt = 0.0f;
    int wi = 0;
    int frames = 0, pos = 0, i;
    /* State 1's fade: f109b44 += 10 a tick to 255, 26 ticks; the face's
     * state 3 (the cursor, the countdown) begins after it. */
    enum { RANK_FADE_IN = 26 };
    int tramp = 0;            /* f109b30, the digits' grey ramp */
    int entry_fl = -1;        /* frames since the entry face opened */
    Fade fd;

    scene_mode_words(menu_scene_raw(msc), (int)ez2_mode_from_name(mode_name));
    fade_reset(&fd);
    /* State 1 fades in at +10 a tick (f109b44), state 4 out at -10
     * (f109da4): 26 frames each. */
    fd.in_frames = 26;
    fd.out_frames = 26;

    /* A duo session reads the game's own second spelling -
     * ranking_<mode>_battle.bin (RankingDirector's ctor @0x457a90). */
    ez2_mode_ranking_load(root, mode_name, channel, g_p2_join, &mr);
    rank_art_load(&art);
    place = ez2_mode_ranking_place(&mr, session_score);
    if (place < EZ2_MODERANK_SLOTS) {
        /* The ctor's table copy holds the session at its place - the rows
         * below shift down one (never written back from here; the write is
         * m4570a0's / m456b20's at the fade's end). */
        int r;

        for (r = EZ2_MODERANK_SLOTS - 1; r > place; r--)
            mr.score[r] = mr.score[r - 1];
        for (r = EZ2_MODERANK_SLOTS - 1; r > place; r--)
            memcpy(mr.name[r], mr.name[r - 1], sizeof mr.name[r]);
        mr.score[place] = (int)session_score;
        memset(mr.name[place], ' ', EZ2_RANK_NAME);
        mr.name[place][EZ2_RANK_NAME] = 0;
    }

    /* The screen's own scenery and sounds, per the RankingDirector ctor's
     * manifest @0x457a90: rankingbg.str behind everything, and the move /
     * next / rank samples on the picker's actions. */
    if (ez2_vfs_resolve(root, channel ? SR("system\\ranking\\BG\\Ranking_bg.spv")
                                      : SR("system\\ranking\\bg\\VRanking_bg.spv"),
                        snd, sizeof snd))
        bgvid = ez2_bga_video_open(snd);
    if (!channel &&
        ez2_vfs_resolve(root, SR("system\\ranking\\VRanking\\VRankingBG_1.str"),
                        snd, sizeof snd))
        bg1 = screen_clip_load(g_spec, snd);
    if (channel && ez2_vfs_resolve(root, SR("system\\ranking\\BG\\rankingbg.str"),
                                   snd, sizeof snd))
        bgclip = screen_clip_load(g_spec, snd);
    if (ez2_vfs_resolve(root, channel ? SR("system\\ranking\\TotalUp_int.str")
                                      : SR("system\\ranking\\VRanking\\vranking_int.str"),
                        snd, sizeof snd))
        intro = screen_clip_load(g_spec, snd);
    if (ez2_vfs_resolve(root, channel ? SR("system\\ranking\\TotalUp_Loop.str")
                                      : SR("system\\ranking\\VRanking\\vranking_loop.str"),
                        snd, sizeof snd))
        loop = screen_clip_load(g_spec, snd);
    if (ez2_vfs_resolve(root, SR("system\\ranking\\1p_name.str"),
                        snd, sizeof snd))
        namepanel = screen_clip_load(g_spec, snd);
    if (ez2_vfs_resolve(root, SR("system\\ranking\\TT_RankCusor.str"),
                        snd, sizeof snd))
        cursor = screen_clip_load(g_spec, snd);
    {
        char icon[160];

        snprintf(icon, sizeof icon,
                 SR("system\\Ranking\\VRanking\\Modeicon\\icon_%s.bmp"),
                 mode_name);
        if (intro) ez2_bga_clip_set_texture(intro, 8, 0, icon);
        if (loop)  ez2_bga_clip_set_texture(loop, 8, 0, icon);
        for (i = 0; i < 10; i++) {
            snprintf(icon, sizeof icon,
                     SR("system\\Ranking\\VRanking\\Font\\time_%d.bmp"), i);
            tfont[i] = screen_texture_load(g_spec, icon);
        }
    }
    if (ez2_vfs_resolve(root, SR("system\\ranking\\rankingmove.ssf"),
                        snd, sizeof snd))
        sfx_turn = ezSoundLoad(snd);
    if (ez2_vfs_resolve(root, SR("system\\ranking\\rankingnext.ssf"),
                        snd, sizeof snd))
        sfx_move = ezSoundLoad(snd);
    if (ez2_vfs_resolve(root, SR("system\\ranking\\rank.ssf"),
                        snd, sizeof snd))
        sfx_ok = ezSoundLoad(snd);
    /* the tick of every row the scroll crosses */
    if (channel &&
        (ez2_vfs_resolve(root, SR("system\\ranking\\rankingfall.ssf"), snd, sizeof snd) ||
         ez2_vfs_resolve(root, SR("system\\ranking\\rankingfall.wav"), snd, sizeof snd)))
        sfx_fall = ezSoundLoad(snd);
    {
        char rp[80];

        for (i = 0; i < 50; i++) {
            snprintf(rp, sizeof rp,
                     SR("system\\ranking\\VRanking\\Font\\r_fon_%02d.bmp"), i);
            rfon[i] = screen_texture_load(g_spec, rp);
        }
    }
    /* The typewriter starts EMPTY - eight spaces, the cursor at the head;
     * the untouched/all-'A' name is rewritten to the default on the way
     * out (m45aaf0's own easter egg). */
    snprintf(name, sizeof name, "%-8.8s", "");
    /* BUT A NAME ENTERED EARLIER THIS CREDIT COMES BACK FILLED IN. The
     * ctor @0x457a90 (rankingctor.cpp:653-673) copies the player node's
     * name into the row when its entered flag (f228) is set, parks the
     * cursor at 8 and the wheel on END (f109db0 = 8, f109da8 = 0x30) - so
     * the second stage's entry opens showing the first stage's name and
     * a single white key confirms it; DEL still backs it out to edit. The
     * caller hands that name in through name_io; an empty one is a fresh
     * credit. (The owner, cabinet 2026-09-12: "DJ name needs to stay
     * between stages after song result".) */
    if (name_io && name_io[0]) {
        snprintf(name, sizeof name, "%-8.8s", name_io);
        pos = 8;
        wi = 48;
        wt = 4800.0f;
    }

    if (ez2_vfs_resolve(root, SR("system\\ranking\\ranking_bgm.wav"),
                        snd, sizeof snd) ||
        ez2_vfs_resolve(root, SR("system\\ranking\\Ranking_bgm.ssf"),
                        snd, sizeof snd))
        bgm = ezSoundLoad(snd);
    if (bgm)
        ezSoundPlay(bgm, 1);

    while (ezPlatformPump()) {
        EzInputEvent ev[32];
        int nev, k, done = 0;

        if (fade_gone(&fd, frames))
            break;
        if (frame_limit >= 0 && frames >= frame_limit)
            break;

        /* The wheel's ease - m45aaf0's tail: a third of the ring-shortest
         * way over the 5000-unit ring, the one-unit snaps, the rewrap. */
        {
            float target = (float)wi * 100.0f;
            float dd = target - wt;

            if (dd > 2500.0f)
                wt -= (5000.0f - dd) * (1.0f / 3.0f);
            else if (-2500.0f > dd)
                wt += (dd + 5000.0f) * (1.0f / 3.0f);
            else
                wt += dd * (1.0f / 3.0f);
            if (1.0f > dd && dd > -1.0f)
                wt = target;
            if (-4999.0f > dd && dd > -5001.0f)
                wt = target;
            if (wt > 5000.0f)
                wt -= 5000.0f;
            if (0.0f > wt)
                wt += 5000.0f;
        }

        if (msc) {
            ez2_scene *rs = menu_scene_raw(msc);
            char typed[EZ2_RANK_NAME + 1];
            int k2;

            for (k2 = 0; k2 < 8; k2++)
                typed[k2] = k2 < pos ? name[k2] : ' ';
            typed[8] = 0;
            /* a course's board is the skin's page 0 until its entry opens */
            if (channel && (entry_at < 0 || known))
                ranking_scene_feed(msc, &mr, mode_name, t, place, calpha, 0);
            else
                menu_scene_signal(msc, EZS_SIG_MENU_PAGE, 1.0f);
            menu_scene_signal(msc, EZS_SIG_MODE, (float)ez2_mode_from_name(mode_name));
            menu_scene_signal(msc, EZS_SIG_NAME_CURSOR, (float)(pos < 8 ? pos : 8));
            menu_scene_signal(msc, EZS_SIG_NAME_WHEEL, (float)wi);
            menu_scene_signal(msc, EZS_SIG_NAME_WHEEL_POS, wt / 100.0f);
            menu_scene_signal(msc, EZS_SIG_COUNTDOWN, (float)secs);
            menu_scene_signal(msc, EZS_SIG_LEAVING, fd.leave_at >= 0 ? 1.0f : 0.0f);
            menu_scene_signal(msc, EZS_SIG_CREDIT_SHOWN, 1.0f);
            menu_scene_word(msc, "name", typed);
            if (msc_wi >= 0 && wi != msc_wi)
                menu_scene_event(msc, EZS_HIT_MENU_MOVE);
            if (msc_pos >= 0 && pos != msc_pos)
                menu_scene_event(msc, EZS_HIT_NAME_TYPE);
            msc_wi = wi;
            msc_pos = pos;
            if (rs && ez2_scene_wants_list(rs, "Letters")) {
                EzsItem it[8];
                int g2, n2 = 0;

                for (g2 = 0; g2 < 50 && n2 < 8; g2++) {
                    float rp = (float)g2 * 100.0f - wt;

                    if (rp > 2500.0f) rp -= 5000.0f;
                    if (-2500.0f > rp) rp += 5000.0f;
                    if (!(150.0f > rp && rp > -50.0f))
                        continue;
                    memset(&it[n2], 0, sizeof it[n2]);
                    it[n2].offset = rp / 100.0f;
                    it[n2].index = g2;
                    it[n2].value[0] = g2 == wi ? 1.0f : 0.0f;
                    it[n2].value[1] = (float)g2;
                    n2++;
                }
                ez2_scene_list(rs, "Letters", it, n2);
                for (g2 = 0; g2 < n2; g2++)
                    ez2_scene_item_word(rs, "Letters", g2, "letter",
                                        entry_letter_word(charset, it[g2].index));
            }
            /* THE NAME'S SLOTS, for a skin's own name line: the eight
             * letters as typed, one entry a slot (offset = the slot), value
             * 0 1 at the cursor's, value 1 1 once typed; word letter */
            if (rs && ez2_scene_wants_list(rs, "Name letters")) {
                EzsItem it[8];
                char one[8][2];
                int g2;

                for (g2 = 0; g2 < 8; g2++) {
                    memset(&it[g2], 0, sizeof it[g2]);
                    it[g2].offset = (float)g2;
                    it[g2].index = g2;
                    it[g2].value[0] = g2 == pos ? 1.0f : 0.0f;
                    it[g2].value[1] = g2 < pos ? 1.0f : 0.0f;
                    one[g2][0] = g2 < pos ? name[g2] : 0;
                    one[g2][1] = 0;
                }
                ez2_scene_list(rs, "Name letters", it, 8);
                for (g2 = 0; g2 < 8; g2++)
                    ez2_scene_item_word(rs, "Name letters", g2, "letter", one[g2]);
            }
            /* THE WHOLE WHEEL, for a skin's own picker: every glyph, its
             * offset from the eased pick wrapped to -25..25 letters (the
             * classic window above shows two) */
            if (rs && ez2_scene_wants_list(rs, "Letter wheel")) {
                EzsItem it[50];
                int g2;

                for (g2 = 0; g2 < 50; g2++) {
                    float rp = (float)g2 * 100.0f - wt;

                    if (rp > 2500.0f) rp -= 5000.0f;
                    if (-2500.0f > rp) rp += 5000.0f;
                    memset(&it[g2], 0, sizeof it[g2]);
                    it[g2].offset = rp / 100.0f;
                    it[g2].index = g2;
                    it[g2].value[0] = g2 == wi ? 1.0f : 0.0f;
                    it[g2].value[1] = (float)g2;
                }
                ez2_scene_list(rs, "Letter wheel", it, 50);
                for (g2 = 0; g2 < 50; g2++)
                    ez2_scene_item_word(rs, "Letter wheel", g2, "letter",
                                        entry_letter_word(charset, g2));
            }
            if (menu_scene_is_skin(msc))
                menu_scene_movie(msc, channel && (entry_at < 0 || known)
                                          ? "movie.system/ranking/bg/ranking_bg.spv"
                                          : "movie.system/ranking/bg/vranking_bg.spv",
                                 bgvid, frames / 60.0);
            {
                /* THE DECK (the arms below): the turntable picks a letter, a
                 * white key types it, a blue one rubs one out, START takes
                 * the name - once the entry is up and until it leaves */
                DeckHints dh;
                int side;

                deck_hints_clear(&dh);
                for (side = 0; side < (wide ? 2 : 1) && entry_at >= 0 &&
                               fd.leave_at < 0 && !known; side++) {
                    unsigned char *c = dh.side[side];

                    c[DECK_TT] = EZS_ACT_MOVE;
                    c[DECK_KEY1] = c[DECK_KEY1 + 2] = c[DECK_KEY1 + 4] = EZS_ACT_LETTER;
                    c[DECK_KEY1 + 1] = c[DECK_KEY1 + 3] = EZS_ACT_DELETE;
                    c[DECK_START] = EZS_ACT_DECIDE;
                }
                menu_scene_deck(msc, &dh);
            }
        }
        ezBeginFrame();
        fill_screen(0xff101018);
        if (menu_skin_draw(msc)) {
            /* the face's clock, which the input waits on, runs without its
             * drawing: state 3 from the intro's end */
            int ni = intro && ez2_bga_clip_frames(intro) > 0 ? ez2_bga_clip_period(intro) : 0;

            if (frames >= ni)
                entry_fl = frames - ni;
            if (!channel && entry_fl >= RANK_FADE_IN && entry_at < 0)
                entry_at = RANK_FADE_IN;
            goto entry_skinned;
        }
        scene_drew = menu_scene_draw(msc);
        /* THIS SCREEN'S MOVIE IS ITSELF A LAYOUT. It carries the words
         * "PROFILE / PLEASE ENTER YOUR NAME" in its own frames, so covering
         * it scales the instruction this screen exists to give off the top
         * of the canvas. A movie is opaque, though, so it can fill the
         * gutters and still be shown native in the middle: the scaled copy
         * clipped to the two side columns, the real one over it. No crop, no
         * black. (The play field's BGA does the same thing under
         * --bga-mode backdrop; see ../WIDESCREEN.md 6e.) */
        if (bgvid) {
            int cw = SCREEN_W, ch = SCREEN_H, half;

            ezGetCanvas(&cw, &ch);
            half = (cw - SCREEN_W) / 2;
            /* The real frame first - this is the call that decodes - then the
             * scaled copy into the two side columns. The second pass goes
             * through redraw, not draw: draw only paints when the decoder
             * produced a new picture, so calling it three times in a frame
             * paints once. */
            ez2_bga_video_draw(bgvid, frames / 60.0);
            if (bgclip && ez2_bga_clip_frames(bgclip) > 0)
                ez2_bga_clip_draw(bgclip, frames % ez2_bga_clip_period(bgclip));
            /* And no gutter pass under ui-mode cover - the base anchor
             * already covered the canvas with the draw above; a second copy
             * is redundant work at best (see the ranking screen). */
            if (!scene_drew && g_ui_anchor != EZ2_ANCHOR_COVER &&
                g_bg_anchor == EZ2_ANCHOR_COVER && half > 0) {
                ezPushAnchor(EZ_ANCHOR_COVER);
                for (i = 0; i < 2; i++) {
                    if (i == 0)
                        ezSetClipRect(0, 0, half, ch);
                    else
                        ezSetClipRect(half + SCREEN_W, 0, cw - half - SCREEN_W, ch);
                    ez2_bga_video_redraw(bgvid);
                    if (bgclip && ez2_bga_clip_frames(bgclip) > 0)
                        ez2_bga_clip_draw(bgclip, frames % ez2_bga_clip_period(bgclip));
                }
                ezClearClip();
                ezPopAnchor();
            }
        }
        /* update @0x45a290's order under the flag: the movie, VrankingBG_1
         * (held on its last frame), then in state 0 vranking_int until it
         * is done, and from state 1 the overlay, vranking_loop, the cursor
         * chart, 1p_name and the digits. */
        if (bg1 && ez2_bga_clip_frames(bg1) > 0) {
            int nb = ez2_bga_clip_frames(bg1);

            /* its scanline veil dims the whole backdrop, a wide one too */
            draw_clip_wide(bg1, frames < nb ? frames : nb - 1);
        }
        /* The intro runs its PERIOD - the state-0 tick leaves on isDone,
         * which is the tick after the last key (scene/bga.c, the last+1
         * rule), so the face opens one frame later than the clip's count
         * (measured: entry frame 31 on the original, 30 on the port). */
        if (intro && ez2_bga_clip_frames(intro) > 0 &&
            frames < ez2_bga_clip_period(intro)) {
            int ni = ez2_bga_clip_frames(intro);

            if (channel && known)
                draw_board_known(intro, frames < ni ? frames : ni);
            else if (channel)
                draw_clip_page(intro, frames < ni ? frames : ni, 4.0f);
            else
                ez2_bga_clip_draw(intro, frames < ni ? frames : ni);
        } else {
            int ni = intro ? ez2_bga_clip_period(intro) : 0;
            int fl = frames - ni;

        /* THE COLUMN IS THE COURSE FACE'S. update @0x45a290's state 3 under
         * the flag draws m459bc0 - the wheel overlay - then vranking_loop
         * and the digits, and never m459870, the column at x = 400; the port
         * drew it behind the keys modes' entry and it read as a ranking
         * layout that is not in the game (the owner, 2026-09-05). On a
         * course it is there from the fade on, the loop under it, and the
         * letters land in the session's row as they are typed. */
        if (place < EZ2_MODERANK_SLOTS) {
            memset(mr.name[place], ' ', EZ2_RANK_NAME);
            memcpy(mr.name[place], name, (size_t)(pos < 8 ? pos : 8));
            mr.name[place][EZ2_RANK_NAME] = 0;
        }
        if (channel) {
            if (loop && known && ez2_bga_clip_frames(loop) > 0)
                draw_board_known(loop, fl % ez2_bga_clip_period(loop));
            else if (loop && ez2_bga_clip_frames(loop) > 0)
                draw_clip_page(loop, fl % ez2_bga_clip_period(loop), 4.0f);
            rank_column(&art, &mr, 400.0f, t, place, calpha, 0);
        }
        /* The overlay, m459bc0's own numbers: the typed glyphs 64x64 across
         * y=221 from x=159 (34 on a course) at a 40 stride, and the glyph wheel at the
         * cursor's column - the ring position scaled by 0.45 into the
         * (-50, 150) band, the picked glyph the brighter grey (the additive
         * blend is what makes the greys glow on the cabinet). */
        {
            float gx = name_x, wx;
            int g;

            /* ALL EIGHT SLOTS, EVERY FRAME. m459bc0 walks i = 0..7 and
             * draws m_glyphMap[row.name[i]] for each - the row's name is
             * eight SPACES before anything is typed, and the space is glyph
             * 47, the underscore-like placeholder (measured: eight r_fon_47
             * at x 158.5 + 40i on every entry frame). The port drew only the
             * typed ones. */
            ezSetBlend(2, 2);
            for (i = 0; i < 8 && !known; i++, gx += 40.0f) {
                const char *at = strchr(charset, i < pos ? name[i] : ' ');

                g = at ? (int)(at - charset) : -1;
                if (g >= 0 && g < 50 && rfon[g])
                    draw_texture(rfon[g], gx, 221.0f, 64.0f, 64.0f,
                                 0xffffffff);
            }
            /* `x = f109db0[winner] * 40 + 159` - the column walks to slot
             * 8 with eight typed, not 7 (rankingwheel.cpp:52). */
            wx = name_x + (float)(pos < 8 ? pos : 8) * 40.0f;
            for (g = 0; g < 50 && !known; g++) {
                float rp = (float)g * 100.0f - wt;

                if (rp > 2500.0f)
                    rp -= 5000.0f;
                if (-2500.0f > rp)
                    rp += 5000.0f;
                if (wheel_to > rp && rp > -50.0f && rfon[g])
                    draw_texture(rfon[g], wx, rp * 0.45f + 221.0f,
                                 64.0f, 64.0f,
                                 g == wi ? 0xff646464u : 0xff323232u);
            }
            if (!channel && loop && ez2_bga_clip_frames(loop) > 0)
                ez2_bga_clip_draw(loop, fl % ez2_bga_clip_period(loop));
            /* THE CURSOR CHART TICKS IN STATE 3 ONLY (update @0x45a290:
             * m_152c.m403940() sits in case 3, not in cases 1/2), and the
             * VRanking face goes 1 -> 3 after state 1's 26-frame fade
             * (f109b44 += 10 to 255). Measured: the wheel from entry frame
             * 31 of play5k_hits, the cursor from 57. 1p_name.str, the bar
             * beside the board's row, is the course face's alone. */
            if (!channel && fl >= RANK_FADE_IN && entry_at < 0)
                entry_at = RANK_FADE_IN;
            if (entry_at >= 0 && !known && cursor && ez2_bga_clip_frames(cursor) > 0)
                ez2_bga_clip_draw_at(cursor,
                                     (fl - entry_at) % ez2_bga_clip_period(cursor),
                                     wx - 10.0f, 209.0f);
            if (channel && namepanel && ez2_bga_clip_frames(namepanel) > 0)
                draw_clip_page(namepanel, fl % ez2_bga_clip_period(namepanel), 0.0f);
            /* THE DIGITS' WORD HAS NO ALPHA: states 1/2 build it as
             * f109b30 << 16 | << 8 | f109b30 (the +9 a frame ramp, alpha
             * byte 0), state 3 passes 0xffffff. Additive, so the alpha is
             * moot on the picture and the ramp is the fade. */
            {
                unsigned int tcol;

                /* += 9 BEFORE the draw (update @0x45a290 case 1: m459bc0,
                 * the loop's tick, f109b30 += 9, then the digits), so the
                 * face's first frame already shows 09. */
                if (entry_at < 0) {
                    tramp += 9;
                    if (tramp > 255)
                        tramp = 255;
                }
                tcol = entry_at >= 0 ? 0x00ffffffu
                    : (unsigned int)((tramp << 16) | (tramp << 8) | tramp);
                ezSetBlend(2, 2);
                if (tfont[secs % 10] && !known)
                    draw_texture(tfont[secs % 10], ones_x, 330.0f, 32.0f, 32.0f,
                                 tcol);
                if (tfont[secs / 10 % 10] && !known)
                    draw_texture(tfont[secs / 10 % 10], tens_x, 330.0f, 32.0f,
                                 32.0f, tcol);
                ezSetBlend(5, 6);
                entry_fl = fl;
            }
        }
        }

        credit_plate_draw(root);
        if (seat >= 0)          /* whose name it is */
            seat_name_draw(seat);
entry_skinned:
        draw_fade(fade_level(&fd, frames));
        ezEndFrame();
        if (channel || (frame_limit > 0 && frames == frame_limit - 1))
            take_shot(shot);      /* --screen ranking --shot-skip N: any frame */
        ezPresent();
        frames++;

        /* A COURSE'S STATES 1 AND 2 (update2 @0x45bc30): the rows fade in ten
         * steps a tick, then the scroll runs to the session's own place, 46
         * pixels a row - times 1.5 + 0.2 below half way, half of what is left
         * past it - with rankingfall at every row crossed. The entry opens
         * when it is there. */
        if (channel && entry_fl >= 0 && cstate == 1) {
            calpha += 10;
            if (calpha > 255) {
                calpha = 255;
                cstate = 2;
            }
        } else if (channel && cstate == 2) {
            const float target = place < EZ2_MODERANK_SLOTS ? (float)place * 46.0f : t;
            const int was = (int)t / 46;

            t = target * 0.5f > t ? t * 1.5f + 0.2f : (target - t) * 0.5f + t;
            if (target - t < 0.5f)
                t = target;
            if ((int)t / 46 != was) {
                if (sfx_fall) { ezSoundStop(sfx_fall); ezSoundPlay(sfx_fall, 0); }
                menu_scene_event(msc, EZS_HIT_RANK_ROW);
            }
            if (t == target) {
                cstate = 3;
                entry_at = entry_fl + 1;
                if (known)
                    secs = NAME_SHOWN;
            }
        }

        nev = menu_events(ev, 32, TT_NAME_ENTRY);
        /* NOTHING IS READ BEFORE STATE 3. The intro (state 0) and the fade
         * (state 1) take no input - measured on ranking5k: a START on the
         * entry's first frame left the original's entry untouched for its
         * whole course, where the port confirmed an empty name at once. */
        if (entry_at < 0)
            nev = 0;
        for (k = 0; seat == 1 && k < nev; k++) {
            const int two = ev[k].channel == EZ_IN_P2_START ? EZ_IN_START
                                                            : menu_channel(ev[k].channel, 1);

            ev[k].channel = two != ev[k].channel ? two : -1;
        }
        for (k = 0; k < nev; k++) {
            int ci;

            if (!ev[k].down || fd.leave_at >= 0)
                continue;
            ci = menu_channel(ev[k].channel, wide);
            if (known && ci != EZ_IN_KEY1 && ci != EZ_IN_KEY3 && ci != EZ_IN_KEY5 &&
                ci != EZ_IN_START && ci != EZ_IN_P2_START)
                continue;                   /* nothing here to change */
            switch (menu_channel(ev[k].channel, wide)) {
            case EZ_IN_SCRATCH_UP:
            case EZ_IN_SCRATCH_DOWN:
                /* The wheel steps; with eight typed it is CLAMPED to the
                 * END/DEL pair, exactly as the stepper's pos==8 arm keeps
                 * `n > 0x2f && n <= 0x31`. */
                ci = wi + ((menu_channel(ev[k].channel, wide) == EZ_IN_SCRATCH_UP) ? -1 : 1);
                if (pos >= 8) {
                    if (ci >= 48 && ci <= 49)
                        wi = ci;
                } else {
                    wi = (ci + 50) % 50;
                }
                if (sfx_turn) { ezSoundStop(sfx_turn); ezSoundPlay(sfx_turn, 0); }
                break;
            case EZ_IN_KEY1: case EZ_IN_KEY3: case EZ_IN_KEY5:
                /* TYPE - the WHITE keys: a picked glyph lands at the cursor
                 * and the eighth jumps the wheel to END; END typed is the
                 * confirm, DEL backs one out and frees the wheel.
                 *
                 * THE CABINET DECIDES THE KEY SPLIT, against the bytes as
                 * read: g_rankKeyRows @0x4ae498 seeds {0x0a..0x0e} and
                 * rankingname.cpp erases on rows [0]/[2] and types on
                 * [1]/[3]/[4], which reads as keys 1/3 erase. The owner
                 * pressed them on the cabinet (2026-09-03): white keys 1, 3,
                 * 5 TYPE, blue keys 2, 4 ERASE - and the screen's own Korean
                 * hint says so. The runtime writer of g_rankKeyRows is not
                 * reconstructed, so the seed is not what runs. */
                if (wi < 48 && pos < 8) {
                    name[pos] = charset[wi];
                    pos++;
                    if (pos == 8) {
                        wi = 48;
                        wt = 4800.0f;
                    }
                    if (sfx_move) { ezSoundStop(sfx_move); ezSoundPlay(sfx_move, 0); }
                } else if (wi == 48) {
                    done = 1;
                    if (sfx_ok) ezSoundPlay(sfx_ok, 0);
                    menu_scene_event(msc, EZS_HIT_NAME_CONFIRM);
                } else if (wi == 49 && pos > 0) {
                    /* DEL IS REPEATABLE. The stepper's 0x31 arm decrements
                     * the cursor and blanks the slot and does NOT touch the
                     * wheel - only the BACKSPACE arm below clears it. The
                     * port used to drop the wheel to 'A' here, which turned
                     * the second DEL press into a typed A. */
                    pos--;
                    name[pos] = ' ';
                    if (sfx_move) { ezSoundStop(sfx_move); ezSoundPlay(sfx_move, 0); }
                }
                break;
            case EZ_IN_KEY2: case EZ_IN_KEY4:
                /* BACKSPACE - the BLUE keys (see the note above). */
                if (pos > 0) {
                    pos--;
                    name[pos] = ' ';
                    /* Two separate clears, both in the stepper's backspace
                     * arm and neither in DEL's: the wheel leaves DEL, and
                     * backing out of a FULL name (cursor 8 -> 7) frees it
                     * off the END/DEL pair the eighth character clamped it
                     * to - back to 'A', not left sitting on END. */
                    if (wi == 49)
                        wi = 0;
                    if (pos == 7)
                        wi = 0;
                    if (sfx_move) { ezSoundStop(sfx_move); ezSoundPlay(sfx_move, 0); }
                }
                break;
            case EZ_IN_P2_START:
                if (!wide)
                    break;
                /* fall through */
            case EZ_IN_START:
                done = 1;
                if (sfx_ok) ezSoundPlay(sfx_ok, 0);
                menu_scene_event(msc, EZS_HIT_NAME_CONFIRM);
                break;
            default:
                break;
            }
        }

        /* State 3's clock - from the fade's end, not the face's first
         * frame (measured: the original still showed 40 at entry frame
         * 100; its first decrement is 60 ticks into state 3). Expiry is a
         * confirm, with rank.wav. */
        if (fd.leave_at < 0 && !done && entry_at >= 0) {
            subsec++;
            if (subsec == 60) {
                secs--;
                subsec = 0;
                if (secs == 0) {
                    done = 1;
                    if (sfx_ok) { ezSoundStop(sfx_ok); ezSoundPlay(sfx_ok, 0); }
                    menu_scene_event(msc, EZS_HIT_NAME_CONFIRM);
                }
            }
        }
        if (done)
            fade_leave(&fd, frames);
        /* State 4 fades the BGM with the picture: setVolume((f109da4 -
         * 255) * 10000 / 300), a DirectSound attenuation in hundredths of
         * a decibel, which ezSoundVolume takes as it is. */
        if (bgm && fd.leave_at >= 0) {
            int lv = 255 - 10 * (frames - fd.leave_at);

            if (lv < 0) lv = 0;
            ezSoundVolume(bgm, (lv - 255) * 10000 / 300);
        }
        frame_pace();
    }
    if (bgm) {
        ezSoundStop(bgm);
        ezSoundFree(bgm);
    }
    if (sfx_turn) ezSoundFree(sfx_turn);
    if (sfx_move) ezSoundFree(sfx_move);
    if (sfx_ok)   ezSoundFree(sfx_ok);
    if (sfx_fall) ezSoundFree(sfx_fall);
    ez2_bga_clip_free(bgclip);
    ez2_bga_clip_free(bg1);
    ez2_bga_clip_free(intro);
    ez2_bga_clip_free(loop);
    ez2_bga_clip_free(namepanel);
    rank_art_free(&art);
    ez2_bga_clip_free(cursor);
    menu_scene_close(msc);
    ez2_bga_video_free(bgvid);
    for (i = 0; i < 50; i++)
        if (rfon[i])
            ezTextureFree(rfon[i]);
    for (i = 0; i < 10; i++)
        if (tfont[i])
            ezTextureFree(tfont[i]);
    /* m45aaf0's rewrite: an all-'A' or all-space name becomes the default
     * before it is copied out. */
    {
        int allA = 1, allSp = 1;

        for (i = 0; i < EZ2_RANK_NAME; i++) {
            if (name[i] != 'A') allA = 0;
            if (name[i] != ' ') allSp = 0;
        }
        if (allA || allSp)
            snprintf(name, sizeof name, "%s", EZ2_RANK_DEFAULT_NAME);
    }
    if (name_io)
        snprintf(name_io, name_n, "%s", name);
    return ezPlatformPump();
}

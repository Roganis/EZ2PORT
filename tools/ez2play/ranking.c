/* ez2play/ranking.c - the ranking screen and name entry.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 */
#include "ez2play.h"

#include "../../ez2/screenspec.h"

/* THE ART BY ROLE (screens/ranking.ini, ez2/screenspec.h): every themeable path
 * this file opens goes through SR(), which answers the manifest's path for
 * the role keyed by that literal, or the literal itself. The roles are
 * GENERATED from these literals (tools/screenroles.py), so the manifest is
 * the complete table of what the screen draws; the rules stay here. */
static ez2_screen_spec *g_spec;
#define SR(lit) screen_role_ref(g_spec, (lit))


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
        unsigned char ch = (c < EZ2_MODERANK_NAMED)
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

/* WHERE THIS SESSION LANDS IN THE MODE-WIDE TABLE. m4570a0 @0x4570a0's own
 * insert point: the first slot whose score is STRICTLY less than the
 * session's, so a tie leaves the incumbent above. 99 is "did not place",
 * which is the value `rank[2]` @0x109b48 carries and the value the ramp
 * below tests against. */
static int mode_rank_place(const ez2_mode_ranking *mr, long score)
{
    int i;

    for (i = 0; i < EZ2_MODERANK_SLOTS; i++)
        if ((long)mr->score[i] < score)
            return i;
    return EZ2_MODERANK_SLOTS;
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
        if (items[c].index < EZ2_MODERANK_NAMED)
            ez2_scene_item_word(s, "Ranking", c, "name", mr->name[items[c].index]);
}

int run_ranking_screen(const char *root, const char *mode_name,
                              long session_score, int frame_limit,
                              const char *shot)
{
    int scene_drew = 0;
    g_screen = "ranking"; trace_screen();
    g_spec = screen_spec_reload(g_spec, "ranking.ini");
    /* A theme's scene (SCENE-RENDERER.md step 4) - but this backdrop IS the
     * board's layout and carries its words, so it stays, native, in the
     * middle; the scene takes the widescreen side columns in place of the
     * backdrop's scaled copy (at 4:3 there are none). */
    menu_scene *msc = menu_skin_open(g_spec);
    ez2_mode_ranking mr;
    RankArt art;

    scene_mode_words(menu_scene_raw(msc), (int)ez2_mode_from_name(mode_name));
    ez2_bga_video *bgvid = 0;
    ez2_bga_clip *bgclip = 0;
    EzSound *sfx_fall = 0;
    char pp[2048];
    /* update2 @0x45bc30's state machine, states 1..3. `t` is the scroll in
     * pixels (46 to a row), `alpha` the row fade, `state` the arm. */
    float t = 0.0f, target = 0.0f;
    int frames = 0, alive = 1, alpha = 0, state = 1, place, two_up;

    /* A duo session shows the game's own second spelling -
     * ranking_<mode>_battle.bin (RankingDirector's ctor @0x457a90). */
    ez2_mode_ranking_load(root, mode_name, NULL, g_p2_join, &mr);
    rank_art_load(&art);
    two_up = g_p2_join ? 1 : 0;
    place = mode_rank_place(&mr, session_score);
    if (ez2_vfs_resolve(root, SR("system\\ranking\\BG\\Ranking_bg.spv"),
                        pp, sizeof pp))
        bgvid = ez2_bga_video_open(pp);
    if (ez2_vfs_resolve(root, SR("system\\ranking\\BG\\rankingbg.str"),
                        pp, sizeof pp))
        bgclip = screen_clip_load(g_spec, pp);
    /* sample[1] @0x109d88 - `rankingfall`, the tick the ramp plays on every
     * row it crosses (the ctor's manifest @0x457a90). */
    if (ez2_vfs_resolve(root, SR("system\\ranking\\rankingfall.ssf"),
                        pp, sizeof pp) ||
        ez2_vfs_resolve(root, SR("system\\ranking\\rankingfall.wav"),
                        pp, sizeof pp))
        sfx_fall = ezSoundLoad(pp);

    while (alive && ezPlatformPump()) {
        EzInputEvent ev[16];
        int nev;

        if (frame_limit >= 0 && frames >= frame_limit)
            break;

        if (msc)
            ranking_scene_feed(msc, &mr, mode_name, t, place, alpha, two_up);
        if (menu_scene_is_skin(msc))
            menu_scene_movie(msc, "movie.system/ranking/bg/ranking_bg.spv", bgvid, frames / 60.0);
        ezBeginFrame();
        fill_screen(0xff06080f);
        if (menu_skin_draw(msc))
            goto ranking_skinned;
        scene_drew = menu_scene_draw(msc);
        /* THIS SCREEN'S BACKDROP IS ITSELF A LAYOUT - it carries "PROFILE /
         * PLEASE ENTER YOUR NAME" and the board's own frame in its art, so
         * scaling it up to the canvas takes the words off the top. It gets
         * the gutter treatment instead: the real backdrop at its own size in
         * the middle, a scaled copy clipped to the two side columns. Nothing
         * cropped, no black. The video's second pass goes through redraw
         * because draw only paints on a decoded frame. */
        {
            int cw = SCREEN_W, ch = SCREEN_H, half;

            ezGetCanvas(&cw, &ch);
            half = (cw - SCREEN_W) / 2;

            if (bgvid)
                ez2_bga_video_draw(bgvid, frames / 60.0);
            if (bgclip && ez2_bga_clip_frames(bgclip) > 0)
                ez2_bga_clip_draw(bgclip,
                                  frames % ez2_bga_clip_period(bgclip));

            /* No gutter pass under ui-mode cover: the base anchor already
             * covered the whole canvas with the draws above, and a second
             * clipped copy would re-composite the additive clip layers over
             * themselves - visibly brighter side columns. The crop that
             * cover costs this screen is that mode's documented trade-off. */
            if (!scene_drew && g_ui_anchor != EZ2_ANCHOR_COVER &&
                g_bg_anchor == EZ2_ANCHOR_COVER && half > 0) {
                int col;

                ezPushAnchor(EZ_ANCHOR_COVER);
                for (col = 0; col < 2; col++) {
                    if (col == 0)
                        ezSetClipRect(0, 0, half, ch);
                    else
                        ezSetClipRect(half + SCREEN_W, 0,
                                      cw - half - SCREEN_W, ch);
                    if (bgvid)
                        ez2_bga_video_redraw(bgvid);
                    if (bgclip && ez2_bga_clip_frames(bgclip) > 0)
                        ez2_bga_clip_draw(bgclip,
                                          frames % ez2_bga_clip_period(bgclip));
                }
                ezClearClip();
                ezPopAnchor();
            }
        }

        /* HOW MANY COLUMNS IS THE FIELD, NOT A LAYOUT CHOICE.
         * rankingupdate.cpp:128-136 - `countListA() == 2` draws x=63 and
         * x=383, each side its own scroll and its own place; ONE player
         * draws a SINGLE column at x=400. The port used to draw the
         * two-player pair for a solo session, with the right half offset by
         * a whole table, which is nowhere in the original. */
        if (two_up) {
            rank_column(&art, &mr, 63.0f, t, place, alpha, 1);
            rank_column(&art, &mr, 383.0f, t, place, alpha, 1);
        } else {
            rank_column(&art, &mr, 400.0f, t, place, alpha, 0);
        }
        ezSetBlend(5, 6);
        ezSetTextScale(g_font_ok ? 1 : 2);
ranking_skinned:
        ezEndFrame();
        take_shot(shot);          /* --screen ranking --shot FILE --shot-skip N: any frame */
        if (frame_limit > 0 && frames == frame_limit - 1)
            take_shot(shot);
        ezPresent();
        frames++;

        /* update2 @0x45bc30, states 1 and 2. State 1 fades the rows in ten
         * steps of alpha a tick; state 2 RAMPS the scroll to this session's
         * own place - it does not drift, and the port's constant 0.75 a
         * frame was an invention that walked the whole table and wrapped.
         *
         * The ramp is two-phase, and both halves are the original's:
         * below half the target it MULTIPLIES (x1.5 + 0.2 - the +0.2 is
         * what lifts it off a standing zero, since x1.5 alone never
         * leaves it), and past half it halves the remaining gap. Under
         * half a pixel it snaps. Every row boundary crossed plays
         * rankingfall. */
        if (state == 1) {
            alpha += 10;
            if (alpha > 255) {
                alpha = 255;
                state = 2;
            }
        } else if (state == 2) {
            int was = (int)t / 46;

            if (place < EZ2_MODERANK_SLOTS) {
                target = (float)place * 46.0f;
                if (target * 0.5f > t)
                    t = t * 1.5f + 0.2f;
                else
                    t = (target - t) * 0.5f + t;
            }
            if ((double)(target - t) < 0.5)
                t = target;
            if ((int)t / 46 != was && sfx_fall) {
                ezSoundStop(sfx_fall);
                ezSoundPlay(sfx_fall, 0);
            }
            if ((int)t / 46 != was)
                menu_scene_event(msc, EZS_HIT_RANK_ROW);
            if (t == target)
                state = 3;
        }

        /* update2 @0x45bc30 reads no exit key on the scroll face - the
         * screen leaves on its own after the ramp (SCREEN-AUDIT.md 7.7). */
        nev = menu_events(ev, 16, TT_NONE);
        (void)nev;
    }
    if (sfx_fall) ezSoundFree(sfx_fall);
    menu_scene_close(msc);
    ez2_bga_video_free(bgvid);
    ez2_bga_clip_free(bgclip);
    rank_art_free(&art);
    return 1;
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

int run_name_entry(const char *root, const char *mode_name,
                          char *name_io, size_t name_n, long session_score,
                          int frame_limit, const char *shot)
{
    int scene_drew = 0;
    const int wide = menu_wide(mode_name);   /* both panels write (core.c) */
    g_screen = "name"; trace_screen();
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
    /* THE RANKING COLUMN BEHIND THE NAME. The 1P face of the ranking
     * director draws m459870(400, f109b58, 0) in the entry states too
     * (rankingupdate.cpp:134-136, 205-208): the mode-wide 99-row table
     * scrolled to this session's row, the row itself drawn white with the
     * session's score, and the letters landing in it AS THEY ARE TYPED
     * (rankingname.cpp writes each glyph into the table row at
     * f109b48 * 50). `1p_name.str` is the highlight bar beside that column
     * - which is why, drawn without the column, it was a "strange box" on
     * the middle right (the owner, 2026-09-03). THE COLUMN DOES NOT SCROLL
     * ON THIS FACE: state 1 hands the VRanking face to state 3 directly
     * (`f10 = (g_1b2f024 != 0) + 2`, rankingtick.cpp:131), skipping the
     * ramp state, and the ctor never seeds f109b58 as a scroll, so the
     * column sits at its pin (rows from the top at 189; an unplaced
     * session forces the same 92). Only the alpha ramps, by ten a tick. */
    RankArt art;
    int place, calpha = 0;
    const float t = 92.0f;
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
    ez2_mode_ranking_load(root, mode_name, NULL, g_p2_join, &mr);
    rank_art_load(&art);
    place = mode_rank_place(&mr, session_score);
    if (place < EZ2_MODERANK_SLOTS) {
        /* The ctor's table copy holds the session at its place - the rows
         * below shift down one (never written back from here; the write is
         * m4570a0's / m456b20's at the fade's end). */
        int r;

        for (r = EZ2_MODERANK_SLOTS - 1; r > place; r--)
            mr.score[r] = mr.score[r - 1];
        for (r = EZ2_MODERANK_NAMED - 1; r > place && r > 0; r--)
            memcpy(mr.name[r], mr.name[r - 1], sizeof mr.name[r]);
        mr.score[place] = (int)session_score;
        if (place < EZ2_MODERANK_NAMED)
            memset(mr.name[place], ' ', EZ2_RANK_NAME);
    }

    /* The screen's own scenery and sounds, per the RankingDirector ctor's
     * manifest @0x457a90: rankingbg.str behind everything, and the move /
     * next / rank samples on the picker's actions. */
    if (ez2_vfs_resolve(root, SR("system\\ranking\\bg\\VRanking_bg.spv"),
                        snd, sizeof snd))
        bgvid = ez2_bga_video_open(snd);
    if (ez2_vfs_resolve(root, SR("system\\ranking\\VRanking\\VRankingBG_1.str"),
                        snd, sizeof snd))
        bg1 = screen_clip_load(g_spec, snd);
    if (ez2_vfs_resolve(root, SR("system\\ranking\\VRanking\\vranking_int.str"),
                        snd, sizeof snd))
        intro = screen_clip_load(g_spec, snd);
    if (ez2_vfs_resolve(root, SR("system\\ranking\\VRanking\\vranking_loop.str"),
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
                menu_scene_movie(msc, "movie.system/ranking/bg/vranking_bg.spv", bgvid,
                                 frames / 60.0);
            {
                /* THE DECK (the arms below): the turntable picks a letter, a
                 * white key types it, a blue one rubs one out, START takes
                 * the name - once the entry is up and until it leaves */
                DeckHints dh;
                int side;

                deck_hints_clear(&dh);
                for (side = 0; side < (wide ? 2 : 1) && entry_fl >= RANK_FADE_IN &&
                               fd.leave_at < 0; side++) {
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
            /* And no gutter pass under ui-mode cover - the base anchor
             * already covered the canvas with the draw above; a second copy
             * is redundant work at best (see the ranking screen). */
            if (!scene_drew && g_ui_anchor != EZ2_ANCHOR_COVER &&
                g_bg_anchor == EZ2_ANCHOR_COVER && half > 0) {
                ezPushAnchor(EZ_ANCHOR_COVER);
                ezSetClipRect(0, 0, half, ch);
                ez2_bga_video_redraw(bgvid);
                ezSetClipRect(half + SCREEN_W, 0, cw - half - SCREEN_W, ch);
                ez2_bga_video_redraw(bgvid);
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

            ez2_bga_clip_draw(bg1, frames < nb ? frames : nb - 1);
        }
        /* The intro runs its PERIOD - the state-0 tick leaves on isDone,
         * which is the tick after the last key (scene/bga.c, the last+1
         * rule), so the face opens one frame later than the clip's count
         * (measured: entry frame 31 on the original, 30 on the port). */
        if (intro && ez2_bga_clip_frames(intro) > 0 &&
            frames < ez2_bga_clip_period(intro)) {
            int ni = ez2_bga_clip_frames(intro);

            ez2_bga_clip_draw(intro, frames < ni ? frames : ni);
        } else {
            int ni = intro ? ez2_bga_clip_period(intro) : 0;
            int fl = frames - ni;

        /* The column first - m459870(400, ...) precedes m459bc0 in the
         * entry states - with the letters typed so far in its own row. */
        if (place < EZ2_MODERANK_NAMED) {
            memset(mr.name[place], ' ', EZ2_RANK_NAME);
            memcpy(mr.name[place], name, (size_t)(pos < 8 ? pos : 8));
            mr.name[place][EZ2_RANK_NAME] = 0;
        }
        /* NO RANKING COLUMN HERE. update @0x45a290's state 3 under the
         * flag (src/rankingupdate.cpp:183-196) draws m459bc0 - the wheel
         * overlay - then vranking_loop, 1p_name and the digits, and never
         * m459870, the column at 63/383/400; that column belongs to the
         * other face, the 99-row scroll the radio runners open. The port
         * drew it behind the entry and it read as a ranking layout that is
         * not in the game (the owner, 2026-09-05). The row the typed name
         * lands in is still kept in `mr` for the write. */
        (void)calpha; (void)t;
        /* The overlay, m459bc0's own numbers: the typed glyphs 64x64 across
         * y=221 from x=159 at a 40 stride, and the glyph wheel at the
         * cursor's column - the ring position scaled by 0.45 into the
         * (-50, 150) band, the picked glyph the brighter grey (the additive
         * blend is what makes the greys glow on the cabinet). */
        {
            float gx = 159.0f, wx;
            int g;

            /* ALL EIGHT SLOTS, EVERY FRAME. m459bc0 walks i = 0..7 and
             * draws m_glyphMap[row.name[i]] for each - the row's name is
             * eight SPACES before anything is typed, and the space is glyph
             * 47, the underscore-like placeholder (measured: eight r_fon_47
             * at x 158.5 + 40i on every entry frame). The port drew only the
             * typed ones. */
            ezSetBlend(2, 2);
            for (i = 0; i < 8; i++, gx += 40.0f) {
                const char *at = strchr(charset, i < pos ? name[i] : ' ');

                g = at ? (int)(at - charset) : -1;
                if (g >= 0 && g < 50 && rfon[g])
                    draw_texture(rfon[g], gx, 221.0f, 64.0f, 64.0f,
                                 0xffffffff);
            }
            /* `x = f109db0[winner] * 40 + 159` - the column walks to slot
             * 8 with eight typed, not 7 (rankingwheel.cpp:52). */
            wx = 159.0f + (float)(pos < 8 ? pos : 8) * 40.0f;
            for (g = 0; g < 50; g++) {
                float rp = (float)g * 100.0f - wt;

                if (rp > 2500.0f)
                    rp -= 5000.0f;
                if (-2500.0f > rp)
                    rp += 5000.0f;
                if (150.0f > rp && rp > -50.0f && rfon[g])
                    draw_texture(rfon[g], wx, rp * 0.45f + 221.0f,
                                 64.0f, 64.0f,
                                 g == wi ? 0xff646464u : 0xff323232u);
            }
            if (loop && ez2_bga_clip_frames(loop) > 0)
                ez2_bga_clip_draw(loop, fl % ez2_bga_clip_period(loop));
            /* THE CURSOR CHART TICKS IN STATE 3 ONLY (update @0x45a290:
             * m_152c.m403940() sits in case 3, not in cases 1/2), and the
             * VRanking face goes 1 -> 3 after state 1's 26-frame fade
             * (f109b44 += 10 to 255). Measured: the wheel from entry frame
             * 31 of play5k_hits, the cursor from 57. 1p_name.str is the
             * keys face's panel, not this one's - the original draws no
             * cranking_cser here. */
            if (fl >= RANK_FADE_IN && cursor && ez2_bga_clip_frames(cursor) > 0)
                ez2_bga_clip_draw_at(cursor,
                                     (fl - RANK_FADE_IN) % ez2_bga_clip_period(cursor),
                                     wx - 10.0f, 209.0f);
            (void)namepanel;
            /* THE DIGITS' WORD HAS NO ALPHA: states 1/2 build it as
             * f109b30 << 16 | << 8 | f109b30 (the +9 a frame ramp, alpha
             * byte 0), state 3 passes 0xffffff. Additive, so the alpha is
             * moot on the picture and the ramp is the fade. */
            {
                unsigned int tcol;

                /* += 9 BEFORE the draw (update @0x45a290 case 1: m459bc0,
                 * the loop's tick, f109b30 += 9, then the digits), so the
                 * face's first frame already shows 09. */
                if (fl < RANK_FADE_IN) {
                    tramp += 9;
                    if (tramp > 255)
                        tramp = 255;
                }
                tcol = fl >= RANK_FADE_IN ? 0x00ffffffu
                    : (unsigned int)((tramp << 16) | (tramp << 8) | tramp);
                ezSetBlend(2, 2);
                if (tfont[secs % 10])
                    draw_texture(tfont[secs % 10], 196.0f, 330.0f, 32.0f, 32.0f,
                                 tcol);
                if (tfont[secs / 10 % 10])
                    draw_texture(tfont[secs / 10 % 10], 186.0f, 330.0f, 32.0f,
                                 32.0f, tcol);
                ezSetBlend(5, 6);
                entry_fl = fl;
            }
        }
        /* State 1's alpha ramp (f109b44 += 10), the only motion the
         * column has on this face. */
        if (calpha < 255) {
            calpha += 10;
            if (calpha > 255)
                calpha = 255;
        }
        }

        credit_plate_draw(root);
entry_skinned:
        draw_fade(fade_level(&fd, frames));
        ezEndFrame();
        if (frame_limit > 0 && frames == frame_limit - 1)
            take_shot(shot);
        ezPresent();
        frames++;

        nev = menu_events(ev, 32, TT_NAME_ENTRY);
        /* NOTHING IS READ BEFORE STATE 3. The intro (state 0) and the fade
         * (state 1) take no input - measured on ranking5k: a START on the
         * entry's first frame left the original's entry untouched for its
         * whole course, where the port confirmed an empty name at once. */
        if (entry_fl < RANK_FADE_IN)
            nev = 0;
        for (k = 0; k < nev; k++) {
            int ci;

            if (!ev[k].down || fd.leave_at >= 0)
                continue;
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
        if (fd.leave_at < 0 && !done && entry_fl >= RANK_FADE_IN) {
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

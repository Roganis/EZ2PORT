/* ez2play/title.c - the title, mode select, mode hold and channel select.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 */
#include "ez2play.h"

#include "../../ez2/screenspec.h"

static ez2_screen_spec *g_title_spec, *g_mode_spec;


/* THE CHANNEL SELECT - the radio modes' course pick. On the cabinet this
 * is SongSelectDirector with channels for rows (the ctor's radio arm loads
 * channel_disc/channel_info art into the same wheel slots the songs use);
 * the port gives it its own screen on the shared model. Two behaviours
 * from PORT-DELTAS are the load-bearing ones: the radio wheel is UN-EASED -
 * the handlers step the cursor directly, no chase - and the previews come
 * from the family's own directory (all four ship: preview_radio,
 * preview_5radio, preview_10radio, preview_14radio). The channel's own
 * ranking table (ranking_<mode>_<channel>.bin) shows on the way in. */
const char *radio_family(ez2_mode m)
{
    switch (m) {
    case EZ2_MODE_5RADIO:  return "5radio";
    case EZ2_MODE_RADIO:   return "radio";
    case EZ2_MODE_10RADIO: return "10radio";
    case EZ2_MODE_14RADIO: return "14radio";
    default:               return 0;
    }
}

/* THE CHANNEL SELECT AS A SKIN: select.ini's [scene.skin.<mode>] - the
 * Radio modes' select is the song select's director with channels for rows,
 * so a theme gives it the song select's manifest, one role a Radio mode.
 * The scene hears the wheel (Menu item, count, scroll), the channels as the
 * Wheel list (level; word key; picture the disc), the channel's songs as
 * Course, its table as Ranking, the countdown, and the pictures disc, info
 * (the channel's panel) and tag (its name). */
menu_scene *channel_skin_open(const char *mode_name)
{
    char role[48];
    menu_scene *m;

    snprintf(role, sizeof role, "skin.%s", mode_name ? mode_name : "");
    m = menu_skin_open_file("select.ini", role);
    if (m)
        scene_mode_words(menu_scene_raw(m), (int)ez2_mode_from_name(mode_name));
    return m;
}

/* What the channel select's skin and the eyecatch's share: the channel's
 * songs, level and pictures. */
static void channel_scene_course(menu_scene *m, const ez2_course *c, EzTexture *disc,
                                 EzTexture *info, EzTexture *tag)
{
    ez2_scene *s = menu_scene_raw(m);
    int k, n;

    if (!s || !c)
        return;
    menu_scene_signal(m, EZS_SIG_LEVEL, (float)c->level);
    if (disc && ez2_scene_wants_image(s, "disc"))
        ez2_scene_image(s, "disc", disc);
    if (info && ez2_scene_wants_image(s, "info"))
        ez2_scene_image(s, "info", info);
    if (tag && ez2_scene_wants_image(s, "tag"))
        ez2_scene_image(s, "tag", tag);
    if (ez2_scene_wants_list(s, "Course")) {
        EzsItem items[16];

        n = c->stage_count < 16 ? c->stage_count : 16;
        for (k = 0; k < n; k++) {
            memset(&items[k], 0, sizeof items[k]);
            items[k].offset = (float)k;
            items[k].index = k;
            items[k].value[0] = k < 4 ? 1.0f : 0.0f;
        }
        ez2_scene_list(s, "Course", items, n);
        for (k = 0; k < n; k++) {
            char rel[160], song[EZ2_STAGE_NAME];
            const char *title;
            char *dash;

            /* a stage is a chart's stem, `5lom-dd`: the song's key is
             * before its chart suffix */
            snprintf(song, sizeof song, "%s", c->stage[k]);
            dash = strrchr(song, '-');
            if (dash && dash != song)
                *dash = 0;
            snprintf(rel, sizeof rel, "system/songname/%s.abm", song);
            title = ez2_textspec_words(rel);
            ez2_scene_item_word(s, "Course", k, "title", title ? title : c->stage[k]);
            ez2_scene_item_word(s, "Course", k, "key", c->stage[k]);
        }
    }
}

static void channel_scene_feed(menu_scene *m, const char *mode_name,
                               const ez2_stageini *courses, int cur, float scroll,
                               EzTexture **discs, int ndiscs, EzTexture *disc,
                               EzTexture *info, EzTexture *tag,
                               const ez2_mode_ranking *mr, int secs, int picked,
                               int rank_on, SelectState *ost)
{
    ez2_scene *s = menu_scene_raw(m);
    int i, k;

    if (!s)
        return;
    menu_scene_menu(m, cur, courses->count, scroll / 100.0f);
    menu_scene_signal(m, EZS_SIG_MENU_PAGE, 0.0f);
    menu_scene_signal(m, EZS_SIG_COUNTDOWN, (float)secs);
    menu_scene_signal(m, EZS_SIG_LEAVING, picked ? 1.0f : 0.0f);
    menu_scene_signal(m, EZS_SIG_RANK_SHOWN, rank_on ? 1.0f : 0.0f);
    menu_scene_signal(m, EZS_SIG_MODE, (float)ez2_mode_from_name(mode_name));
    select_opts_feed(m, ost, mode_name);
    menu_scene_signal(m, EZS_SIG_CREDIT_SHOWN, 1.0f);
    menu_scene_signal(m, EZS_SIG_STAGE, 1.0f);
    menu_scene_signal(m, EZS_SIG_SEATED, 1.0f);
    menu_scene_signal(m, EZS_SIG_P2 + EZS_SIG_SEATED, g_p2_join ? 1.0f : 0.0f);
    channel_scene_course(m, &courses->courses[cur], disc, info, tag);
    /* the channels around the cursor, the ring wrapped as the classic
     * wheel draws it */
    if (ez2_scene_wants_list(s, "Wheel")) {
        EzsItem items[24];
        float ring = (float)(courses->count * 100);
        int n = 0;

        for (i = 0; i < courses->count && n < 24; i++) {
            float pos = (float)(i * 100) - scroll;

            if (pos > ring / 2) pos -= ring;
            if (-ring / 2 > pos) pos += ring;
            if (pos > 1150.0f || -1150.0f > pos)
                continue;
            memset(&items[n], 0, sizeof items[n]);
            items[n].offset = pos / 100.0f;
            items[n].index = i;
            items[n].value[0] = (float)courses->courses[i].level;
            items[n].value[3] = 255.0f;
            n++;
        }
        ez2_scene_list(s, "Wheel", items, n);
        for (k = 0; k < n; k++) {
            char slotname[48];
            int e = items[k].index;

            ez2_scene_item_word(s, "Wheel", k, "key", courses->courses[e].key);
            snprintf(slotname, sizeof slotname, "Wheel.%d", e);
            if (e < ndiscs && discs[e] && ez2_scene_wants_image(s, slotname))
                ez2_scene_image(s, slotname, discs[e]);
        }
    }
    if (mr && ez2_scene_wants_list(s, "Ranking")) {
        EzsItem items[8];

        for (k = 0; k < 8; k++) {
            memset(&items[k], 0, sizeof items[k]);
            items[k].offset = (float)k;
            items[k].index = k;
            items[k].value[0] = (float)mr->score[k];
            items[k].value[1] = (float)(k + 1);
        }
        ez2_scene_list(s, "Ranking", items, 8);
        for (k = 0; k < 8; k++)
            ez2_scene_item_word(s, "Ranking", k, "name", mr->name[k]);
    }
    {
        /* THE DECK: the turntable moves, a white key takes the channel,
         * FX1 opens the options and FX4 the ranking; with the options up
         * the keys are the layer's (the arms below) */
        DeckHints dh;

        deck_hints_clear(&dh);
        if (!picked) {
            int side;

            for (side = 0; side < (g_p2_join || menu_wide(mode_name) ? 2 : 1); side++) {
                unsigned char *c = dh.side[side];

                c[DECK_KEY1] = c[DECK_KEY1 + 2] = c[DECK_KEY1 + 4] = EZS_ACT_DECIDE;
                if (ost->opt_page > 0)
                    c[DECK_KEY1 + 1] = c[DECK_KEY1 + 3] = c[DECK_PEDAL] = EZS_ACT_STYLE;
                else
                    c[DECK_TT] = EZS_ACT_MOVE;
            }
            if (ost->opt_page > 0) {
                dh.fx[0] = EZS_ACT_PAGE;
                dh.fx[1] = dh.fx[2] = dh.fx[3] = EZS_ACT_CHANGE;
            } else {
                dh.fx[0] = EZS_ACT_OPTIONS;
                dh.fx[3] = EZS_ACT_RANKING;
            }
        }
        menu_scene_deck(m, &dh);
    }
}

static void channel_sound(EzSound *snd)
{
    if (snd) {
        ezSoundStop(snd);
        ezSoundPlay(snd, 0);
    }
}

int run_channel_select(const char *root, const char *mode_name,
                              const ez2_stageini *courses,
                              const ez2_course **out, SelectOpts *opts,
                              int frame_limit, const char *shot, int auto_go)
{
    g_screen = "channel"; trace_screen();
    lights_off();
    const char *fam = radio_family(ez2_mode_from_name(mode_name));
    const int both = g_p2_join || menu_wide(mode_name);
    const ez2_mode mode = ez2_mode_from_name(mode_name);
    /* THE OPTION LAYER, the song select's own (select.c): this state holds
     * its page, its counters and its three clips and nothing else. */
    SelectState ost;
    EzSound *snd_efftab = 0, *snd_effsnd = 0, *snd_skin = 0;
    int hold3 = 0;             /* FX3 held on the note skin */
    int own_held[EZ2_PLAYERS] = { 0, 0 };   /* START, for a player's own layer */
    int confirm_ok = 1;        /* g_37dcf08, below */
    ez2_bga_clip *bgclip = 0;
    EzSound *prev = 0, *snd_move = 0, *snd_decide = 0;
    EzTexture *disc = 0, *info = 0;
    /* drawWheel @0x433180 / drawEntry @0x432ac0: every channel whose
     * wrapped position is within +-150 units is a 202x200 disc at x = 49,
     * y = sin(pos * 1.28 samples of the 1024-entry turn) * 330 + 130, the
     * shared `channel_disc\common\radiomask.bmp` under it with blend
     * (9,6) and the channel's own disc additively; the scroll chases the
     * cursor by thirds (update2's radio arm); then CourseLayout.str,
     * info_Panel.str parked on frame 15, and drawRankTable at (120,89)
     * with eight rows 37 apart (SCREEN-AUDIT.md 4.6-4.8). */
    EzTexture *discs[128], *mask = 0;   /* 5radio lists 86 courses */
    ez2_bga_clip *layout = 0, *infopanel = 0, *info_u = 0, *info_d = 0;
    ez2_bga_clip *seat1 = 0, *wait2 = 0;
    int info_up = 0;           /* f_20c0e0: 1 after an upward move */
    /* THE ENTRY PLATE, as on the song select: the course wheel runs on
     * the same class, so Mode_Outro.str with the mode's plate in cells 4/5
     * slides out over the wheel's first sixty frames, drawn ABOVE the fade
     * (measured on course5k: modetext07 at 191.5,175.5 fading and sliding
     * away from frame 27 to 55). The port's channel opened lit. */
    ez2_bga_clip *outro = 0;
    EzSound *snd_outro = 0;
    int outro_frame = 0;
    float scroll = 0.0f;
    int ndiscs = 0;
    /* The same 80 s clock as the song select (this IS the song select:
     * SongSelectDirector with f78 in 6..9); at zero the radio modes confirm
     * outright with DECIDE - update2's `f_bfdb4 = 7` arm. */
    int secs = 80, subsec = 0;
    RankArt art;
    ez2_mode_ranking mr;
    char pp[2048], rel[300];
    int frames = 0, cur = 0, picked = 0, art_for = -1, prev_for = -1, info_for = -1;
    int idle = 0;
    int skinned = 0;          /* this frame drawn by the theme's skin */
    /* The rank panel's gate and ease - g_1b2eb74 (FX4) and update2
     * @0x446540's ramp, the same as the song wheel's (see draw_select). */
    int rank_on = 0, rank_bright = 0;
    float rank_ramp = 0.0f, rank_slide = 0.0f;
    Fade fd;
    /* a theme's skin for it (channel_skin_open) and the name tag it shows */
    menu_scene *msc = 0;
    EzTexture *tag = 0;
    int msc_cur = -1;
    JudgeCode jcode;          /* the hidden code, as on the song select */

    if (!courses || courses->count <= 0)
        return 0;
    judge_code_open(&jcode);
    memset(&ost, 0, sizeof ost);
    select_opts_set(&ost, opts);
    select_opts_load(&ost, root, mode_name);
    rank_art_load(&art);
    memset(&mr, 0, sizeof mr);
    memset(discs, 0, sizeof discs);
    if (fam) {
        int i;

        for (i = 0; i < courses->count && i < 128; i++) {
            snprintf(rel, sizeof rel, "system\\Channel_Disc\\%s\\%s.bmp", fam,
                     courses->courses[i].key);
            discs[i] = ezTextureLoad(rel);
        }
        ndiscs = i;
        mask = ezTextureLoad("system\\channel_disc\\common\\radiomask.bmp");
    }
    if (ez2_vfs_resolve(root, "System\\SongSelect\\CourseLayout.str", pp, sizeof pp))
        layout = ez2_bga_clip_open(pp);
    /* The ctor @0x435390 changes into System\Channel_Info\common\ for
     * info_Panel.str (and info_u/info_d): the port looked under SongSelect
     * and drew no panel (tt_course_info_panel, its mask and tt_hud_line_g
     * are that chart's layers - measured on course5k). */
    if (ez2_vfs_resolve(root, "System\\Channel_Info\\common\\info_Panel.str", pp, sizeof pp))
        infopanel = ez2_bga_clip_open(pp);
    /* THE COURSE'S PLATE RIDES info_u.str / info_d.str - m_20d164 / m_20d380,
     * cell 1 set to the channel's info texture (songselectinput.cpp:1982),
     * info_d after an upward move (f_20c0e0 = 1), info_u after a downward
     * one or at rest (0). Measured: '5d' 512x256 at 92.5,126.5 additive on
     * the original; the port blitted it at 24,96 alpha-blended. */
    if (ez2_vfs_resolve(root, "System\\Channel_Info\\common\\info_u.str", pp, sizeof pp))
        info_u = ez2_bga_clip_open(pp);
    if (ez2_vfs_resolve(root, "System\\Channel_Info\\common\\info_d.str", pp, sizeof pp))
        info_d = ez2_bga_clip_open(pp);
    {
        char img[96];
        ez2_mode om = ez2_mode_from_name(mode_name);

        if (ez2_vfs_resolve(root, "system\\modeselect\\VF_ModeInout\\Mode_Outro.str",
                            pp, sizeof pp))
            outro = ez2_bga_clip_open(pp);
        if (outro && (int)om >= 0 && (int)om < 12) {
            snprintf(img, sizeof img,
                     "system\\modeselect\\VF_ModeInOut\\modetext%02d_m.bmp", (int)om + 1);
            ez2_bga_clip_set_texture(outro, 4, 0, img);
            snprintf(img, sizeof img,
                     "system\\modeselect\\VF_ModeInOut\\modetext%02d.bmp", (int)om + 1);
            ez2_bga_clip_set_texture(outro, 5, 0, img);
        }
        if (ez2_vfs_resolve(root, "system\\modeselect\\modeoutro.ssf", pp, sizeof pp))
            snd_outro = ezSoundLoad(pp);
    }
    /* The seat plates and the other side's wait, as on every song select. */
    if (ez2_vfs_resolve(root, "system\\Common\\1Player.str", pp, sizeof pp))
        seat1 = ez2_bga_clip_open(pp);
    if (ez2_vfs_resolve(root, "system\\Common\\2PLAYERWait.str", pp, sizeof pp))
        wait2 = ez2_bga_clip_open(pp);
    /* NO MOVIE HERE. `bg/SongSelect_BG.spv` sits beside the clip
     * and the port used to draw it behind - but `songselect_bg.str`
     * is 75 opaque 512x512 `loop####` frames over the whole screen
     * (plus an e_scanline mask), so the movie is never once visible.
     * It is a dev placeholder (the owner, 2026-09-07): a smooth blue
     * gradient nothing like the screen's real backdrop. Decoding a
     * 1978-frame movie every frame to draw it under an opaque layer
     * is pure waste. */
    if (ez2_vfs_resolve(root,
                        "system\\SongSelect\\bg\\default\\songselect_bg.str",
                        pp, sizeof pp))
        bgclip = ez2_bga_clip_open(pp);
    if (ez2_vfs_resolve(root, "system\\SongSelect\\select.ssf", pp, sizeof pp))
        snd_move = ezSoundLoad(pp);
    if (ez2_vfs_resolve(root, "system\\SongSelect\\Decide.ssf", pp, sizeof pp))
        snd_decide = ezSoundLoad(pp);
    if (ez2_vfs_resolve(root, "system\\SongSelect\\EffectTab.ssf", pp, sizeof pp))
        snd_efftab = ezSoundLoad(pp);
    if (ez2_vfs_resolve(root, "system\\SongSelect\\EffectSound.ssf", pp, sizeof pp))
        snd_effsnd = ezSoundLoad(pp);
    if (ez2_vfs_resolve(root, "system\\SongSelect\\SkinChange.ssf", pp, sizeof pp))
        snd_skin = ezSoundLoad(pp);
    fade_reset(&fd);
    fd.out_frames = 51;    /* phase 7: f_bfdb8 -= 5 from 255, as the song select */
    msc = channel_skin_open(mode_name);

    while (ezPlatformPump()) {
        EzInputEvent ev[16];
        int nev, k;

        /* The original's channel select IS the song select, lamps and all -
         * but 10RadioMix's handler lights the effector row only with the
         * layer up; shut, it leaves the lamps as they were. */
        if (!picked && (ost.opt_page > 0 || mode != EZ2_MODE_10RADIO))
            select_fx_lamps(mode, &ost);
        lights_frame(EZ2_LIGHTS_SELECT, mode_name);
        if (picked && fade_gone(&fd, frames)) {
            *out = &courses->courses[cur];
            break;
        }
        if (!picked && !mode_lead_on()) {
            subsec++;
            if (subsec == 60) {
                secs--;
                subsec = 0;
                if (secs < 10)
                    timecount_play(root);
            }
            if (secs <= 0) {
                secs = 0;
                ost.opt_page = 0;          /* f_20c6bc = 0: time picks */
                ost.p2_opt_page = 0;
                picked = 1;
                fade_leave(&fd, frames);
                if (snd_decide) ezSoundPlay(snd_decide, 0);
            }
        }
        if (!picked && auto_go && frames >= 30) {
            *out = &courses->courses[cur];
            take_shot(shot);
            picked = 1;
            fade_leave(&fd, frames);
        }
        if (frame_limit >= 0 && frames >= frame_limit) {
            *out = &courses->courses[cur];
            break;
        }

        /* The cursor channel's art and table, keyed like the song wheel's. */
        if (art_for != cur) {
            art_for = cur;
            if (disc) { ezTextureFree(disc); disc = 0; }
            if (info) { ezTextureFree(info); info = 0; }
            if (fam) {
                snprintf(rel, sizeof rel, "system\\Channel_Disc\\%s\\%s.bmp",
                         fam, courses->courses[cur].key);
                disc = ezTextureLoad(rel);
                snprintf(rel, sizeof rel, "system\\Channel_info\\%s\\%s.bmp",
                         fam, courses->courses[cur].key);
                info = ezTextureLoad(rel);
                if (msc) {
                    if (tag) ezTextureFree(tag);
                    snprintf(rel, sizeof rel, "system\\Channel_Tag\\%s\\%s.bmp",
                             fam, courses->courses[cur].key);
                    tag = ezTextureLoad(rel);
                }
            }
            ez2_mode_ranking_load(root, mode_name, courses->courses[cur].key,
                                  0, &mr);
        }
        /* The preview from the family's own directory, after the select's
         * thirty-tick dwell. */
        if (!mode_lead_on())
            idle++;
        if (prev_for != cur && idle > EZ2_WHEEL_IDLE_PREVIEW && fam) {
            if (prev) { ezSoundStop(prev); ezSoundFree(prev); prev = 0; }
            prev_for = cur;
            snprintf(rel, sizeof rel, "system\\preview_%s\\%s.ssf", fam,
                     courses->courses[cur].key);
            if (ez2_vfs_resolve(root, rel, pp, sizeof pp) &&
                (prev = ezSoundLoad(pp)) != 0)
                ezSoundPlay(prev, 1);
        }

        /* A white key that shuts the layer arms the confirm at once, FX1
         * only once the panel has slid away: g_37dcf08, cleared while the
         * layer is up and set again when the slide is back at 0. */
        select_opts_slide(&ost);
        if (ost.opt_page > 0)
            confirm_ok = 0;
        else if (ost.opt_slide <= 0.0f)
            confirm_ok = 1;

        ezBeginFrame();
        fill_screen(0xff101018);
        skinned = 0;
        /* The backdrop, and only the backdrop, takes the canvas. */
        ezPushAnchor(g_bg_anchor);
        if (!msc && bgclip && ez2_bga_clip_frames(bgclip) > 0)
            ez2_bga_clip_draw(bgclip, frames % ez2_bga_clip_period(bgclip));
        ezPopAnchor();

        /* The scroll chases the cursor by thirds of the ring-shortest way
         * (songselectupdate2.cpp:1206-1224), snapping inside one unit. */
        {
            float n100 = (float)(courses->count * 100);
            float target = (float)(cur * 100);
            float d = target - scroll;

            if (d > (float)(courses->count * 50))
                scroll -= (n100 - d) * 0.33333334f;
            else {
                if ((float)(-courses->count * 50) > d)
                    d = n100 + d;
                scroll += d * 0.33333334f;
            }
            if (1.0f > d && d > -1.0f)
                scroll = target;
            if (scroll > n100) scroll -= n100;
            if (0.0f > scroll) scroll += n100;
        }
        /* A theme's skin draws the whole screen (the classic art below is
         * its fallback, as on every skinned screen). */
        if (msc) {
            channel_scene_feed(msc, mode_name, courses, cur, scroll, discs, ndiscs, disc,
                               info, tag, &mr, secs, picked, rank_on, &ost);
            if (msc_cur >= 0 && msc_cur != cur)
                menu_scene_event(msc, EZS_HIT_MENU_MOVE);
            msc_cur = cur;
            if (menu_skin_draw(msc)) {
                skinned = 1;
                /* a skin with no option rows of its own gets the game's */
                if ((ost.opt_slide > 0.0f || ost.p2_opt_slide > 0.0f) &&
                    !ez2_scene_wants_list(menu_scene_raw(msc), "Options")) {
                    select_opts_layers_draw(&ost, mode_name, frames);
                }
                goto channel_skinned;
            }
            menu_scene_draw(msc);   /* a recorded run's recorder hears it */
        }
        {
            int i;

            for (i = 0; i < ndiscs; i++) {
                float pos = (float)(i * 100) - scroll;
                float ang, y;

                if (pos > (float)(courses->count * 50))
                    pos -= (float)(courses->count * 100);
                if ((float)(-courses->count * 50) > pos)
                    pos += (float)(courses->count * 100);
                if (!(pos > -150.0f && 150.0f > pos))
                    continue;
                ang = (float)(int)(pos * 1.28f) * (6.2831853f / 1024.0f);
                y = (float)sin(ang) * 330.0f + 130.0f;
                ezSetCombiner(0);
                if (mask) {
                    ezSetBlend(9, 6);
                    draw_texture(mask, 49.0f, y, 202.0f, 200.0f, 0xffffffff);
                }
                if (discs[i]) {
                    ezSetBlend(2, 2);
                    draw_texture(discs[i], 49.0f, y, 202.0f, 200.0f, 0xffffffff);
                }
            }
            ezSetBlend(5, 6);
        }
        if (layout && ez2_bga_clip_frames(layout) > 0)
            draw_clip_wide(layout, frames % ez2_bga_clip_period(layout));
        select_opts_hint_draw(&ost, layout, mode_name, 1, frames);
        if (infopanel && ez2_bga_clip_frames(infopanel) > 0) {
            int n = ez2_bga_clip_frames(infopanel);

            ez2_bga_clip_draw(infopanel, frames < n ? frames : (n > 15 ? 15 : n - 1));
        }
        {
            ez2_bga_clip *ic = info_up ? info_d : info_u;

            if (ic && ez2_bga_clip_frames(ic) > 0) {
                if (info_for != cur) {
                    snprintf(rel, sizeof rel, "system\\Channel_info\\%s\\%s.bmp",
                             fam ? fam : "", courses->courses[cur].key);
                    if (info_u) ez2_bga_clip_set_texture(info_u, 1, 0, rel);
                    if (info_d) ez2_bga_clip_set_texture(info_d, 1, 0, rel);
                    info_for = cur;
                }
                ez2_bga_clip_draw(ic, frames % ez2_bga_clip_period(ic));
            } else if (info) {
                draw_texture(info, 24.0f, 96.0f, 0.0f, 0.0f, 0xffffffff);
            }
        }
        (void)disc;

        /* drawRankTable(120, 89): eight rows, 37 apart - BEHIND THE RANK
         * PANEL'S GATE. drawRankTable @0x432bb0 offsets every glyph by
         * `f_20c69c - k_tableOriginX` (the slide, 0..213, minus 213: it
         * comes in from the left) and tints it `f_20c698` in all four
         * channels (the brightness), and both are driven by update2's ramp
         * off g_1b2eb74 - so at rest the table is 213 px off to the left
         * at brightness 0: invisible. The port drew it at rest, full
         * bright, over the disc column (the owner's "quite broken",
         * 2026-09-03). */
        if (rank_on) {
            rank_ramp += 16.0f;
            if (rank_ramp >= 300.0f) rank_ramp = 300.0f;
            rank_slide += (300.0f - rank_ramp) * 0.02f * 4.0f;
            if (rank_slide >= 213.0f) rank_slide = 213.0f;
            rank_bright += 0x19;
            if (rank_bright >= 0xfe) rank_bright = 0xff;
        } else {
            rank_ramp = 0.0f;
            rank_slide -= 25.0f;
            if (rank_slide <= 1.0f) rank_slide = 0.0f;
            rank_bright -= 0x19;
            if (rank_bright <= 1) rank_bright = 0;
        }
        /* Drawn at every brightness, as drawRankTable is (the original's
         * panel and glyphs are in the list at alpha 0, parked at x -206). */
        {
            select_rank_table_draw(root, mode_name, courses->courses[cur].key,
                                   120.0f, 89.0f, rank_slide - 213.0f,
                                   rank_bright);
            (void)art; (void)mr;
        }

        /* THE OPTION LAYER over the page and under the clock and the seat
         * plates (update @0x443380's phase 4). The effector row's is the
         * cabinet's, for both sides; each player's own is beside it. */
        select_opts_layers_draw(&ost, mode_name, frames);
        judge_code_draw(&jcode, 390.0f);

        /* No caption, no legend: the level is not drawn on this page, only
         * published on confirm (SCREEN-AUDIT.md 4.17). */
        timefont_draw(secs);
        credit_plate_draw(root);
        if (!cards_seat_draw(0, 0) && seat1 && ez2_bga_clip_frames(seat1) > 0)
            ez2_bga_clip_draw(seat1, frames % ez2_bga_clip_period(seat1));
        if (g_p2_join)
            (void)cards_seat_draw(1, 0);
        else if (wait2 && ez2_bga_clip_frames(wait2) > 0)
            ez2_bga_clip_draw(wait2, frames % ez2_bga_clip_period(wait2));
channel_skinned:
        draw_fade(fade_level(&fd, frames));
        if (mode_lead_draw()) {
            ezEndFrame();
            ezPresent();
            menu_events(ev, 16, TT_NONE);
            frame_pace();
            continue;
        }
        if (outro_frame == 0 && frames == 0 && snd_outro)
            ezSoundPlay(snd_outro, 0);
        if (!skinned && outro && outro_frame < ez2_bga_clip_frames(outro)) {
            ez2_bga_clip_draw(outro, outro_frame);
            outro_frame++;
        }
        ezEndFrame();
        if (frame_limit > 0 && frames == frame_limit - 1)
            take_shot(shot);
        ezPresent();
        frames++;

        /* NO HOLD TO SPIN. inputRadioMix @0x43cf30 carries a repeat (a
         * counter on `heldFor(0x1e) >= 0x96`, stepping at >= 5 and
         * resetting), but slots 0x1e / 0x1d are never driven - bindButtons
         * @0x418c90 fills 0x00..0x19 only (decomp 87b08bd) - so it is dead
         * and a held control steps the channels once. The port spun them
         * until 2026-10-01. */

        nev = menu_events(ev, 16, TT_NONE);
        if (!picked && frames > fade_in_frames(&fd))
            judge_code_tick(&jcode, root, ev, nev);
        /* FX3 repeats on the note skin while held, as on the song select:
         * armed at 150 ms, a step every five frames, never at skin 7. */
        if (!picked && ost.opt_page == 1 && ezInputDown(EZ_IN_EFFECT3) &&
            ez2_select_fx3_repeats(mode, ost.opt_a4)) {
            hold3++;
            if (hold3 > EZ2_WHEEL_HOLD_ARM && (hold3 - EZ2_WHEEL_HOLD_ARM) % 5 == 0 &&
                nev < (int)(sizeof ev / sizeof ev[0])) {
                memset(&ev[nev], 0, sizeof ev[nev]);
                ev[nev].channel = EZ_IN_EFFECT3;
                ev[nev].down = 1;
                nev++;
            }
        } else {
            hold3 = 0;
        }
        if (!picked) {
            int what = select_own_keys(&ost, mode_name, ev, nev, own_held, 1, frames);

            if (what)
                channel_sound(what & SELECT_OWN_SKIN ? snd_skin
                              : what & SELECT_OWN_STEP ? snd_effsnd : snd_efftab);
        }
        for (k = 0; k < nev; k++) {
            int ch;

            if (!ev[k].down || picked)
                continue;
            /* Either panel, once both seats are taken or in the two wide
             * radio modes (core.c). */
            ch = menu_channel(ev[k].channel, both);
            /* THE LAYER'S KEYS: while it is up the wheel waits and nothing
             * picks a channel. update2 @0x446540, the same arms as the song
             * select's; what FX2..FX4 step is the mode's (ez2/selectopts.h). */
            if (ch == EZ_IN_EFFECT1) {
                if (ezInputDown(EZ_IN_PEDAL) || ezInputDown(EZ_IN_P2_PEDAL))
                    continue;
                select_opts_fx1(&ost, 2);
                channel_sound(snd_efftab);
                menu_scene_event(msc, EZS_HIT_OPTION_TAB);
                continue;
            }
            if (ost.opt_page > 0) {
                int n = ez2_mode_style_count(mode), nv = g_mix_style;

                switch (ch) {
                case EZ_IN_KEY1: case EZ_IN_KEY3: case EZ_IN_KEY5:
                    ost.opt_page = 0;
                    confirm_ok = 1;
                    channel_sound(snd_efftab);
                    menu_scene_event(msc, EZS_HIT_OPTION_TAB);
                    break;
                case EZ_IN_EFFECT2: case EZ_IN_EFFECT3: case EZ_IN_EFFECT4:
                    if (select_opt_press(&ost, mode, 2 + (ch - EZ_IN_EFFECT2)))
                        menu_scene_event(msc, EZS_HIT_OPTION_STEP);
                    channel_sound(snd_effsnd);
                    break;
                /* the panel skin: the black keys stop at the ends, the
                 * pedal goes round and waits for FX1 to be up */
                case EZ_IN_KEY2: case EZ_IN_KEY4:
                    nv += ch == EZ_IN_KEY2 ? -1 : 1;
                    if (nv < 0 || nv >= n)
                        nv = g_mix_style;
                    break;
                case EZ_IN_PEDAL:
                    if (n > 0 && !ezInputDown(EZ_IN_EFFECT1))
                        nv = (nv + 1) % n;
                    break;
                default:
                    break;
                }
                if (nv != g_mix_style) {
                    g_mix_style = nv;
                    g_mix_style2 = -1;         /* both sides' */
                    ost.stylepanel_at = frames;
                    channel_sound(snd_skin);
                    menu_scene_event(msc, EZS_HIT_STYLE_CHANGE);
                }
                continue;
            }
            switch (ch) {
            case EZ_IN_SCRATCH_UP:
                if (ezInputDown(EZ_IN_START) || ezInputDown(EZ_IN_P2_START))
                    break;             /* the wheel waits while a START is held */
                /* Direct, no ease - the radio handlers' own shape: a bare
                 * `f84 -= 1` with no chart reset and no angle step, unlike
                 * every other wheel in the file. Channel 0x0f steps DOWN the
                 * index here where the song wheel steps up. */
                cur = (cur + courses->count - 1) % courses->count;
                idle = 0;
                if (snd_move) { ezSoundStop(snd_move); ezSoundPlay(snd_move, 0); }
                break;
            case EZ_IN_SCRATCH_DOWN:
                if (ezInputDown(EZ_IN_START) || ezInputDown(EZ_IN_P2_START))
                    break;
                cur = (cur + 1) % courses->count;
                idle = 0;
                if (snd_move) { ezSoundStop(snd_move); ezSoundPlay(snd_move, 0); }
                break;
            case EZ_IN_EFFECT4:
                if (ezInputDown(EZ_IN_PEDAL) || ezInputDown(EZ_IN_P2_PEDAL))
                    break;
                rank_on = !rank_on;        /* g_1b2eb74 toggles */
                break;
            /* The confirm is the white keys - inputRadioMix's arm
             * (src/songselectinput.cpp:1738-1771) tests `getState(0x0a /
             * 0x0c / 0x0e) == 2`, P1's keys 1/3/5 - not START, which on
             * this screen is the join (SCREEN-AUDIT.md 4.5). */
            case EZ_IN_KEY1: case EZ_IN_KEY3: case EZ_IN_KEY5:
                if (!confirm_ok || ezInputDown(EZ_IN_EFFECT1) ||
                    ezInputDown(EZ_IN_START) || ezInputDown(EZ_IN_P2_START))
                    break;
                picked = 1;
                fade_leave(&fd, frames);
                if (snd_decide) ezSoundPlay(snd_decide, 0);
                menu_scene_event(msc, EZS_HIT_MENU_DECIDE);
                break;
            default:
                break;
            }
        }
        frame_pace();
    }
    lights_off();

    if (prev) { ezSoundStop(prev); ezSoundFree(prev); }
    if (snd_move) ezSoundFree(snd_move);
    if (snd_decide) ezSoundFree(snd_decide);
    if (snd_efftab) { ezSoundStop(snd_efftab); ezSoundFree(snd_efftab); }
    if (snd_effsnd) { ezSoundStop(snd_effsnd); ezSoundFree(snd_effsnd); }
    if (snd_skin)   { ezSoundStop(snd_skin);   ezSoundFree(snd_skin); }
    judge_code_free(&jcode);
    select_opts_get(opts, &ost);
    ez2_bga_clip_free(ost.optpanel);
    ez2_bga_clip_free(ost.optpanel2);
    ez2_bga_clip_free(ost.stylepanel);
    select_opts_free2(&ost);
    {
        int i;

        for (i = 0; i < ndiscs; i++)
            if (discs[i]) ezTextureFree(discs[i]);
    }
    if (mask) ezTextureFree(mask);
    ez2_bga_clip_free(layout);
    ez2_bga_clip_free(infopanel);
    ez2_bga_clip_free(info_u);
    ez2_bga_clip_free(outro);
    if (snd_outro) { ezSoundStop(snd_outro); ezSoundFree(snd_outro); }
    ez2_bga_clip_free(info_d);
    ez2_bga_clip_free(seat1);
    ez2_bga_clip_free(wait2);
    menu_scene_close(msc);
    if (tag) ezTextureFree(tag);
    /* Phases 8/9 for the radio family: the channel's eyecatch with the
     * Stage_1 plate before the first stage (update2:955-985). */
    if (picked && ezPlatformPump())
        run_eyecatch(root, mode_name, courses->courses[cur].key, 1,
                     frame_limit, shot);
    if (disc) ezTextureFree(disc);
    if (info) ezTextureFree(info);
    rank_art_free(&art);
    ez2_bga_clip_free(bgclip);
    return *out != 0;
}

/* THE TITLE - the attract loop's face: titleloop/Title.str looping under
 * Common/pressstart.str, with Title.ssf behind them, until START. Returns 1
 * to proceed, 0 when the window closed. Under --auto it proceeds after a
 * short beat so the arcade loop stays testable unattended. 2 = TEST, 3 = the
 * attract cycle's WarningShort, 4 = nobody came: a song plays (demo.c). */
/* What a START press does to the title's sound, from TitleDirector::m44e680
 * @0x44e680 (matched, ../../src/titleseat.cpp). The ctor @0x44e9b0 makes
 * three samples - m_14e0 from System\Title\Title.wav (the attract song,
 * looping), m_14e4 from Title_coin.wav, m_14e8 from start.wav - and the
 * press STOPS the first two before playing the third:
 *
 *     (a quoted block of the reconstruction is left out of this copy)
 *
 * slot 5 being stop and slot 4 play. So the song does not carry on under the
 * closing chart: it cuts, and the trigger is all that is left. */
static void title_start(EzSound *bgm, EzSound *snd_start)
{
    /* A START TAKEN: the game's own volume from here, start.wav included
     * (AttractVolume holds only while nobody is playing). */
    ezp_attract(0);
    if (bgm)
        ezSoundStop(bgm);
    if (snd_start)
        ezSoundPlay(snd_start, 0);
}

/* Whether a START from the other side is too late to join: once the
 * classic corridor (the outro) has run - or, with a skin drawing the title
 * and no corridor to wait on, once the way out is done. */
static int title_handed(int go, int frames, int go_frame, ez2_bga_clip *outro_wait,
                        int skinned, const Fade *fd)
{
    if (!go)
        return 0;
    if (outro_wait)
        return frames - go_frame >= ez2_bga_clip_frames(outro_wait);
    return skinned ? fade_gone((Fade *)fd, frames) : 1;
}

int run_title(const char *root, const char *exe, const char *shot,
                     int auto_go, int fast)
{
    g_screen = "title"; trace_screen();
    lights_off();
    ezp_attract(1);               /* nobody is playing: AttractVolume */
    /* TitleDirector's ctor clears the secret-table flag (g_1b2eb70 = 0
     * @0x44e9b0's field defaults) - a new credit starts on the normal
     * tables. */
    ez2_ranking_set_alt(0);
    g_judge_change = 0;           /* and JUDGEMENT CHANGE (0x44ebc5) */
    g_catch_overlay = 0;          /* and the catch BLACK option (0x44ebe4) */
    /* AND THE PANEL STYLE THE PEDAL PICKED. g_37dcf1c is in the run of option
     * globals resetGlobals430b50 @0x430b50 zeroes at the head of each round
     * (engineTick418e60 @0x418e60, as the player list drains), so a new
     * credit plays STYLE_<mode>1 whatever the last one chose. The port
     * reset the players' option blocks per credit (main.c) but this lives
     * outside them, and the last player's panel skin came back on the next
     * credit (the owner, 2026-10-09). Within a credit it carries, as there. */
    g_mix_style = 0;
    g_mix_style2 = -1;

    char path[2048];
    ez2_bga_clip *loop = 0, *logo = 0, *press = 0, *outro = 0, *scan = 0;
    ez2_bga_clip *ver = 0;
    /* Title_Intro\Coin.str: the screen-open intro (119 frames), ticked by
     * update @0x44df60 between the background and the logo while
     * `m_1648 = (have != 0) ? 1 : (need == 0)` - always in free play.
     * Common\InsertCoin.str replaces the press-start prompt while
     * `have < need`, and Common\Coin.str runs over the prompt on every coin
     * in coin mode (SCREEN-AUDIT.md 1.3, 1.10). */
    ez2_bga_clip *coin_intro = 0, *insert = 0, *coin = 0;
    int coin_intro_frame = 0, coin_frame = -1;
    /* The attract cycle: `have == 0 && SatSub(now, m_1628) >= 0xb3b0 &&
     * need != 0` - 46 s idle in coin mode with no coin - orders a 128-frame
     * fade (ScrFader 2,2) and leaves with code 3 = WarningShort, then a
     * fresh title (update2 @0x44f4d0, 1.9). TEST leaves with code 2 and
     * runGame likewise builds a fresh title after the menu (1.12). */
    int attract = 0, restart = 0;
    /* THE PORT'S OWN (demo.c): nobody for a minute, no button and no card */
    const int demo_after = auto_go || g_title_probe ? 0 : demo_wait_frames();
    int demo = 0, demo_from = 0;
    EzSound *bgm = 0, *snd_start = 0;
    Fade fd;
    int frames = 0, go = 0, go_frame = 0;
    int seat[2] = { 0, 0 };           /* findListA(0/1): who START has seated */
    int coin_frames = 0;              /* m_restart - frames with a coin in */
    /* --title-probe's tally: how the frame's luminance moved. */
    int luma_prev = -1, luma_min = 256, luma_max = -1;
    int luma_jumps = 0, luma_read = 0;
    /* The one frame the coin intro is drawn PAST its end, at its frame 0
       (below): a single dark frame the original also shows, and one the
       jump detector must not count - it is a step of ~60%, twice the
       colour-key threshold, and it is the cabinet's own picture. */
    int intro_reset_frame = -1;
    /* Counted only while the screen is IDLE - before START. That is the
       window where the ONLY thing moving is the background chart cycling
       its cells, so it isolates the animation from the closing chart and
       from the fade, both of which move the luminance on their own and
       would otherwise mask a frozen background. */
    int idle_frames = 0, idle_moved = 0;
    /* Sampled on the frame START is taken - not later, so the answer does
       not depend on how far the start sample has got. -1 means the sound
       never loaded. */
    int snd_bgm_after = -1, snd_start_after = -1;
    /* THE ART BY ROLE (screens/title.ini, ez2/screenspec.h): every clip,
     * sound and glyph pattern below is asked of the manifest by name and
     * falls back to the path written here; the rules stay in this file.
     * A theme's title.ini changes the art and offsets, nothing else. */
    /* On the heap and ACTIVE: a role's position rides on its clip, and the
     * manifest hot reload (screens.c) re-points and re-places them while
     * the screen is up. */
    ez2_screen_spec *spec = (g_title_spec = screen_spec_reload(g_title_spec, "title.ini"));
    /* A theme's scene behind the title (SCENE-RENDERER.md step 4), in place
     * of the road; the logo, plates and prompts stay the screen's. */
    menu_scene *msc = menu_skin_open(spec);
    int msc_go = 0;
    char version_words[16] = "";
    int version_number = 0;

    loop = screen_clip_open(spec, root, 0, "background",
                            "system\\title\\titleloop\\Title.str", 0);
    /* THE LOGO IS ITS OWN CHART, and it was simply never opened - which is
       why the attract screen had a corridor and no EZ2AC on it. The matched
       TitleDirector ctor @0x44e9b0 (../../src/titlector.cpp) loads five
       looping charts under System\\Title, and its update @0x44df60
       (../../src/titledirector.cpp) ticks them in this order: the background
       (m_1d4 = TitleLoop\\Title.str), the coin chart while it runs, THE LOGO
       (m_12c0 = Logo\\Logo.str), the version plate (m_a48), and then either
       the attract chart or the prompt. The version plate wants its digits
       set through setCell and is not drawn yet. */
    /* NO SCANLINE OVERLAY. The ctor @0x44e9b0 attaches Common\Scanline.str
       to m_10a4 and the ORIGINAL NEVER TICKS IT: the decomp side scanned
       .text for the displacement (REQUESTS.md, 2026-09-03) and found only
       the ctor's two sites, 0x44ea9b and 0x44f092, inside the one function
       0x44e9b0..0x44f2da; Title.str's rows reference only title0000..0019
       and that art has no lines baked in. The port drew one for a while on
       the owner's cabinet observation (2026-08-30); once the owner
       concluded the cabinet runs this very binary (2026-09-03) the bytes
       are the authority and the draw went, load and all. */
    logo = screen_clip_open(spec, root, 0, "logo",
                            "system\\title\\Logo\\Logo.str", 0);
    /* THE VERSION PLATE - the ctor's +0xa48 chart (../../src/titlector.cpp:163),
     * ticked by update @0x44df60 right after the logo. Two spellings: at or
     * under 999 it is `common\ver.str` with three digit cells, and over 999
     * `common\ver_over.str` with a fourth for the thousands. The number is
     * "GameVersion" out of system\title\common\version.ini, read through the
     * same profile loader as EZ2AC.ini (KEngineApp::loadProfiles @0x401240) -
     * a file that will not load leaves it at zero, which is the original's
     * own fallback.
     *
     * The cells are 1 (thousands, over form only), 2, 4, 5 - THREE IS SKIPPED,
     * and it is the separator the .str draws itself. Each takes one of the ten
     * `common\ver_%d.bmp` glyphs. */
    {
        int vn = 0;

        if (ez2_vfs_resolve(root, "system\\title\\common\\version.ini",
                            path, sizeof path))
            vn = ez2_ini_int_at(path, exe, "GameVersion", 0);
        /* THE PORT'S OWN BUILD, when the build knows it (cmake/version.cmake:
         * the repository's commit count, 1510 reading "15.10") - the number
         * on the title tracks the executable, not the data (the owner,
         * 2026-09-06). Built without git it is 0 and the data's stays. */
        if (EZ2PORT_BUILD > 0 && !ez2_faithful())
            vn = EZ2PORT_BUILD;
        /* the plate's reading: "1.51", "15.10" past 999 */
        snprintf(version_words, sizeof version_words, "%d.%02d", vn / 100, vn % 100);
        version_number = vn;
        ver = vn > 999
            ? screen_clip_open(spec, root, 0, "version_over",
                               "system\\title\\common\\ver_over.str", 0)
            : screen_clip_open(spec, root, 0, "version",
                               "system\\title\\common\\ver.str", 0);
        if (ver) {
            static const int cell[4] = { 1, 2, 4, 5 };
            int digit[4], q;

            digit[0] = vn / 1000 % 10;
            digit[1] = vn / 100 % 10;
            digit[2] = vn / 10 % 10;
            digit[3] = vn % 10;
            for (q = (vn > 999) ? 0 : 1; q < 4; q++) {
                char leaf[64];

                /* The GAME-RELATIVE name, not a vfs_resolve'd one: the ten
                 * glyphs ship as `.abm` and only ezTextureLoad knows the
                 * .bmp -> .abm fallback (platform/common/ezpath.c). Resolving
                 * the .bmp here would simply fail and set no digit at all. */
                snprintf(leaf, sizeof leaf,
                         screen_texture_ref(spec, 0, "ver_digit",
                                            "system\\title\\common\\ver_%d.bmp"),
                         digit[q]);
                ez2_bga_clip_set_texture(ver, cell[q], 0, leaf);
            }
        }
    }
    press = screen_clip_open(spec, root, 0, "prompt",
                             "system\\title\\Common\\pressstart.str", 0);
    insert = screen_clip_open(spec, root, 0, "insertcoin",
                              "system\\title\\Common\\InsertCoin.str", 0);
    coin = screen_clip_open(spec, root, 0, "coin",
                            "system\\title\\Common\\Coin.str", 0);
    if (g_credit.have != 0 || g_credit.need == 0)
        coin_intro = screen_clip_open(spec, root, 0, "coin_intro",
                                      "system\\title\\Title_Intro\\Coin.str", 0);
    /* THE CLOSING ANIMATION. START does not cut to the mode select: the
       handoff @0x44dec0 (TitleDirector::m44dec0, matched) sets m_attract, and
       from that frame update @0x44df60 ticks m_82c - Title_Outro\Intro.str,
       attached with the loop flag CLEAR so it plays once - in place of the
       prompt, and the screen ends when that chart reports done (`if
       (c->isDone()) soundBank->v0(1)`). The background and the logo keep
       running underneath, because update ticks them before the branch.
       The clip carries its own black layers (0_black.bmp on three of its
       six), so it fades itself out and wants no fade of ours over it. */
    outro = screen_clip_open(spec, root, 0, "outro",
                             "system\\title\\Title_Outro\\Intro.str", 0);
    /* A skin draws the title without the corridor: START leaves at once,
     * on the theme's way out, with nothing to wait for. */
    ez2_bga_clip *outro_wait = menu_scene_is_skin(msc) ? 0 : outro;
    int skinned_title = menu_scene_is_skin(msc);
    bgm = screen_sound_open(spec, root, 0, "bgm", "system\\title\\Title.wav");
    /* THE START SOUND. m44e680 @0x44e680 (TitleDirector::m44e680, matched -
       src/titleseat.cpp) is what a START press reaches, and after it seats
       the player and runs the handoff it PLAYS the sample the ctor made from
       "start.wav": `m_14e8->s4(0)`, slot 4 being play. The tree ships it as
       system\title\start.ssf, the same .wav -> .ssf redirection the
       textures get. */
    snd_start = screen_sound_open(spec, root, 0, "start", "system\\title\\start.wav");
    /* The ctor starts Title.wav only with `AdvSound == 1` or coins in;
     * update2 re-issues the play every frame while `have != 0` (1.11). */
    if (bgm && title_sings())
        ezSoundPlay(bgm, 1);

    if (g_title_probe)
        printf("title: charts bg=%d logo=%d prompt=%d outro=%d\n",
               loop != 0, logo != 0, press != 0, outro != 0);

    fade_reset(&fd);
    /* THE TITLE DOES NOT FADE IN. Its first frame is fully lit on the
     * original - measured 2026-09-08 (tools/oracle): frame 0 of the title
     * screen draws the logo, the prompt and the copyright at full colour
     * where this ramped from black for twelve frames. */
    fd.in_frames = -1;

    while (ezPlatformPump()) {
        EzInputEvent ev[32];
        int nev, k;

        if (frames == 40)               /* settled: the next screen, meanwhile */
            warm_mode_select(root);
        ez2_lights_title_seated(seat[0] || seat[1]);
        lights_title_seats(seat[0], seat[1]);
        /* update2 counts m_restart up while `have > 0` and tickLamps restarts
         * the lamp walk on its first frame (src/titledirector.cpp). */
        if (g_credit.have > 0 && ++coin_frames == 1)
            ez2_lights_title_restart();
        lights_frame(EZ2_LIGHTS_TITLE, 0);
        if (go && outro_wait && ez2_bga_clip_frames(outro_wait) > 0) {
            int n = ez2_bga_clip_frames(outro_wait);

            /* (with a theme's longer way out, the last pose is held until
               the transition is done - the theme's pace) */
            if (frames - go_frame >= n && (fd.leave_at < 0 || fade_gone(&fd, frames)))
                break;
            /* THE TAIL IS A HOLD, and it is the original's hold: the chart
               runs 240 frames but its moving layer (41 cells) has its last
               pose at 81, so the corridor rush finishes in ~1.4s and the
               remaining ~2.6s is the last frame held until isDone. The
               engine covers that with the ScrFader m44dec0 orders at START
               (@0x450420, a 2->2 fade); the port's own fade is ten frames,
               so starting it at START would simply hide the animation.
               Running it over the last ten frames instead keeps the
               animation visible and still leaves on a fade rather than a
               cut. The clip's three black layers do NOT black the screen
               here: the corridor layer above them draws with ONE/ZERO and
               overwrites them. */
            if (frames - go_frame >= n - fade_out_frames(&fd))
                fade_leave(&fd, frames);
        } else if (go && fade_gone(&fd, frames)) {
            break;
        }
        if (!go && auto_go && frames >= (g_title_probe ? 120 : 30)) {
            go = 1;
            go_frame = frames;
            title_start(bgm, snd_start);
            snd_bgm_after   = bgm ? ezSoundPlaying(bgm) : -1;
            snd_start_after = snd_start ? ezSoundPlaying(snd_start) : -1;
            if (!outro_wait)
                fade_leave(&fd, frames);
        }

        if (msc && go && !msc_go)
            menu_scene_event(msc, EZS_HIT_MENU_DECIDE);
        msc_go = go;
        if (msc) {
            menu_scene_word(msc, "version", version_words);
            menu_scene_signal(msc, EZS_SIG_VERSION, (float)version_number);
            menu_scene_signal(msc, EZS_SIG_SEATED, (float)seat[0]);
            menu_scene_signal(msc, EZS_SIG_P2 + EZS_SIG_SEATED, (float)seat[1]);
            menu_scene_signal(msc, EZS_SIG_LEAVING, go ? 1.0f : 0.0f);
            menu_scene_signal(msc, EZS_SIG_CREDIT_SHOWN, 1.0f);
            {
                /* THE DECK: a START takes a seat while a credit is there -
                 * the first starts the game, one from the other side
                 * during the outro joins (the arm below) */
                DeckHints dh;
                int side, handed = title_handed(go, frames, go_frame, outro_wait,
                                                skinned_title, &fd);

                deck_hints_clear(&dh);
                for (side = 0; side < 2; side++)
                    if (ez2_credit_enough(&g_credit) && frames >= 20 && !seat[side] && !handed)
                        dh.side[side][DECK_START] = go ? EZS_ACT_JOIN : EZS_ACT_START;
                menu_scene_deck(msc, &dh);
            }
        }
        ezBeginFrame();
        fill_screen(0xff000000);
        if (menu_skin_draw(msc))
            goto title_skinned;
        /* The road and the scanline over it are the backdrop; the logo, the
         * version plate and the START prompt are the screen's own. */
        if (!menu_scene_draw(msc)) {
            ezPushAnchor(g_bg_anchor);
            if (loop && ez2_bga_clip_frames(loop) > 0)
                ez2_bga_clip_draw(loop, frames % ez2_bga_clip_period(loop));
            ezPopAnchor();
        }
        /* ONE FRAME PAST ITS END, AT FRAME 0: the original's coin chart is
         * reset on isDone and drawn once more before the director drops it
         * (play5k_hits title frame 119 shows coin0000 after 0..58 over
         * frames 0..118, then nothing). */
        if (coin_intro && coin_intro_frame <= ez2_bga_clip_frames(coin_intro)) {
            int cn = ez2_bga_clip_frames(coin_intro);

            ez2_bga_clip_draw(coin_intro, coin_intro_frame < cn ? coin_intro_frame : 0);
            if (coin_intro_frame == cn)
                intro_reset_frame = frames;
            coin_intro_frame++;
        }
        if (logo && ez2_bga_clip_frames(logo) > 0)
            ez2_bga_clip_draw(logo, frames % ez2_bga_clip_period(logo));
        /* update @0x44df60's order: background, coin chart, logo, THEN the
         * version plate, then the attract chart or the prompt. */
        if (ver && ez2_bga_clip_frames(ver) > 0)
            ez2_bga_clip_draw(ver, frames % ez2_bga_clip_period(ver));
        /* The prompt until START, the closing chart after it - the same
           either/or the original's update makes on m_attract. */
        if (go && outro && ez2_bga_clip_frames(outro) > 0) {
            int on = ez2_bga_clip_frames(outro);

            ez2_bga_clip_draw(outro, frames - go_frame < on ? frames - go_frame : on - 1);
        }
        else {
            int use_press = ez2_credit_enough(&g_credit) || !insert;

            if (use_press)
                press_start_draw(press, frames);
            else if (ez2_bga_clip_frames(insert) > 0)
                ez2_bga_clip_draw(insert, frames % ez2_bga_clip_period(insert));
            if (coin && coin_frame >= 0 && coin_frame < ez2_bga_clip_frames(coin)) {
                ez2_bga_clip_draw(coin, coin_frame);
                coin_frame++;
            }
        }
        if (!loop)
            ezDrawText(240, 220, "EZ2PORT - PRESS START", 0xffffffff);
        credit_plate_draw(root);
title_skinned:
        update_title_note();
        draw_fade(fade_level(&fd, frames));
        ezEndFrame();
        take_shot(shot);          /* --screen title --shot FILE [--shot-skip N] */
        if (g_title_probe) {
            int lv = ezFrameLuma();

            if (lv >= 0) {
                luma_read++;
                if (lv < luma_min) luma_min = lv;
                if (lv > luma_max) luma_max = lv;
                if (luma_prev >= 0) {
                    if (!go) {
                        idle_frames++;
                        if (lv != luma_prev)
                            idle_moved++;
                    }
                    /* THE COLOUR-KEY DEFECT'S SIGNATURE IS A JUMP, not a
                       level. The attract background is a slow pan: with the
                       key right, consecutive frames sit within about 4% of
                       each other (measured: a smooth 129..139 walk with no
                       step over 5). With bright art being keyed away, whole
                       cells drop out and the series swings - 131, 89, ...,
                       132, 89, 134 - steps of ~32% and ~50%. 25% is clear of
                       both. Counted only while IDLE (the closing chart
                       darkens on purpose) and only after the fade-IN has
                       finished, which ramps 0 to 130 in twelve frames and is
                       nothing but large steps. */
                    if (!go && frames > 20 && luma_prev >= 20 &&
                        frames != intro_reset_frame &&
                        frames != intro_reset_frame + 1) {
                        int d = lv - luma_prev;

                        if (d < 0)
                            d = -d;
                        if (d * 4 > luma_prev)
                            luma_jumps++;
                    }
                }
                /* EZ2_LUMA_TRACE=1 prints the series a failure is read
                   from - it is how the thresholds above were chosen, and it
                   is the first thing to look at when this test goes red. */
                if (getenv("EZ2_LUMA_TRACE"))
                    printf("LUMA %d %d\n", frames, lv);
                luma_prev = lv;
            }
        }
        if (frames == 25)
            take_shot(shot);
        ezPresent();
        frames++;

        nev = menu_events(ev, 32, TT_NONE);
        /* A coin landed (g_coinInserted): Common\Coin.str restarts over the
         * prompt in coin mode (`m_1638 == 0`), and a silent title starts
         * its song (update2's `have != 0` arm). */
        if (ez2_credit_take_inserted(&g_credit)) {
            if (g_credit.need != 0)
                coin_frame = 0;
            if (bgm && !go && !ezSoundPlaying(bgm))
                ezSoundPlay(bgm, 1);
        }
        if (!go && !attract && g_credit.need != 0 && g_credit.have == 0 &&
            frames >= 46 * 60) {
            attract = 1;
            fd.out_frames = 128;
            fade_leave(&fd, frames);
        }
        if (nev || cards_in() || (g_credit.need != 0 && g_credit.have != 0))
            demo_from = frames;
        if (!go && !attract && !demo && demo_after && frames - demo_from >= demo_after) {
            demo = 1;
            fd.out_frames = 64;
            fade_leave(&fd, frames);
        }
        if ((attract || demo) && fade_gone(&fd, frames))
            break;
        if (g_title_start && frames >= 20 && nev < 32) {    /* the one that ended a song */
            memset(&ev[nev], 0, sizeof ev[nev]);
            ev[nev].channel = g_title_start == 2 ? EZ_IN_P2_START : EZ_IN_START;
            ev[nev++].down = 1;
            g_title_start = 0;
        }
        for (k = 0; k < nev; k++) {
            /* THE TEST BUTTON, from the attract screen - where an operator
             * presses it on the cabinet: the title leaves with code 2,
             * runGame runs the test screen and builds a NEW title round
             * (the dtor @0x44dcc0 stops the samples; the song restarts). */
            if (ev[k].down && ev[k].channel == EZ_IN_TEST) {
                restart = 1;
                break;
            }
            /* EITHER SIDE STARTS, AND BOTH CAN. update2 @0x44f4d0 tests
               `getState(4) == 2` and `getState(5) == 2` independently every
               frame, each into m44e680 @0x44e680 (src/titleseat.cpp) with
               that side's slot - and that path refuses a side already in
               list A, refuses when consume() @0x418890 says no, and
               otherwise seats it, stops the song and plays start.wav. So a
               second START on the OTHER side while the outro plays seats
               the second player and the mode runs two-player from the
               title. Two gates sit in front of the tests: they live in the
               `have != 0` arm (a counter never bumped ignores START even in
               free play - ez2/credit.h) and behind `m_104 >= 0x14`, twenty
               frames. The seat the port plays is always the P1 side; a
               credit opened from P2's START alone is played there too. */
            if (ev[k].down &&
                (ev[k].channel == EZ_IN_START ||
                 ev[k].channel == EZ_IN_P2_START) &&
                /* a combo's STARTs, its other two down first: no credit */
                !(ezInputCombo() && ((ezInputDown(EZ_IN_EFFECT1) && ezInputDown(EZ_IN_EFFECT4)) ||
                                     (ezInputDown(EZ_IN_EFFECT2) && ezInputDown(EZ_IN_EFFECT3))))) {
                int side = ev[k].channel == EZ_IN_P2_START;
                int handed = title_handed(go, frames, go_frame, outro_wait,
                                          skinned_title, &fd);

                if (g_credit.have == 0 || frames < 20 || seat[side] ||
                    handed || !ez2_credit_consume(&g_credit))
                    continue;
                seat[side] = 1;
                title_start(bgm, snd_start);
                if (!go) {
                    if (demo) {         /* somebody after all: the title is back */
                        demo = 0;
                        fade_reset(&fd);
                        fd.in_frames = -1;
                    }
                    go = 1;
                    g_seat = side;
                    go_frame = frames;
                    snd_bgm_after   = bgm ? ezSoundPlaying(bgm) : -1;
                    snd_start_after = snd_start ? ezSoundPlaying(snd_start) : -1;
                    if (!outro_wait)
                        fade_leave(&fd, frames);
                } else {
                    g_p2_join = 1;
                    /* AND THE SEAT FICTION ENDS HERE. A lone player is
                     * moved onto 1P's channels whatever side they sit at
                     * (ezInputSeat, platform/common/ezinput.c); with both
                     * seats taken there is nothing left to move them onto -
                     * each panel drives its own field - and leaving the
                     * swap on would have the player at the left panel
                     * playing the right-hand field. main.c applies g_seat
                     * for every screen after the title. */
                    g_seat = 0;
                }
            }
        }
        if (restart)
            break;
        /* --fast keeps every frame but stops waiting for it, so the closing
           chart's four seconds do not land on the test suite's wall clock. */
        frame_pace();
    }
    lights_off();
    if (bgm) {
        ezSoundStop(bgm);
        ezSoundFree(bgm);
    }
    if (snd_start) {
        ezSoundStop(snd_start);
        ezSoundFree(snd_start);
    }
    if (g_title_probe) {
        const char *why = 0;

        printf("title: %d frames, luma %d..%d over %d reads, idle %d/%d "
               "moved, jumps %d\n", frames,
               luma_min > luma_max ? -1 : luma_min, luma_max, luma_read,
               idle_moved, idle_frames, luma_jumps);
        printf("title: on start - song playing %d, trigger playing %d\n",
               snd_bgm_after, snd_start_after);

        /* Each test is one of the three defects this screen shipped with. */
        if (!loop || !logo || !press || !outro)
            why = "a chart did not open";          /* the missing logo */
        else if (luma_read < 30)
            why = "the framebuffer could not be read";
        else if (luma_max < 20)
            why = "the screen is black";
        /* The background cycles half a cell per frame, so a working idle
           phase changes the picture on roughly every second frame. A third
           of them is a wide margin under that and still nowhere near what a
           frozen background produces, which is zero. */
        else if (idle_frames < 60 || idle_moved * 3 < idle_frames)
            why = "the picture never changes";     /* the frozen animation */
        else if (luma_jumps > 0)
            why = "the picture jumps";             /* the colour-key flicker */
        /* m44e680 @0x44e680 stops the attract song and plays the trigger.
           Neither is visible in a frame, and both were wrong. */
        else if (snd_start_after != 1)
            why = "the start sound did not play";
        else if (snd_bgm_after == 1)
            why = "the attract song kept playing";

        if (why)
            printf("title: FAIL - %s\n", why);
        else
            printf("title: ok\n");
    }

    menu_scene_close(msc);
    ez2_bga_clip_free(loop);
    ez2_bga_clip_free(scan);
    ez2_bga_clip_free(logo);
    ez2_bga_clip_free(ver);
    ez2_bga_clip_free(press);
    ez2_bga_clip_free(outro);
    ez2_bga_clip_free(coin_intro);
    ez2_bga_clip_free(insert);
    ez2_bga_clip_free(coin);
    if (!ezPlatformPump())
        return 0;
    if (restart)
        return 2;
    if (attract)
        return 3;
    return go ? go : demo ? 4 : 0;
}

/* MODE SELECT - the screen the launcher used to replace with an argument.
 * The real backdrop movie and BGM, the mode's own text plate (the same
 * modetext%02d the intro composites), the scratch to turn, START to
 * confirm. Writes the chosen mode's canonical name and returns 1; 0 when
 * the window closed. */
/* THE MODE SELECT'S OWN CONFIRM HOLD - ModeSelectDirector states 2 and 3
 * (update2 @0x44c860:590-665, SCREEN-AUDIT.md 2.4): state 2 fades to black
 * at -30 a frame while `m_1a40` (Mode_Intro.str) takes the mode's mask and
 * plate (cells 4 and 5 here - see the note at the store); state 3 plays ModeIntro.wav, pumps f9434
 * by 0x14 a frame while it plays, and leaves when the chart is done and
 * f9434 >= 0x1a4. CV2 (mode 12) holds `cv2mix\title\intro.str` with
 * `CV2Mix\title\start.wav` and leaves at f9434 >= 0xc8. No input is read.
 * This, not DrawModeIntroDirector, is the intro a player sees on the way
 * in; the runner never calls runModeIntro before the first song select. */
static ez2_bga_clip *mode_hold_open(const ez2_screen_spec *spec,
                                    const char *root, int mode_index,
                                    EzSound **voice)
{
    char path[2048], img[96];
    ez2_bga_clip *clip = 0;
    /* the family the manifest's variants are picked by: CV2 or the rest */
    const char *mn = mode_index == (int)EZ2_MODE_CV2 ? "CV2Mix" : "5KeyMix";

    *voice = screen_sound_open(spec, root, mn, "hold",
                               mode_index == (int)EZ2_MODE_CV2
                                   ? "system\\CV2Mix\\title\\start.wav"
                                   : "system\\modeselect\\ModeIntro.wav");
    if (mode_index == (int)EZ2_MODE_CV2) {
        if (ez2_vfs_resolve(root, screen_clip_ref(spec, mn, "hold",
                                                  "system\\cv2mix\\title\\intro.str"),
                            path, sizeof path))
            clip = ez2_bga_clip_open(path);
    } else {
        if (ez2_vfs_resolve(root, screen_clip_ref(spec, mn, "hold",
                                                  "system\\modeselect\\VF_ModeInout\\Mode_Intro.str"),
                            path, sizeof path))
            clip = ez2_bga_clip_open(path);
        if (clip && mode_index >= 0 && mode_index < 12) {
            /* THE MASK GOES IN CELL 4, NOT CELL 1. ModeSelectDirector's
             * state 2 stores it with setCell(1, 0, ...) (update2
             * @0x44c860:594) and the port copied that - but Mode_Intro.str's
             * layer 1 is 00_black, the full-screen plate at DESTCOLOR that
             * blacks the frame out, and its layer 4 is the mask slot, which
             * the file fills with 5K ONLY's mask. Stored that way, every
             * mode but the first drew 5K ONLY's dark cutout under its own
             * plate through the burst - "a strange shadow that doesn't line
             * up with the text" (the owner, 2026-09-04) - and the frame
             * lost its black-out. DrawModeIntroDirector's ctor @0x46a260
             * fills the same clip with setCell(4, 0, mask) / (5, 0, plate),
             * which is what the file's layers mean; the port follows that
             * here and treats the mode select's cell 1 as the original's own
             * slip, visible on the cabinet only as far as the burst is
             * bright behind it. */
            const ez2_screen_clip *hc = ez2_screen_clip_get(spec, "hold");
            const char *mask = "system\\modeselect\\VF_ModeInOut\\modetext%02d_m.bmp";
            const char *plate = "system\\modeselect\\VF_ModeInOut\\modetext%02d.bmp";
            int k;

            /* the manifest's cells 4 and 5 stand in for the two patterns */
            for (k = 0; hc && k < hc->ncell; k++) {
                if (hc->cell[k].layer == 4) mask = hc->cell[k].path;
                if (hc->cell[k].layer == 5) plate = hc->cell[k].path;
            }
            snprintf(img, sizeof img, mask, mode_index + 1);
            ez2_bga_clip_set_texture(clip, 4, 0, img);
            snprintf(img, sizeof img, plate, mode_index + 1);
            ez2_bga_clip_set_texture(clip, 5, 0, img);
        }
    }
    return clip;
}

/* The hold's clip on its way to the select (ez2play.h, mode_lead_draw). */
static struct {
    int           allow, on;
    ez2_bga_clip *clip;
    EzSound      *voice, *decide;
    int           frame, settle, tail;
    int           carried;      /* `decide` is a result's voice, and sinks under the plate */
} g_lead;

#define LEAD_SETTLE 2       /* black frames: what the select draws first loads then */
#define LEAD_STILL  5       /* Mode_Intro.str stands still from frame 60 of its 65 */
#define LEAD_SINK   60      /* the result's voice is gone when the plate stands */
#define LEAD_TAIL   95      /* the voice's way out, as long as Mode_Outro.str */

static void lead_clear(void)
{
    ez2_bga_clip_free(g_lead.clip);
    if (g_lead.voice)  { ezSoundStop(g_lead.voice);  ezSoundFree(g_lead.voice); }
    if (g_lead.decide) { ezSoundStop(g_lead.decide); ezSoundFree(g_lead.decide); }
    g_lead.clip = 0;
    g_lead.voice = g_lead.decide = 0;
    g_lead.on = g_lead.frame = g_lead.tail = g_lead.carried = 0;
}

void mode_lead_allow(int on) { g_lead.allow = on; }
int  mode_lead_on(void)      { return g_lead.on; }

/* 1 when the clip is there to hand on. */
static int lead_begin(const ez2_screen_spec *spec, const char *root, int mode_index)
{
    g_lead.clip = mode_hold_open(spec, root, mode_index, &g_lead.voice);
    if (!g_lead.clip || ez2_bga_clip_frames(g_lead.clip) <= 0) {
        lead_clear();
        return 0;
    }
    g_lead.settle = LEAD_SETTLE;
    g_lead.on = 1;
    return 1;
}

int mode_lead_carry(EzSound *snd)
{
    if (!g_lead.allow || !snd)
        return 0;
    lead_clear();
    g_lead.decide = snd;
    g_lead.carried = 1;
    return 1;
}

int mode_lead_stage(const char *root, const char *mode_name)
{
    if (!g_lead.allow)
        return 0;
    if (!g_lead.carried)
        lead_clear();
    g_mode_spec = screen_spec_reload(g_mode_spec, "modeselect.ini");
    if (!lead_begin(g_mode_spec, root, (int)ez2_mode_from_name(mode_name)))
        return 0;
    g_select_asked = ezTimeMsF();
    return 1;
}

int mode_lead_draw(void)
{
    if (!g_lead.on) {
        if (g_lead.voice) {
            if (++g_lead.tail > LEAD_TAIL)
                lead_clear();
            else
                ezSoundVolume(g_lead.voice, -4000 * g_lead.tail / LEAD_TAIL);
        }
        return 0;
    }
    if (g_lead.settle > 0) {
        g_lead.settle--;
        return 1;
    }
    if (g_lead.frame == 0 && g_lead.voice)
        ezSoundPlay(g_lead.voice, 0);
    if (g_lead.carried && g_lead.decide && g_lead.frame <= LEAD_SINK)
        ezSoundVolume(g_lead.decide, -4000 * g_lead.frame / LEAD_SINK);
    ez2_bga_clip_draw(g_lead.clip, g_lead.frame);
    if (++g_lead.frame >= ez2_bga_clip_frames(g_lead.clip) - LEAD_STILL)
        g_lead.on = 0;
    return 1;
}

/* THE MODE SELECT'S FADE, AS THE ORIGINAL DRAWS IT: f95e8 starts at 10 and
 * state 0 adds 10 before the draw, so the first frame is lit at 20 (not
 * black); state 2 takes 30 a frame and floors at 1. A theme's way between
 * screens with a pace of its own runs the shared Fade at that pace
 * instead (transition.c). */
static int mode_fade_level(const Fade *fd, int frames)
{
    int lv;

    if (transition_frames(0, 25) != 25 || transition_frames(1, 9) != 9 ||
        transition_hold_frames() > 0)
        return fade_level(fd, frames);
    lv = 20 + 10 * frames;
    if (lv > 255)
        lv = 255;
    if (fd->leave_at >= 0) {
        lv = 255 - 30 * (frames - fd->leave_at);
        if (lv < 2)
            lv = 1;
    }
    return lv;
}

/* THE NAMES THE PLAYER READS. A skin draws the mode select's words itself,
 * and the plates' words are not ez2_mode_name's: 10RadioMix is "10K
 * COURSE" on its plate, the tabs LIGHT .. SPECIAL - in the language the
 * port's text is in (build/text, strings.<lang>.ini). The plates' keys, by
 * mode (each mode's own plate: StreetMix is 5K STANDARD on both its pages)
 * and by tab (the solo graph's pages; the duo's four are its first four). */
static const char *const kModeTextKey[EZ2_MODE_CV2 + 1] = {
    "5keymix", "rubymix", "streetmix", "stco_7k", "stco_10k", "stco_14k",
    "course_5k", "course_7k", "course_10k", "course_14k", "ez2catch", "scratchmix",
    "cv2mix"
};
static const char *const kTabTextKey[5] = { "light", "standard", "course", "casual", "special" };

/* Mode `m`'s plate line `ab` ('a' the first, 'b' the second), "" none. */
static const char *mode_line(int m, char ab)
{
    char key[48];
    const char *t;

    snprintf(key, sizeof key, "mode.%s.%c", kModeTextKey[m], ab);
    t = ez2_textspec_string(key);
    return t ? t : "";
}

/* The words: {mode.N} (both lines, "10K COURSE"), {mode.N.a} {mode.N.b},
 * {tab.N}; and the shown ones, {mode.name} (.a .b) and {tab}. Without the
 * port's text the names are ez2_mode_name's and the tabs' English. */
static void mode_words(int m, char *out, size_t n, const char **a, const char **b)
{
    *a = mode_line(m, 'a');
    *b = mode_line(m, 'b');
    if (!(*a)[0]) {
        *a = ez2_mode_name((ez2_mode)m);
        *b = "";
    }
    snprintf(out, n, "%s%s%s", *a, (*b)[0] ? " " : "", *b);
}

static const char *tab_word(int t)
{
    static const char *const english[5] = { "LIGHT", "STANDARD", "COURSE", "CASUAL", "SPECIAL" };
    char key[48];
    const char *w;

    snprintf(key, sizeof key, "lift.modeselect_t_cate_%s", kTabTextKey[t]);
    w = ez2_textspec_string(key);
    return w ? w : english[t];
}

static void mode_scene_names(ez2_scene *sc)
{
    char name[24], words[96];
    const char *a, *b;
    int m, t;

    for (m = 0; m <= EZ2_MODE_CV2; m++) {
        mode_words(m, words, sizeof words, &a, &b);
        snprintf(name, sizeof name, "mode.%d", m);
        ez2_scene_word(sc, name, words);
        snprintf(name, sizeof name, "mode.%d.a", m);
        ez2_scene_word(sc, name, a);
        snprintf(name, sizeof name, "mode.%d.b", m);
        ez2_scene_word(sc, name, b);
    }
    for (t = 0; t < 5; t++) {
        snprintf(name, sizeof name, "tab.%d", t);
        ez2_scene_word(sc, name, tab_word(t));
    }
}

static void mode_scene_shown(ez2_scene *sc, int m, int page)
{
    char words[96];
    const char *a, *b;

    mode_words(m, words, sizeof words, &a, &b);
    ez2_scene_word(sc, "mode.name", words);
    ez2_scene_word(sc, "mode.name.a", a);
    ez2_scene_word(sc, "mode.name.b", b);
    ez2_scene_word(sc, "tab", tab_word(page >= 0 && page < 5 ? page : 0));
}

/* The mode's own words on a screen that is not the mode select's (the clip
 * screens, the ranking): {mode.name} (.a .b) and the `{mode}` text, the
 * game's name of the mode. */
void scene_mode_words(ez2_scene *sc, int m)
{
    char words[96];
    const char *a, *b;

    if (!sc || m < 0 || m > EZ2_MODE_CV2)
        return;
    mode_words(m, words, sizeof words, &a, &b);
    ez2_scene_word(sc, "mode.name", words);
    ez2_scene_word(sc, "mode.name.a", a);
    ez2_scene_word(sc, "mode.name.b", b);
    ez2_scene_text(sc, EZS_TEXT_MODE, words);
}

void mode_scene_warm_words(ez2_scene *sc, int m)
{
    /* the one-player graph's first tab holding m */
    static const signed char page_of[EZ2_MODE_CV2 + 1] = { 0, 0, 0, 1, 1, 1, 2, 2, 2, 2, 3, 3, 4 };

    if (m == 0)
        mode_scene_names(sc);
    mode_scene_shown(sc, m, page_of[m]);
}


/* The two-player graph's page ranges (run_mode_select's own comment says
 * why they are not the one-player graph's). */
static const int kPageLo2[4] = { 0, 2, 6, 11 };
static const int kPageHi2[4] = { 2, 3, 7, 11 };

int mode_seats_two(int m)
{
    int p;

    for (p = 0; p < 4; p++)
        if (m >= kPageLo2[p] && m <= kPageHi2[p])
            return 1;
    return 0;
}

int run_mode_select(const char *root, char *mode_out, size_t mode_n,
                           const char *shot, int auto_go)
{
    g_screen = "mode"; trace_screen();
    lights_off();
    const int shot_any = g_screen_want && g_shot_skip > 0;
    char path[2048];
    ez2_bga_video *bg = 0;
    EzSound *bgm = 0, *snd_hidden = 0;
    /* THE FOUR THE SCREEN ACTUALLY USES. The ctor @0x448550 makes eight
       samples and update2 @0x44c860 plays them: select.wav on every wheel
       step, ModeTap_fx.wav on the page cycle, decide.wav on the confirm,
       and timecount.wav once a second over the last ten. The port had only
       the BGM and the hidden-code sting, so nothing a player pressed made
       a sound. */
    EzSound *snd_move = 0, *snd_tap = 0, *snd_decide = 0, *snd_tick = 0;
    int last_tick_secs = -1;
    Fade fd;
    int frames = 0, cur = 0 /* the basic page's own seed: 5KeyMix */;
    menu_scene *msc = 0;                  /* SCENE-RENDERER.md step 4 */
    int msc_cur = -1, msc_go = 0, msc_shown = -1;
    int go = 0, page = 0, warmed = 0, i, j;
    /* State 3 - the confirmed hold - runs INSIDE this loop: the original
     * keeps drawing the backdrop, the prompts and the credit plate under
     * Mode_Intro.str (play5k_hits frame 189: e_scanline, bg_grad, press_s,
     * player_1, fadeblack, the clip, credits_mask/freeplay), so a separate
     * clip screen on black was a different picture. */
    ez2_bga_clip *hold_clip = 0;
    EzSound *hold_voice = 0;
    int holding = 0, hold_frames = 0, hold_len = 0;
    /* THE ART BY ROLE (screens/modeselect.ini, ez2/screenspec.h) - see
     * run_title. The page graph, the wheel and the clock stay here. */
    ez2_screen_spec *spec;
    float plate_x[5][4], plate_y[5][4];
    float grad_x, grad_y, cate_x, cate_y, catem_x, catem_y;
    float tens_x, tens_y, ones_x, ones_y;
    /* The page that is LEAVING: update @0x4491b0 grows its ease by 2.6 a
     * frame (cap 512) and drops its three channels by 0x32 while drawing
     * it at `x - ease` (SCREEN-AUDIT.md 2.11). */
    int prev_page = -1;
    /* The five `CategoryGlow\category_glow_<name>.str` charts (ctor
     * @0x44b8f0:390-396): the current page's runs every frame, looping
     * from frame 0x1e, the previous page's is reset (2.12). The table that
     * names them is placeholder .rdata; the tree's five names are mapped
     * to the pages by the STRIP'S OWN ORDER - LIGHT, STANDARD, COURSE,
     * CASUAL, SPECIAL left to right, which is the order FX1 walks the
     * pages: the basic modes (5K Only, Ruby, Street) are the LIGHT tab and
     * the 5K..14K standard page the STANDARD one. It was the other way
     * round, and FX1 lit STANDARD, then LIGHT, then COURSE - "the order of
     * the tabs is messed up" (the owner, 2026-09-05). */
    static const char *const kGlowName[5] = {
        "Light", "standard", "course", "casual", "special"
    };
    ez2_bga_clip *glow[5] = { 0, 0, 0, 0, 0 };
    int glow_frame = 0;
    EzTexture *plate[5][4];
    EzTexture *bgGrad = 0, *timeFont[10], *cateSpecial = 0, *cateSpecialM = 0;
    ez2_bga_clip *layout = 0, *scanline = 0, *prompt = 0, *seated = 0;
    ez2_bga_clip *seated2 = 0, *prompt_coin = 0;
    /* The slide and the colour ramp, one set per page. */
    float ease[5];
    int c0[5], c1[5], c2[5];
    /* THE PAGE GRAPH - update2 @0x44c860's own walk. FIVE pages, not four:
     * the page-cycle chord runs f9628 0..4 and seeds f18 per page (0 basic,
     * 2 stco, 6 course, 0xa casual - catch is 1P-only, so a 2P build seeds
     * ScratchMix instead - 0xc special), and the wheel steps f18 inside each
     * page's own caps (@0x44c860's arms: stco 2..5, course 6..9, casual
     * 10..11, CV2 alone; 2P halves the first two at 3 and 7). This used to
     * be four pages with basic and stco merged into one 0..5 range, which is
     * why the screen could not lay them out the way the original does. */
    static const int kPageSeed[5] = { 0, 2, 6, 10, 12 };
    static const int kPageLo[5]   = { 0, 2, 6, 10, 12 };
    static const int kPageHi[5]   = { 2, 5, 9, 11, 12 };
    /* TWO PLAYERS IS A DIFFERENT GRAPH, not the same one with a mode
     * greyed out. update2 @0x44c860's page chord caps f9628 at 3 rather
     * than 4 - FOUR pages, no special page at all - and its page-3 arm
     * seeds 0xb, ScratchMix, where a solo cabinet seeds 0xa, EZ2Catch.
     * The per-page wheel arms halve two more ranges: stco stops at 3
     * instead of 5, course at 7 instead of 9, and the casual page is
     * PINNED to 0xb in both directions rather than walking 0xa..0xb.
     * (The port carried all of this in a comment and none of it in
     * code, so a duo session could reach Catch, which is 1P-only, and
     * the CV2 special page.) */
    static const int kPageSeed2[4] = { 0, 2, 6, 11 };
    /* kPageLo2 / kPageHi2: the two-player graph's ranges, at file scope
       for mode_seats_two */
    const int *pgSeed, *pgLo, *pgHi;
    int npages;
    /* WHO MAY JOIN, AND WHERE (the owner, 2026-10-01): player two joins
     * only while the cursor is on a mode two players can play - the
     * two-player graph's ranges above - and stays on it. The original lets
     * a START join on any mode and throws the cursor back to 5KeyMix
     * (modeselectupdate2.cpp:163-183); faithful mode keeps that. */
#define MODE_SEATS_TWO(m) mode_seats_two(m)
#define JOIN_HERE(m) (ez2_faithful() ? (m) <= 6 : MODE_SEATS_TWO(m))
    /* WHERE THE PLATES GO, from ModeSelectDirector::update @0x4491b0
     * (matched, ../../src/modeselectupdate.cpp). The basic, casual and
     * special pages are a vertical STACK at x = ease + 64; stco and course
     * are a horizontal ROW at y = 211 across x = ease + 91/214/337/460.
     * Every one slides in from the right on its page's own ease. */
    static const struct {
        int         count;
        int         mode[4];
        const char *leaf[4];       /* under System\ModeSelect\ModeText */
        float       x[4], y[4];
    } kPages[5] = {
        { 3, { 0, 1, 2 },
          { "basicmode_5KeyMix", "basicmode_RubyMix", "basicmode_StreetMix" },
          {  64.0f,  64.0f,  64.0f }, { 131.0f, 212.0f, 293.0f } },
        { 4, { 2, 3, 4, 5 },
          { "stco_5k", "stco_7k", "stco_10k", "stco_14k" },
          {  91.0f, 214.0f, 337.0f, 460.0f },
          { 211.0f, 211.0f, 211.0f, 211.0f } },
        { 4, { 6, 7, 8, 9 },
          { "course_5k", "course_7k", "course_10k", "course_14k" },
          {  91.0f, 214.0f, 337.0f, 460.0f },
          { 211.0f, 211.0f, 211.0f, 211.0f } },
        { 2, { 10, 11 },
          { "casual_EZ2Catch", "casual_ScratchMix" },
          {  64.0f,  64.0f }, { 161.0f, 242.0f } },
        { 1, { 12 }, { "speicalmode_cv2mix" }, { 64.0f }, { 208.0f } },
    };
    /* THE HIDDEN BUTTON CODES - ModeSelectDirector::m44c690 @0x44c690: a
     * prefix-matched key stream against the three pads at 0x4adde8 - code 0
     * is buttons 6,7,8,9 (it raises the e_rank flag and swaps the secret
     * tables in), code 1 is 6,7,6,7 (the sound only), code 2 is empty. A
     * false start restarts the stream from the key that broke it.
     *
     * CAB INPUTS 6..9 ARE THE EFFECTOR ROW. This used to say the map was
     * unread and put the codes on KEY1..KEY4; src/effectorinput.cpp reads
     * getState(6)/(7)/(8)/(9) as its four buttons, which names them. So the
     * codes are FX1..FX4 and the pads are typed here in cab numbering with
     * the channels derived, rather than renumbered by hand. */
    static const int kCode0[] = { 6, 7, 8, 9, -1 };
    static const int kCode1[] = { 6, 7, 6, 7, -1 };
    const int *codes[2];
    int cmdbuf[20], cmdlen = 0;

    codes[0] = kCode0;
    codes[1] = kCode1;

    spec = (g_mode_spec = screen_spec_reload(g_mode_spec, "modeselect.ini"));
    /* A theme's scene behind the mode select (step 4), in place of the
     * movie, the scanline and the gradient; it hears the selection. */
    msc = menu_skin_open(spec);
    if (msc)
        mode_scene_names(menu_scene_raw(msc));

    if (ez2_vfs_resolve(root, screen_movie_ref(spec, 0, "bg",
                                               "system\\modeselect\\bg\\Modeselect_BG.spv"),
                        path, sizeof path))
        bg = ez2_bga_video_open(path);
    bgm = screen_sound_open(spec, root, 0, "bgm", "system\\modeselect\\Modeselect_BGM.wav");
    lead_clear();
    snd_hidden = screen_sound_open(spec, root, 0, "hidden", "system\\ModeSelect\\hiddencmd.wav");
    /* The screen's own backdrop, in the order update @0x4491b0 draws it:
       the movie, the scanline chart, the gradient, then the layout chart. */
    scanline = screen_clip_open(spec, root, 0, "scanline",
                                "system\\modeselect\\bg\\Scanline.str", 0);
    layout = screen_clip_open(spec, root, 0, "layout",
                              "system\\modeselect\\ModeSelect_Layout.str", 0);
    /* THE PROMPTS, from the block update @0x4491b0 falls into after the
       page arms. The ctor loads eight charts out of System\common and the
       draw picks between them: with ONE player seated and f18 in 0..6 it
       runs the press-start chart for that side when there are enough
       credits (m_24cc = 1PLAYERPressStart.str on getListAF8() == 1, m_26e8
       = 2PLAYER... on 0) and the insert-coin chart when there are not; and
       it runs 1Player.str / 2Player.str for whichever side is seated.
       `getListAF8()` is the SEATED side, so with P1 seated (the port's
       case) the prompt is the invitation to P2 - 2PLAYERPressStart.str, or
       2PLAYERInsertCoin.str while `have < need`. The port used to show the
       1PLAYER chart, which is the P2-seated arm (SCREEN-AUDIT.md 2.1). */
    prompt = screen_clip_open(spec, root, 0, "prompt",
                              "system\\Common\\2PLAYERPressStart.str", 0);
    prompt_coin = screen_clip_open(spec, root, 0, "prompt_coin",
                                   "system\\Common\\2PLAYERInsertCoin.str", 0);
    seated = screen_clip_open(spec, root, 0, "seated_1p",
                              "system\\Common\\1Player.str", 0);
    /* AND THE OTHER SIDE'S. update @0x4491b0's tail runs one per seated
       player - `if (findListA(0)) m_3174.m403940(); if (findListA(1))
       m_3390.m403940();` - m_3174 being 1Player.str and m_3390
       2Player.str. The port opened only the first, so a joined P2 made its
       sound and put nothing on screen. */
    seated2 = screen_clip_open(spec, root, 0, "seated_2p",
                               "system\\Common\\2Player.str", 0);
    for (i = 0; i < 5; i++)
        glow[i] = screen_clip_open(spec, root, 0, "glow",
                                   "system\\ModeSelect\\CategoryGlow\\category_glow_%s.str",
                                   kGlowName[i]);
    bgGrad = screen_texture_open(spec, 0, "bg_grad", "system\\modeselect\\bg\\bg_grad.bmp", 0);
    cateSpecial = screen_texture_open(spec, 0, "cate_special", "system\\Modeselect\\t_cate_special.bmp", 0);
    cateSpecialM = screen_texture_open(spec, 0, "cate_special_m", "system\\Modeselect\\t_cate_special_m.bmp", 0);
    /* The countdown digits - Time_0..9, the ctor's own names. */
    for (i = 0; i < 10; i++) {
        char digit[4];
        snprintf(digit, sizeof digit, "%d", i);
        timeFont[i] = screen_texture_open(spec, 0, "timefont",
                                          "system\\ModeSelect\\TimeFont\\Time_%d.bmp", digit);
    }
    /* THE PLATES, LOADED ONCE. This used to ezTextureLoad and ezTextureFree
       the selected plate on every single frame. The manifest's `plate` role
       is the pattern for all of them and `plate.<leaf>` a plate's own path
       and position; the table above is the code's default for both. */
    for (i = 0; i < 5; i++) {
        ease[i] = 512.0f;
        c0[i] = c1[i] = c2[i] = 0;
        for (j = 0; j < 4; j++) {
            char role[64];
            const char *own;

            plate[i][j] = 0;
            plate_x[i][j] = plate_y[i][j] = 0.0f;
            if (j >= kPages[i].count)
                continue;
            snprintf(role, sizeof role, "plate.%s", kPages[i].leaf[j]);
            (void)own;
            plate[i][j] = screen_texture_open(spec, 0, role,
                                              "system\\ModeSelect\\ModeText\\%s.bmp",
                                              kPages[i].leaf[j]);
            screen_texture_xy(spec, role, kPages[i].x[j], kPages[i].y[j],
                              &plate_x[i][j], &plate_y[i][j]);
        }
    }

    snd_move = screen_sound_open(spec, root, 0, "move", "system\\ModeSelect\\select.wav");
    snd_tap = screen_sound_open(spec, root, 0, "tap", "system\\ModeSelect\\ModeTap_fx.wav");
    snd_decide = screen_sound_open(spec, root, 0, "decide", "system\\ModeSelect\\decide.wav");
    snd_tick = screen_sound_open(spec, root, 0, "tick", "system\\ModeSelect\\timecount.wav");

    if (bgm)
        ezSoundPlay(bgm, 1);

    fade_reset(&fd);
    /* State 0 fades in at +10 a frame (update2 @0x44c860:192), 25 frames;
       state 2 out at -30 (:598), 9 frames. */
    fd.in_frames = 25;
    fd.out_frames = 9;

    while (ezPlatformPump()) {
        EzInputEvent ev[32];
        int nev, k;

        if (frames == 20)               /* settled: the song select, meanwhile */
            warm_song_select(root, 0);
        if (go && !warmed) {            /* and now the mode is known */
            warmed = 1;
            warm_song_select(root, ez2_mode_name((ez2_mode)cur));
        }
        /* f95d8, seeded 0x28 by the ctor, and m44b750 @0x44b750 runs only
           from state 1 - AFTER the fade-in - so the clock starts there
           (SCREEN-AUDIT.md 2.8). Measured: the original shows 39 from frame
           84 of the screen, i.e. the timer's sixtieth tick is in frame 84's
           update, so its first is frame 24's - the fade reaches its cap on
           the 24th step and state 1 ticks that same frame. 25 put the
           port's every second one frame late (play5k_hits, 2026-09-08). */
        int clock = frames - 24 < 0 ? 0 : frames - 24;
        int secs = 40 - clock / 60;

        /* THE POSITIONS, READ EVERY FRAME - a handful of lookups - so the
         * manifest hot reload (screens.c) moves things while the screen is
         * up. The textures' own contents reload through the registry. */
        screen_texture_xy(spec, "bg_grad", 0.0f, 100.0f, &grad_x, &grad_y);
        screen_texture_xy(spec, "cate_special", 471.0f, 403.0f, &cate_x, &cate_y);
        screen_texture_xy(spec, "cate_special_m", 471.0f, 403.0f, &catem_x, &catem_y);
        screen_texture_xy(spec, "timefont_tens", 569.0f, 20.0f, &tens_x, &tens_y);
        screen_texture_xy(spec, "timefont_ones", 591.0f, 20.0f, &ones_x, &ones_y);
        for (i = 0; i < 5; i++)
            for (j = 0; j < kPages[i].count; j++) {
                char role[64];
                snprintf(role, sizeof role, "plate.%s", kPages[i].leaf[j]);
                screen_texture_xy(spec, role, kPages[i].x[j], kPages[i].y[j],
                                  &plate_x[i][j], &plate_y[i][j]);
            }

        lights_frame(EZ2_LIGHTS_MODESELECT, 0);
        if (secs < 0)
            secs = 0;
        /* m44b750 plays the tick on the second's edge: `f95d8 -= 1; if
           (f95d8 <= 0) f95fc = 1; if (f95fc == 0 && f95d8 < 10) play` -
           the confirm latch is raised BEFORE the test, so 9..1 tick and 0
           does not. */
        if (!go && secs > 0 && secs < 10 && secs != last_tick_secs) {
            if (snd_tick) {
                ezSoundStop(snd_tick);
                ezSoundPlay(snd_tick, 0);
            }
            last_tick_secs = secs;
        }
        /* THE THEME'S PACE (the owner, 2026-10-02: the way from the mode
         * select to the song select is the theme's transition and the
         * loading, never a wait the classic screen had): with a theme's
         * way between screens the mode intro's hold is not played - the
         * screen is gone once its fade and the gap's hold are over. */
        if (go && !holding && fade_gone(&fd, frames) && transition_paced())
            break;
        if (go && !holding && fade_gone(&fd, frames) && g_lead.allow && !msc &&
            !ez2_faithful() && cur != (int)EZ2_MODE_CV2 && lead_begin(spec, root, cur)) {
            g_lead.decide = snd_decide;         /* still sounding */
            snd_decide = 0;
            break;
        }
        if (go && !holding && fade_gone(&fd, frames)) {
            /* State 3: the plate hold, drawn over the backdrop state 2
             * faded to (nearly) black. HOW LONG IT LASTS IS MEASURED, NOT
             * THE DECOMP'S PUMP: every original recording holds this state
             * for exactly 421 frames from the frame the digits vanish to
             * the song select's first (201 in CV2) - course5k, play5k,
             * play7k..play14k, catch, ruby, scratch, street, ranking5k and
             * silent3 all agree. That is f9434 counting ONE a tick under
             * the streamed voice (the ranking's 420-tick interlude works
             * the same way, clips.c) to the 0x1a4 / 0xc8 bound and out on
             * the tick after; update2 @0x44c860 is an 80% match and its
             * `+= 0x14` reading would leave in 21 frames. The clip itself
             * is 65 frames (its own header); its last frame holds. */
            hold_clip = mode_hold_open(spec, root, cur, &hold_voice);
            hold_len = cur == (int)EZ2_MODE_CV2 ? 201 : 421;
            if (auto_go && hold_len > 150)
                hold_len = 150;
            if (hold_clip && hold_voice)
                ezSoundPlay(hold_voice, 0);
            else if (hold_voice) {
                ezSoundFree(hold_voice);
                hold_voice = 0;
            }
            holding = 1;
            hold_frames = 0;
        }
        /* The countdown confirms for you - m44b750 sets f95fc and the
           screen decides on whatever f18 is holding, with the DECIDE voice
           (`sndDecide->s4(0)` right after setModeName). */
        if (!go && (secs == 0 || (auto_go && frames >= 30))) {
            go = 1;
            if (snd_decide)
                ezSoundPlay(snd_decide, 0);
            /* State 2 of update2 @0x44c860 stops the BGM on its first
             * tick - the fade toward the confirmed state starts in
             * silence but for the DECIDE voice (the owner, 2026-09-03). */
            if (bgm)
                ezSoundStop(bgm);
            fade_leave(&fd, frames);
        }

        /* One page eases in and ramps up; the rest are parked off-screen
           right with their channels at zero (the ctor's 512 / 0). */
        for (i = 0; i < 5; i++) {
            if (i == page) {
                ease[i] -= ease[i] * 0.16666667f;
                if (ease[i] <= 0.01f)
                    ease[i] = 0.01f;
                c0[i] += 0x14; if (c0[i] > 0xfe) c0[i] = 0xff;
                c1[i] += 0x14; if (c1[i] > 0x45) c1[i] = 0x46;
                c2[i] += 0x14; if (c2[i] > 0xe0) c2[i] = 0xe1;
            } else if (i == prev_page) {
                /* The casual page leaving for the special one leaves on a
                 * COMBINED ease, update @0x4491b0's f9628 == 4 arm:
                 * `f9420[3] = f9420[2] * 1.6 + f9420[3]` - course's ease,
                 * parked at 512 by then, so the casual plates are gone on
                 * the first frame rather than sliding (EZ2DECOMP
                 * modeselectupdate.cpp; the port slid them at 2.6 like
                 * every other page). Every other departure is the 2.6. */
                if (i == 3 && page == 4)
                    ease[i] = ease[2] * 1.6f + ease[i];
                else
                    ease[i] *= 2.6f;
                if (ease[i] >= 512.0f) {
                    ease[i] = 512.0f;
                    prev_page = -1;
                }
                c0[i] -= 0x32; if (c0[i] < 0) c0[i] = 0;
                c1[i] -= 0x32; if (c1[i] < 0) c1[i] = 0;
                c2[i] -= 0x32; if (c2[i] < 0) c2[i] = 0;
            } else {
                ease[i] = 512.0f;
                c0[i] = c1[i] = c2[i] = 0;
            }
        }

        /* The scene hears the selection, compared with last frame's: a
         * changed mode is a move, `go` rising the decide. */
        if (msc) {
            if (msc_cur >= 0 && cur != msc_cur)
                menu_scene_event(msc, EZS_HIT_MENU_MOVE);
            if (go && !msc_go)
                menu_scene_event(msc, EZS_HIT_MENU_DECIDE);
            msc_cur = cur;
            msc_go = go;
            /* 13 entries: 5KeyMix .. CV2Mix (Andromeda is not in the table) */
            menu_scene_menu(msc, cur, EZ2_MODE_CV2 + 1, (float)cur);
            menu_scene_signal(msc, EZS_SIG_MENU_PAGE, (float)page);
            menu_scene_signal(msc, EZS_SIG_MENU_PAGES, (float)(g_p2_join ? 4 : 5));
            menu_scene_signal(msc, EZS_SIG_COUNTDOWN, (float)secs);
            menu_scene_signal(msc, EZS_SIG_SEATED, 1.0f);
            menu_scene_signal(msc, EZS_SIG_P2 + EZS_SIG_SEATED, g_p2_join ? 1.0f : 0.0f);
            /* the invitation to the other side: one seated, modes 0..6 */
            menu_scene_signal(msc, EZS_SIG_JOIN_OPEN, !g_p2_join && JOIN_HERE(cur) ? 1.0f : 0.0f);
            menu_scene_signal(msc, EZS_SIG_LEAVING, holding ? 2.0f : go ? 1.0f : 0.0f);
            menu_scene_signal(msc, EZS_SIG_CREDIT_SHOWN, 1.0f);
            menu_scene_text(msc, EZS_TEXT_MODE, ez2_mode_name((ez2_mode)cur));
            if (cur * 8 + page != msc_shown) {
                mode_scene_shown(menu_scene_raw(msc), cur, page);
                msc_shown = cur * 8 + page;
            }
            menu_scene_signal(msc, EZS_SIG_MODE, (float)cur);
            if (menu_scene_is_skin(msc))
                menu_scene_movie(msc, "movie.bg", bg, frames / 60.0);
            {
                /* THE DECK (the arms below): the turntable moves through
                 * the tab, a white key decides, FX1 turns the tab, the
                 * other START joins; nothing once the mode is decided */
                DeckHints dh;
                int side;

                deck_hints_clear(&dh);
                if (!go && !holding) {
                    for (side = 0; side < (g_p2_join ? 2 : 1); side++) {
                        dh.side[side][DECK_TT] = EZS_ACT_MOVE;
                        dh.side[side][DECK_KEY1] = dh.side[side][DECK_KEY1 + 2] =
                            dh.side[side][DECK_KEY1 + 4] = EZS_ACT_DECIDE;
                    }
                    dh.fx[0] = EZS_ACT_PAGE;
                    if (!g_p2_join && JOIN_HERE(cur) && ez2_credit_enough(&g_credit))
                        dh.side[1][DECK_START] = EZS_ACT_JOIN;
                }
                menu_scene_deck(msc, &dh);
            }
        }
        ezBeginFrame();
        fill_screen(0xff101018);
        if (menu_skin_draw(msc))
            goto mode_skinned;
        if (!menu_scene_draw(msc)) {
            /* The backdrop, and only the backdrop, takes the canvas. */
            ezPushAnchor(g_bg_anchor);
            if (bg)
                ez2_bga_video_draw(bg, frames / 60.0);
            if (scanline && ez2_bga_clip_frames(scanline) > 0)
                ez2_bga_clip_draw(scanline,
                                  frames % ez2_bga_clip_period(scanline));
            ezPopAnchor();
            if (bgGrad) {
                ezSetBlend(9, 6);
                /* The shade is 640 of a picture 1024 wide, the same all the
                 * way across and white (nothing, under this blend) past it:
                 * a wide canvas takes a column of it from edge to edge. */
                int cw = 640, ch = 480, gw = 0, gh = 0;

                ezGetCanvas(&cw, &ch);
                ezTextureSize(bgGrad, &gw, &gh);
                if (cw > 640 && gw > 640) {
                    float gut = (float)(cw - 640) / 2.0f + 1.0f;
                    float col[4] = { 320.0f / (float)gw, 0.0f, 0.0f, 1.0f };
                    float l = grad_x - gut, r = grad_x + 640.0f + gut;
                    float b = grad_y + (float)gh;
                    float q[8] = { l, grad_y, r, grad_y, r, b, l, b };

                    ezBindTexture(0, bgGrad);
                    ezDrawQuad(q, col, 0x96969696);
                    ezBindTexture(0, 0);
                } else {
                    draw_texture(bgGrad, grad_x, grad_y, 0.0f, 0.0f, 0x96969696);
                }
                ezSetBlend(5, 6);
            }
        }
        if (!holding) {
        if (layout && ez2_bga_clip_frames(layout) > 0)
            ez2_bga_clip_draw(layout, frames % ez2_bga_clip_period(layout));

        /* THE PAGE'S PLATES, all of them, on the page's own slide. The
         * selected one takes the ramp's full triple and the rest take its
         * first channel in all four - update @0x4491b0 builds the word as
         * `c = r; c = c<<8|g; c = c<<8|b; c = c<<8|r` for the selection and
         * `r` four times for everything else, so the pick reads as a tint
         * against white rather than as a highlight. Additive, as there. */
        if (glow[page] && ez2_bga_clip_frames(glow[page]) > 0) {
            int gn = ez2_bga_clip_frames(glow[page]);

            if (glow_frame >= gn)
                glow_frame = (gn > 0x1e) ? 0x1e : 0;
            ez2_bga_clip_draw(glow[page], glow_frame);
            glow_frame++;
        }
        ezSetBlend(2, 2);
        if (prev_page >= 0 && prev_page != page) {
            for (i = 0; i < kPages[prev_page].count; i++) {
                unsigned int col = ((unsigned int)c0[prev_page] << 24) |
                                   ((unsigned int)c0[prev_page] << 16) |
                                   ((unsigned int)c0[prev_page] <<  8) |
                                    (unsigned int)c0[prev_page];

                float y = plate_y[prev_page][i];

                if (plate[prev_page][i] == 0 ||
                    (g_p2_join && kPages[prev_page].mode[i] == 10))
                    continue;
                /* TWO PLAYERS: SCRATCH LEAVES ALONE, FROM ANOTHER ROW.
                 * update @0x4491b0's departing casual blocks are an
                 * if/else on countListA() == 2 - one player draws catch
                 * at 161 and scratch at 242, two players draw scratch
                 * ALONE, at 161 in the f9628 == 4 arm and at 131 in the
                 * return-to-basic one (the original pushes 161.0 /
                 * 131.0; EZ2DECOMP f91367b). The port drew it at its
                 * own 242. Only the basic page follows casual in a duo
                 * session (no special page), so this is the 131. A
                 * theme that moved the plate moves the row with it. */
                if (g_p2_join && prev_page == 3 && kPages[3].mode[i] == 11)
                    y += (page == 4 ? 161.0f : 131.0f) - kPages[3].y[i];
                draw_texture(plate[prev_page][i],
                             plate_x[prev_page][i] - ease[prev_page],
                             y, 0.0f, 0.0f, col);
            }
        }
        for (i = 0; i < kPages[page].count; i++) {
            unsigned int col;

            if (plate[page][i] == 0)
                continue;
            /* CATCH'S PLATE DOES NOT DRAW FOR TWO PLAYERS. update
             * @0x4491b0's casual arm: with f18 == 11 and countListA() == 2
             * only the ScratchMix plate is blitted, carrying the full
             * highlight - Catch is 1P-only and is simply absent, not
             * greyed. (The f18 == 10 arm draws both, and a duo session
             * cannot reach f18 == 10 at all now.) */
            if (g_p2_join && kPages[page].mode[i] == 10)
                continue;
            if (kPages[page].mode[i] == cur)
                col = ((unsigned int)c0[page] << 24) |
                      ((unsigned int)c1[page] << 16) |
                      ((unsigned int)c2[page] <<  8) |
                       (unsigned int)c0[page];
            else
                col = ((unsigned int)c0[page] << 24) |
                      ((unsigned int)c0[page] << 16) |
                      ((unsigned int)c0[page] <<  8) |
                       (unsigned int)c0[page];
            draw_texture(plate[page][i], ease[page] + plate_x[page][i],
                         plate_y[page][i], 0.0f, 0.0f, col);
        }
        /* The special page's category header, where update @0x4491b0
         * draws it (../../src/modeselectupdate.cpp:52): the _m mask first
         * under DESTCOLOR / INVSRCALPHA, white - it darkens the backdrop
         * to the text's shape - then the plate additive at 0x66. The port
         * drew the plate alone, so the header sat on the raw backdrop. */
        if (page == 4 && cateSpecial) {
            if (cateSpecialM) {
                ezSetBlend(9, 6);
                draw_texture(cateSpecialM, catem_x, catem_y, 0.0f, 0.0f,
                             0xffffffff);
                ezSetBlend(2, 2);
            }
            draw_texture(cateSpecial, cate_x, cate_y, 0.0f, 0.0f, 0x66666666);
        }
        /* The countdown, top right - update's own coordinates and size.
         * The original's digit quads start on column 568 (the drawRect
         * family's whole-pixel vertex, x - 1 of 569); this draw's texture
         * family sits one pixel left at 568, so the x is 569/591 - measured
         * 2026-09-08 (tools/oracle: the port's digits one column left of
         * the original's on every mode-select frame). */
        if (timeFont[secs / 10 % 10])
            draw_texture(timeFont[secs / 10 % 10], tens_x, tens_y, 32.0f,
                         32.0f, 0xffffffff);
        if (timeFont[secs % 10])
            draw_texture(timeFont[secs % 10], ones_x, ones_y, 32.0f, 32.0f,
                         0xffffffff);
        ezSetBlend(5, 6);
        }   /* !holding: state 3 draws none of the layout, plates or digits */

        /* The press-start prompt is gated on the mode - modes 0..6 only,
           which is where the original tests `f18 >= 0 && f18 <= 6`. */
        /* `countListA() == 1` on the prompt's arm: it is the invitation to
           the OTHER side, so it goes once both are in. */
        if (!g_p2_join && JOIN_HERE(cur)) {
            ez2_bga_clip *pr = ez2_credit_enough(&g_credit) ? prompt
                                                             : prompt_coin;

            if (pr && ez2_bga_clip_frames(pr) > 0)
                ez2_bga_clip_draw(pr, frames % ez2_bga_clip_period(pr));
        }
        if (!cards_seat_draw(0, 0) && seated && ez2_bga_clip_frames(seated) > 0)
            ez2_bga_clip_draw(seated, frames % ez2_bga_clip_period(seated));
        if (g_p2_join && !cards_seat_draw(1, 0) && seated2 && ez2_bga_clip_frames(seated2) > 0)
            ez2_bga_clip_draw(seated2, frames % ez2_bga_clip_period(seated2));

        /* The port's key hint used to live here. It sits exactly where
           1Player.str puts PLAYER 1, and now that the screen draws its own
           prompt art the hint is the thing that does not belong. The keys
           are in the readme and in tools/ez2port.sh's header. */
        /* THE FADE, AS THE ORIGINAL DRAWS IT. f95e8 starts at 10 and state
         * 0 adds 10 before the draw, so the first frame is lit at 20 (not
         * black); state 2 takes 30 a frame and floors at 1, which is what
         * state 3 keeps drawing. It is drawn TWICE a frame in states 0..2
         * (fadeblack after player_1 and again after the notice, both at the
         * same level - play5k_hits frame 0) and once in state 3, and the
         * credit plate is drawn AFTER it, unfaded, on every frame. */
        {
            int lv = mode_fade_level(&fd, frames);
            draw_fade(lv);
            if (!holding)
                draw_fade(lv);
        }
        if (holding && hold_clip) {
            int hn = ez2_bga_clip_frames(hold_clip);

            if (hn > 0)
                ez2_bga_clip_draw(hold_clip, hold_frames < hn ? hold_frames : hn - 1);
        }
        credit_plate_draw(root);
        if (0) {
mode_skinned:
            /* A skin's screen fades as the classic one does (the flow's
             * timing, not art): once, over the whole picture. In the mode
             * intro's hold (no theme transition) it stays faded out under
             * the intro's clip, as the classic screen does - it used to
             * come back lit for the 421 frames. */
            int lv = mode_fade_level(&fd, frames);
            draw_fade(lv);
            if (holding && hold_clip) {
                int hn = ez2_bga_clip_frames(hold_clip);

                if (hn > 0)
                    ez2_bga_clip_draw(hold_clip, hold_frames < hn ? hold_frames : hn - 1);
            }
        }
        ezEndFrame();
        /* frame 25; with --screen mode --shot-skip N, frame N (a scripted
         * run's page turns are on screen by then) */
        if (frames == 25 || shot_any)
            take_shot(shot);
        ezPresent();
        frames++;
        if (holding) {
            hold_frames++;
            if (hold_frames >= hold_len)
                break;
            /* No input is read in state 3. */
            menu_events(ev, 32, TT_MODE_SELECT);
            /* AND STATE 3 IS PACED LIKE EVERY OTHER FRAME. This `continue`
             * used to jump the loop's own frame_pace() at the bottom, so
             * the 421-frame hold ran at the SCREEN's rate rather than the
             * game's 60 - about 1.8 s on a 240 Hz panel, which is what made
             * the step into song select look abnormally fast (and cut the
             * mode's voice off mid-word). core.c's pacer note applies here
             * too: the swap paces to the screen, this paces to the game. */
            frame_pace();
            continue;
        }

        nev = menu_events(ev, 32, TT_MODE_SELECT);
        for (k = 0; k < nev; k++) {
            if (!ev[k].down || go)
                continue;
            /* The code pad rides every key press: KEY1..KEY7 feed the
             * stream as cab codes 6..12 (m44c690's matcher, transcribed -
             * any prefix keeps the stream, a full match at the terminator
             * fires - every time - no prefix restarts from this key alone). */
            /* clearCommand @0x44c7f0 walks g_modeSelectKeys = {10..14,
             * 18..22, 6..9}: the white keys feed the stream too, and since
             * the pads hold only effector codes a white key breaks it
             * (SCREEN-AUDIT.md 2.14). */
            if ((ev[k].channel >= EZ_IN_EFFECT1 &&
                 ev[k].channel <= EZ_IN_EFFECT4) ||
                (ev[k].channel >= EZ_IN_KEY1 && ev[k].channel <= EZ_IN_KEY5) ||
                (ev[k].channel >= EZ_IN_P2_KEY1 &&
                 ev[k].channel <= EZ_IN_P2_KEY5)) {
                int code = ev[k].channel <= EZ_IN_KEY5
                               ? 10 + (ev[k].channel - EZ_IN_KEY1)
                           : ev[k].channel >= EZ_IN_P2_KEY1
                               ? 18 + (ev[k].channel - EZ_IN_P2_KEY1)
                               : 6 + (ev[k].channel - EZ_IN_EFFECT1);
                int keep = 0, ci2, m;

                if (cmdlen < 20)
                    cmdbuf[cmdlen++] = code;
                for (ci2 = 0; ci2 < 2; ci2++) {
                    int pre = 1;

                    for (m = 0; m < cmdlen; m++)
                        if (codes[ci2][m] != cmdbuf[m]) {
                            pre = 0;
                            break;
                        }
                    if (pre) {
                        keep = 1;
                        /* m44c690 tests `cmdDone[i] == 0`, but nothing
                         * in the binary ever writes it (its one access is
                         * the read at 0x44c723), so a code entered again
                         * fires again - the port latched it. */
                        if (codes[ci2][cmdlen] == -1) {
                            if (snd_hidden) {
                                ezSoundStop(snd_hidden);
                                ezSoundPlay(snd_hidden, 0);
                            }
                            if (ci2 == 0)
                                ez2_ranking_set_alt(1);
                            menu_scene_event(msc, EZS_HIT_SECRET);
                        }
                    }
                }
                if (!keep) {
                    cmdbuf[0] = code;
                    cmdlen = 1;
                }
            }
            /* Which graph is live follows countListA() every frame, the
             * way the original re-tests it in each arm - a START join
             * mid-screen switches it, and the page reset that join does
             * lands the cursor back on a legal mode. */
            if (g_p2_join) {
                pgSeed = kPageSeed2; pgLo = kPageLo2; pgHi = kPageHi2;
                npages = 4;
            } else {
                pgSeed = kPageSeed; pgLo = kPageLo; pgHi = kPageHi;
                npages = 5;
            }
            if (page >= npages)
                page = 0;
            /* EITHER PANEL DRIVES THE WHEEL once both seats are taken - the
             * cursor f18 is one value and all four of update2's step blocks
             * write it (core.c). Read AFTER the code pad above, which wants
             * 2P's keys under their own cab codes 18..22. */
            switch (menu_channel(ev[k].channel, g_p2_join)) {
            case EZ_IN_EFFECT1:
                /* THE PAGE CYCLE IS FX1. update2 @0x44c860 spells the chord
                   `getState(6) == 2` with neither join key (4, 1P start, and
                   5, 2P start) down or held - cab input 6, which
                   src/effectorinput.cpp names as the first effector button.
                   The port had it on the pedal, which is not a thing the
                   cabinet's mode select reads at all. */
                /* `getState(4) != 2/3 && getState(5) != 2/3`: the chord is
                 * refused while either START is down (2.15). */
                if (ezInputDown(EZ_IN_START) || ezInputDown(EZ_IN_P2_START))
                    break;
                prev_page = page;
                glow_frame = 0;
                page = (page + 1) % npages;
                cur = pgSeed[page];
                if (snd_tap) {
                    ezSoundStop(snd_tap);
                    ezSoundPlay(snd_tap, 0);
                }
                break;
            /* THE WHEEL CLAMPS; IT DOES NOT WRAP. Every arm of update2
             * @0x44c860's per-page walk is a bounded step written twice -
             * `if (f18 < hi) f18 += 1; if (f18 >= hi) f18 = hi;` going up
             * and the mirror going down - in the held-repeat block and in
             * all four edge blocks alike. The port wrapped, so scrolling
             * up off StreetMix rolled round to 5KeyMix, which the cabinet
             * will not do. */
            /* AND THE BLIP IS THE SELECTION'S, NOT THE DIAL'S. update2
             * @0x44c860 sounds sndSelect only under `if (f18 != f1c)`
             * after the walk - a step clamped at the page's end changes
             * nothing and is silent. The port sounded every swipe, so
             * turning past the top or bottom entry kept blipping (the
             * owner, cabinet 2026-09-12). */
            case EZ_IN_SCRATCH_UP:
                if (cur < pgHi[page]) {
                    cur++;
                    if (cur > pgHi[page])
                        cur = pgHi[page];
                    if (snd_move) {
                        ezSoundStop(snd_move);
                        ezSoundPlay(snd_move, 0);
                    }
                }
                break;
            case EZ_IN_SCRATCH_DOWN:
                if (cur > pgLo[page]) {
                    cur--;
                    if (cur < pgLo[page])
                        cur = pgLo[page];
                    if (snd_move) {
                        ezSoundStop(snd_move);
                        ezSoundPlay(snd_move, 0);
                    }
                }
                break;
            /* THE WHITE KEYS CONFIRM, not START. update2 @0x44c860:
             * `getState(0xa) || getState(0xc) || getState(0xe)` sounds
             * sndDecide and sets f95e4 = 2, which is the decide. B1/B3/B5,
             * the same three that run the song select's flow. */
            case EZ_IN_KEY1: case EZ_IN_KEY3: case EZ_IN_KEY5:
                go = 1;
                if (snd_decide)
                    ezSoundPlay(snd_decide, 0);
                if (bgm)                 /* state 2's first tick, as above */
                    ezSoundStop(bgm);
                fade_leave(&fd, frames);
                break;
            /* AND START IS THE JOIN - OF A FREE SIDE, ON A CREDIT. update2
             * @0x44c860's join block honours a START only when that side is
             * free (`getListAF8() == 1 && countListA() == 1`, or nobody
             * seated) and m44b290 @0x44b290 seats it only if consume()
             * @0x418890 says yes; only then `f9628 = 0; f18 = 0`. P1 is
             * seated here, so P1's START does nothing, and P2's joins once
             * and resets the wheel. The port used to reset the wheel on
             * every START of either side (SCREEN-AUDIT.md 2.6). The join
             * plays no sound itself; the wheel's own blip fires from the
             * cursor change. */
            case EZ_IN_P2_START:
                if (g_p2_join || (!ez2_faithful() && !MODE_SEATS_TWO(cur)) ||
                    !ez2_credit_consume(&g_credit))
                    break;
                g_p2_join = 1;
                /* Both seats taken: no more bank swap (the title's join
                 * carries the same note). */
                g_seat = 0;
                ezInputSeat(0);
                ezInputSolo(EZ_SOLO_OFF);   /* and both panels are someone's */
                prev_page = page;
                glow_frame = 0;
                if (ez2_faithful()) {
                    page = 0;
                    cur = kPageSeed[0];   /* page 0 seeds 0 on both graphs */
                } else {
                    /* the mode stays; the page is its own on the two-player
                     * graph (Street sits on both the first two: the first) */
                    for (page = 0; page < 3 && !(cur >= kPageLo2[page] &&
                                                 cur <= kPageHi2[page]); page++)
                        ;
                }
                if (snd_move) {
                    ezSoundStop(snd_move);
                    ezSoundPlay(snd_move, 0);
                }
                break;
            case EZ_IN_START:
                break;
            default:
                break;
            }
        }
        frame_pace();
    }
    lights_off();
    if (bgm) {
        ezSoundStop(bgm);
        ezSoundFree(bgm);
    }
    if (snd_hidden) { ezSoundStop(snd_hidden); ezSoundFree(snd_hidden); }
    if (snd_move)   { ezSoundStop(snd_move);   ezSoundFree(snd_move); }
    if (snd_tap)    { ezSoundStop(snd_tap);    ezSoundFree(snd_tap); }
    if (snd_decide) { ezSoundStop(snd_decide); ezSoundFree(snd_decide); }
    if (snd_tick)   { ezSoundStop(snd_tick);   ezSoundFree(snd_tick); }

    menu_scene_close(msc);
    ez2_bga_clip_free(hold_clip);
    if (hold_voice) { ezSoundStop(hold_voice); ezSoundFree(hold_voice); }
    ez2_bga_video_free(bg);
    ez2_bga_clip_free(scanline);
    ez2_bga_clip_free(layout);
    ez2_bga_clip_free(prompt);
    ez2_bga_clip_free(prompt_coin);
    for (i = 0; i < 5; i++)
        ez2_bga_clip_free(glow[i]);
    ez2_bga_clip_free(seated);
    ez2_bga_clip_free(seated2);
    if (bgGrad) ezTextureFree(bgGrad);
    if (cateSpecial) ezTextureFree(cateSpecial);
    if (cateSpecialM) ezTextureFree(cateSpecialM);
    for (i = 0; i < 10; i++)
        if (timeFont[i]) ezTextureFree(timeFont[i]);
    for (i = 0; i < 5; i++)
        for (j = 0; j < 4; j++)
            if (plate[i][j]) ezTextureFree(plate[i][j]);
    if (go)
        snprintf(mode_out, mode_n, "%s", ez2_mode_name((ez2_mode)cur));
    return go && ezPlatformPump();
}

/* THE GAME OVER: the gameover directory's own clip and sound, played as-is. */
/* Obj40C180::anyPlayHeld @0x4188c0: a press on any of the two banks' play
 * controls (cabinet slots 0x0a..0x19: keys, scratch, pedal, both sides) or
 * slot 0. Not the STARTs, not the effectors. */
int any_play_key(const EzInputEvent *ev)
{
    int ch = ev->channel;

    if (!ev->down)
        return 0;
    return (ch >= EZ_IN_KEY1 && ch <= EZ_IN_PEDAL) ||
           (ch >= EZ_IN_P2_KEY1 && ch <= EZ_IN_P2_PEDAL);
}

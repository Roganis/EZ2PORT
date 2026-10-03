/* ez2play/clips.c - the clip screens - mode intro, interlude, eyecatch, warnings.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 */
#include "ez2play.h"


/* ---- the flavour screens: full-screen .str clips -------------------------
 *
 * Play one clip at its own 60 Hz until it ends, START skips it. Returns 0
 * only when the window closed. The optional sound is the clip's own (.ssf
 * beside it, or the sample the matched ctor names). */
/* `credit_root`, when given, is the game tree and the screen carries the
 * credit overlay. It is NOT universal: the original gives each screen its own
 * ShowCredit and the flavour screens differ. Measured - the mode intro draws
 * credits_mask + freeplay at (191,439) on all 460 of its frames and so does
 * the ranking's interlude, while the health warning is pixel-identical with
 * ONE draw and the select's exit eyecatch has two. The port drew none of
 * them, which is the whole of the mode intro's 66.6%: three draws a frame on
 * the original against one on the port. */
int run_clip_screen(ez2_bga_clip *clip, const char *sound_path,
                           int hold, int skippable,
                           int frame_limit, const char *shot,
                           const char *credit_root)
{
    g_screen = "clip"; trace_screen();
    int frames = 0, total = ez2_bga_clip_frames(clip);
    /* `hold`: the screen lasts at least this many frames, the clip's last
     * frame HELD once it is done (DrawModeIntroDirector::update @0x46a200
     * re-seeks to f8 - 1; RankingDirector's states 5/6 count 420 ticks of
     * ModeIntro.wav). `skippable`: whether START ends it - neither of those
     * two reads any input. */
    int end = total;

    if (hold > end)
        end = hold;
    /* The screen's own last frame - the clip's end or the test bound,
     * whichever comes first - which is where the screenshot belongs. */
    int last = total;
    EzSound *snd = sound_path ? ezSoundLoad(sound_path) : 0;

    if (frame_limit >= 0 && (last <= 0 || frame_limit < last))
        last = frame_limit;
    /* ONCE, NOT LOOPED. createSample's second argument - the 1 on
       gameover.wav (src/directors.cpp:853) and ModeIntro.wav
       (src/modeselectctor.cpp, src/rankingctor.cpp:227) - is the STREAMED
       flag (bit 0 of KSample +0x04, src/ksoundds.cpp), not a loop flag.
       KSample::v4 @0x40d640 passes DSBPLAY_LOOPING only when play(1) asks
       or the sample is streamed - and a streamed sample's ring keeps
       "playing" silence past the end of the file (m40d700's fill), which is
       how the ranking's 420-tick interlude counts out under a 4.64 s voice:
       `f109d9c++ while playing()` (rankingtick.cpp, state 5). The voice
       sounds once. This screen used to loop it, and the owner heard
       ModeIntro start again under the held plate (2026-09-03). */
    if (snd)
        ezSoundPlay(snd, 0);

    while (ezPlatformPump()) {
        EzInputEvent ev[32];
        int nev, i, skip = 0;

        if (frame_limit >= 0 && frames >= frame_limit)
            break;
        if (end > 0 && frames >= end)
            break;

        ezBeginFrame();
        fill_screen(0xff000000);
        ez2_bga_clip_draw(clip, (total > 0 && frames >= total) ? total - 1
                                                                : frames);
        if (credit_root)
            credit_plate_draw(credit_root);
        ezEndFrame();
        if (last > 0 && frames == last - 1)
            take_shot(shot);
        ezPresent();
        frames++;

        nev = menu_events(ev, 32, TT_NONE);
        for (i = 0; i < nev; i++)
            if (skippable && ev[i].down && ev[i].channel == EZ_IN_START)
                skip = 1;
        if (skip)
            break;
        frame_pace();                   /* the clip's own frame rate */
    }
    if (snd) {
        ezSoundStop(snd);
        ezSoundFree(snd);
    }
    return ezPlatformPump();
}

/* A MODE IN/OUT CLIP, straight from the matched ctor @0x46a260: the clip
 * with the mode's OWN text plate stored into layers 4 (mask) and 5 (plate),
 * slot 0 - modetext%02d(_m), numbered from 1 by the game's mode index,
 * which the port's ez2_mode enum matches with no translation. Mode_Intro
 * and Mode_Outro share the shape; the ctor's sample is the intro's only.
 * A missing clip skips the screen and says so - the session step still
 * completes. */
static int run_mode_clip(const char *root, const char *mode_name,
                         const char *str_ref, const char *snd_path,
                         int hold, int skippable,
                         int frame_limit, const char *shot, int credit)
{
    char path[2048], img[2048];
    ez2_bga_clip *clip;
    ez2_mode m = ez2_mode_from_name(mode_name);
    int rc;

    if (!ez2_vfs_resolve(root, str_ref, path, sizeof path) ||
        (clip = ez2_bga_clip_open(path)) == 0) {
        printf("(%s: clip missing - skipped)\n", str_ref);
        return 1;
    }

    if ((int)m >= 0 && (int)m < 12) {
        /* The paths go game-relative straight to set_texture: its
         * ezTextureLoad resolves case AND the .bmp->.abm fallback, which
         * ez2_vfs_resolve cannot - the ctor asks for .bmp and the tree
         * ships .abm, exactly the Block 4 lesson. */
        snprintf(img, sizeof img,
                 "system\\modeselect\\VF_ModeInOut\\modetext%02d_m.bmp",
                 (int)m + 1);
        ez2_bga_clip_set_texture(clip, 4, 0, img);
        snprintf(img, sizeof img,
                 "system\\modeselect\\VF_ModeInOut\\modetext%02d.bmp",
                 (int)m + 1);
        ez2_bga_clip_set_texture(clip, 5, 0, img);
    }

    rc = run_clip_screen(clip, snd_path, hold, skippable, frame_limit, shot,
                         credit ? root : 0);
    ez2_bga_clip_free(clip);
    return rc;
}

/* CV2MIX HAS NO MODE INTRO. `EZ2AC::runCv2Mix` @0x417a30
 * (../../src/runcv2mix.cpp) flags CV2, sets the mode name, loads the song
 * table and goes STRAIGHT to runSongSelect - it never calls runModeIntro,
 * where every other runner does (../../src/moderunner.cpp:894 and 1025,
 * ../../src/runspacemix.cpp:99).
 *
 * The port ran it for every mode, and what it drew was wrong twice over. The
 * plate comes from `modetext%02d.bmp` and only TWELVE ship (01..12) for
 * thirteen modes, so CV2 asked for a thirteenth, got nothing, and the clip
 * kept whatever cell 5 already held - which is why it looked like 5K ONLY's
 * screen. The original has its own version of that off-by-one, incidentally:
 * ModeSelectDirector's ctor @0x448550 fills `modeText[12]` in a `for (i = 0;
 * i < 12; i++)` and update2 indexes it `modeText[g_modeIndex]`, so mode 12
 * reads one past the end - straight into `modeTextM[0]`, the 5K ONLY MASK,
 * since the two arrays abut at 0x9528/0x9558 (../../include/modeselect.h).
 * Neither is worth reproducing when the screen does not run at all. */
static int mode_has_intro(const char *mode_name)
{
    return ez2_mode_from_name(mode_name) != EZ2_MODE_CV2;
}

int run_mode_intro(const char *root, const char *mode_name,
                          int frame_limit, const char *shot)
{
    if (!mode_has_intro(mode_name) || screen_paced_out("modeintro.ini"))
        return 1;
    {
        int mrc = run_screen_spec(root, mode_name, "modeintro.ini", frame_limit, shot);
        if (mrc >= 0)
            return mrc;
    }
    /* Named for the screen oracle: the original runs this as its own
     * screen (DrawModeIntro, vftable 0x48d444), and the clip helper below
     * would otherwise call it "clip", which the oracle does not count. */
    g_screen = "modeintro"; trace_screen();

    char snd[2048];

    /* The ctor names ModeIntro.wav; the tree ships ModeIntro.ssf. */
    if (!ez2_vfs_resolve(root, "system\\modeselect\\ModeIntro.wav",
                         snd, sizeof snd) &&
        !ez2_vfs_resolve(root, "system\\modeselect\\ModeIntro.ssf",
                         snd, sizeof snd))
        snd[0] = 0;
    /* DrawModeIntroDirector::update2 @0x46a1a0: `if (chart done && f230 >=
     * 0x1cc) notify(0)`, f230 counting ticks while the looped sample plays -
     * 460 ticks, the last frame held (update @0x46a200 re-seeks to f8 - 1),
     * no input read (SCREEN-AUDIT.md 2.3). */
    return run_mode_clip(root, mode_name,
                         "system\\modeselect\\VF_ModeInout\\Mode_Intro.str",
                         snd[0] ? snd : 0, 460, 0, frame_limit, shot, 1);
}

/* THE RANKING'S INTERLUDE - RankingDirector states 5/6 (rankingtick.cpp:
 * 216-234, rankingupdate.cpp:290-315): once the name entry is done, or
 * skipped, and the stage is not the last (`g_elemCount < 2`) and this is
 * not CV2, the director blacks the frame, draws Mode_Intro.str with the
 * mode's plate in cells 4/5 (rankingctor.cpp:225-243 builds it exactly as
 * DrawModeIntro does) and plays ModeIntro.wav, for 420 ticks, reading no
 * input. The same assets as the mode intro, held. */
int run_mode_interlude(const char *root, const char *mode_name,
                              int frame_limit, const char *shot)
{
    char snd[2048];
    int mrc;

    if (screen_paced_out("interlude.ini"))
        return 1;
    mrc = run_screen_spec(root, mode_name, "interlude.ini", frame_limit, shot);

    if (mrc >= 0)
        return mrc;

    if (!ez2_vfs_resolve(root, "system\\modeselect\\ModeIntro.wav",
                         snd, sizeof snd) &&
        !ez2_vfs_resolve(root, "system\\modeselect\\ModeIntro.ssf",
                         snd, sizeof snd))
        snd[0] = 0;
    return run_mode_clip(root, mode_name,
                         "system\\modeselect\\VF_ModeInout\\Mode_Intro.str",
                         snd[0] ? snd : 0, 420, 0, frame_limit, shot, 1);
}

/* THE IN-GAME COURSE WHEEL - a pool course's between-stage pick, on
 * InGameSongSelect's own ellipse (m425b40 @0x425b40, read in
 * src/ingamewheel.cpp): entries 100 apart on a count*100 ring, culled
 * outside +-450, the y from sin(pos*0.8) and the x from cos(|pos|*0.6),
 * both scaled -250 and biased 240, shrinking 128 - |pos|/2 to a floor of
 * ten and dimming past a hundred - and the scroll eased a third of the
 * ring-shortest way, the same ease the name-entry wheel cites as "the
 * in-game wheel's". The 1P field base (the original's f4c) is taken as a
 * fixed 40 until the skin exposes its own. Runs only interactively - the
 * scripted path keeps its seeded pre-draw. */
/* THE RADIO COURSE'S EYECATCH - EZ2AC::crossFade @0x415200 (src/moderunner.
 * cpp:552), which runRadioMix @0x416d60 and its three twins call before
 * every stage but the first (`if (stage >= 1) crossFade(eyecatch, mask,
 * plate, 10)`): the channel's `Channel_Eyecatch\<family>\<channel>.bmp`
 * additively at (0,0), `common\Stage_Mask.bmp` with blend (9,6) at (-2,-2),
 * `common\Stage_<n>.bmp` additively at (-2,-2), under a fade that steps
 * `setFade(level)` from 0 to 255 by ten - twenty-six frames, no input,
 * then straight into the main game. The runner never re-selects between
 * stages: the song select runs ONCE before its loop, and the wheel the
 * port used to show here was borrowed from InGameSongSelect, an in-game
 * overlay that every shipped .gds leaves at Use=0 (SCREEN-AUDIT.md 4.1). */
int run_eyecatch(const char *root, const char *mode_name,
                        const char *channel, int stage_no,
                        int frame_limit, const char *shot)
{
    /* THIS IS THE SONG SELECT'S OWN TAIL, not a screen: update2 @0x446540's
     * phase 7 loads the channel's eyecatch and the stage plates at the end
     * of the wheel's fade, phase 8 lifts the fade 10 a tick from 1 to 255
     * over them, and phase 9 holds 60 ticks before handing over (measured
     * on course5k: select frames 651..737, the picture 1024x512 opaque at
     * 0,0, Stage_Mask 9/6 and Stage_N 2/2 at 0,0). Named `clip` so the
     * oracle folds it into the select it belongs to. */
    g_screen = "clip"; trace_screen();
    const char *fam = radio_family(ez2_mode_from_name(mode_name));
    char rel[300];
    EzTexture *pic = 0, *mask = 0, *plate = 0;
    EzTexture *disc = 0, *info = 0, *tag = 0;
    menu_scene *msc = 0;
    int level, frames = 0, in;

    (void)root;
    if (!fam)
        return 1;
    snprintf(rel, sizeof rel, "system\\Channel_Eyecatch\\%s\\%s.bmp", fam,
             channel);
    pic = ezTextureLoad(rel);
    mask = ezTextureLoad("system\\Channel_Eyecatch\\common\\Stage_Mask.bmp");
    snprintf(rel, sizeof rel, "system\\Channel_Eyecatch\\common\\Stage_%d.bmp",
             stage_no);
    plate = ezTextureLoad(rel);

    /* A theme's channel select skin draws its eyecatch page too (Menu page
     * 2): the channel's eyecatch, disc, panel and tag, and the stage. */
    msc = channel_skin_open(mode_name);
    if (msc) {
        snprintf(rel, sizeof rel, "system\\Channel_Disc\\%s\\%s.bmp", fam, channel);
        disc = ezTextureLoad(rel);
        snprintf(rel, sizeof rel, "system\\Channel_info\\%s\\%s.bmp", fam, channel);
        info = ezTextureLoad(rel);
        snprintf(rel, sizeof rel, "system\\Channel_Tag\\%s\\%s.bmp", fam, channel);
        tag = ezTextureLoad(rel);
    }

    level = 1;                                  /* f_bfdb8 = 1 at phase 7's end */
    /* 26 ticks of fade-in, or a theme's way between screens' (transition.c) */
    in = transition_frames(0, 26);
    for (frames = 0; frames < in + 60 + 1 && ezPlatformPump(); frames++) {
        if (frame_limit >= 0 && frames >= frame_limit)
            break;
        if (msc) {
            ez2_scene *s = menu_scene_raw(msc);
            DeckHints dh;

            menu_scene_signal(msc, EZS_SIG_MENU_PAGE, 2.0f);
            menu_scene_signal(msc, EZS_SIG_STAGE, (float)stage_no);
            menu_scene_signal(msc, EZS_SIG_MODE, (float)ez2_mode_from_name(mode_name));
            menu_scene_signal(msc, EZS_SIG_CREDIT_SHOWN, 1.0f);
            menu_scene_signal(msc, EZS_SIG_PHASE_PROGRESS,
                              (float)frames / (float)(in + 60));
            if (pic && ez2_scene_wants_image(s, "eyecatch"))
                ez2_scene_image(s, "eyecatch", pic);
            if (disc && ez2_scene_wants_image(s, "disc"))
                ez2_scene_image(s, "disc", disc);
            if (info && ez2_scene_wants_image(s, "info"))
                ez2_scene_image(s, "info", info);
            if (tag && ez2_scene_wants_image(s, "tag"))
                ez2_scene_image(s, "tag", tag);
            deck_hints_clear(&dh);
            menu_scene_deck(msc, &dh);
        }
        ezBeginFrame();
        fill_screen(0xff000000);
        if (menu_skin_draw(msc))
            goto eyecatch_skinned;
        menu_scene_draw(msc);       /* a recorded run's recorder hears it */
        ezSetCombiner(0);
        ezSetBlend(2, 1);
        if (pic)   draw_texture(pic, 0.0f, 0.0f, 0.0f, 0.0f, 0xffffffff);
        ezSetBlend(9, 6);
        if (mask)  draw_texture(mask, 0.0f, 0.0f, 0.0f, 0.0f, 0xffffffff);
        ezSetBlend(2, 2);
        if (plate) draw_texture(plate, 0.0f, 0.0f, 0.0f, 0.0f, 0xffffffff);
        ezSetBlend(5, 6);
eyecatch_skinned:
        draw_fade(level);
        ezEndFrame();
        if (frames == in)
            take_shot(shot);
        ezPresent();
        frame_pace();
        /* phase 8: += 10 to 255 (26 ticks); phase 9: held, f_a0 to 60 */
        if (level < 255) {
            level += transition_step(0, 10);
            if (level > 254)
                level = 255;
        }
    }
    menu_scene_close(msc);
    if (pic)   ezTextureFree(pic);
    if (mask)  ezTextureFree(mask);
    if (plate) ezTextureFree(plate);
    if (disc)  ezTextureFree(disc);
    if (info)  ezTextureFree(info);
    if (tag)   ezTextureFree(tag);
    return ezPlatformPump();
}

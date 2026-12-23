/* ez2play/update.c - the UPDATES page's screen, and the title's line.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * The work is platform/common/ezupdate.c's, on a thread; this draws where it
 * is and gives it the one button it waits for. A release is only ever put in
 * place from here: the check at launch does no more than find it out.
 */
#include "ez2play.h"

#include "../../platform/common/ezupdate.h"

#define COL_TEXT  0xffffffffu
#define COL_DIM   0xff909090u
#define COL_GOOD  0xff40ff80u
#define COL_WARN  0xffffc040u
#define COL_BAR   0xff00c0ffu
#define COL_TRACK 0xff303030u

/* Said on the title, small, in a corner no picture of the game's uses. */
void update_title_note(void)
{
    EzUpdateInfo u;
    char line[96];

    if (!ezUpdateEnabled() || ez2_faithful())
        return;
    ezUpdateGet(&u);
    if (u.state != EZ_UPDATE_AVAILABLE)
        return;
    snprintf(line, sizeof line, "EZ2PORT b%d is out:  F1 (TEST), PORT SETTINGS, UPDATES", u.build);
    ezSetCombiner(0);
    ezSetBlend(2, 1);
    ezSetTextScale(1);
    ezDrawText(9, 9, line, 0xff000000);
    ezDrawText(8, 8, line, COL_WARN);
}

/* What the page's caption says. */
void update_note(char *out, size_t n)
{
    EzUpdateInfo u;
    int kept = ezUpdateKept();

    ezUpdateGet(&u);
    if (!ezUpdateEnabled())
        snprintf(out, n, "  this build is not a release: it is updated by hand");
    else if (u.state == EZ_UPDATE_AVAILABLE)
        snprintf(out, n, "  this is b%d; b%d is out", EZ2PORT_BUILD, u.build);
    else if (kept)
        snprintf(out, n, "  this is b%d; b%d is kept", EZ2PORT_BUILD, kept);
    else
        snprintf(out, n, "  this is b%d", EZ2PORT_BUILD);
}

/* --update [check | install | back]: the same with no window, for a cabinet
 * reached over a network. Returns the exit status: 0 when it was done, or
 * there was nothing to do. */
int update_command(const char *what)
{
    EzUpdateInfo u;
    int installing = strcmp(what, "install") == 0;

    if (!ezUpdateEnabled()) {
        puts("this build is not a release: it is updated by hand");
        return 1;
    }
    if (strcmp(what, "back") == 0)
        ezUpdateBack();
    else if (installing || strcmp(what, "check") == 0)
        ezUpdateCheck();
    else {
        puts("usage: ez2play --update [check | install | back]");
        return 2;
    }
    printf("this is b%d\n", EZ2PORT_BUILD);
    for (;;) {
        ezUpdateGet(&u);
        if (u.state == EZ_UPDATE_AVAILABLE) {
            printf("b%d is out (%.1f MB)\n", u.build, u.size / 1e6);
            if (!installing)
                break;
            installing = 0;
            ezUpdateInstall();
        } else if (u.state == EZ_UPDATE_CURRENT) {
            puts("it is the newest");
            break;
        } else if (u.state == EZ_UPDATE_INSTALLED) {
            puts("done: the next start runs it");
            break;
        } else if (u.state == EZ_UPDATE_FAILED) {
            printf("%s: nothing was changed\n", u.why);
            break;
        }
        ezSleepMs(20);
    }
    ezUpdateClose();
    return u.state == EZ_UPDATE_FAILED;
}

/* The screen: a check and then the install, or (`go_back`) the kept build. */
int run_update(int go_back, int frame_limit, const char *shot)
{
    int frames = 0, running = 1, restart_at = -1;
    int kept = ezUpdateKept();
    char line[200];

    if (!go_back)
        ezUpdateCheck();
    while (running && ezPlatformPump()) {
        const char *foot = "TEST: back";
        EzInputEvent ev[16];
        EzUpdateInfo u;
        int nev, i, can = 0;

        ezUpdateGet(&u);
        ezBeginFrame();
        ezSetCombiner(0);
        ezSetBlend(2, 1);
        fill_screen(0xff000000);
        ezSetTextScale(g_font_ok ? 1 : 2);
        ezDrawText(20, 20, go_back ? "GO BACK TO THE VERSION BEFORE" : "UPDATE", COL_TEXT);
        snprintf(line, sizeof line, "this is b%d", EZ2PORT_BUILD);
        ezDrawText(20, 70, line, COL_DIM);

        if (u.state == EZ_UPDATE_INSTALLING) {
            ezDrawText(20, 110, "putting the files in place: do not switch off", COL_WARN);
            foot = "";
        } else if (u.state == EZ_UPDATE_INSTALLED) {
            ezDrawText(20, 110, "done. starting again...", COL_GOOD);
            foot = "";
            if (restart_at < 0)
                restart_at = frames + 90;
            if (frames >= restart_at)
                ezUpdateRestart();
        } else if (go_back) {
            if (u.state == EZ_UPDATE_FAILED) {
                ezDrawText(20, 110, u.why, COL_WARN);
            } else if (kept) {
                can = 1;
                snprintf(line, sizeof line, "b%d is kept from the last update", kept);
                ezDrawText(20, 110, line, COL_TEXT);
                snprintf(line, sizeof line, "and b%d will be kept in its place", EZ2PORT_BUILD);
                ezDrawText(20, 134, line, COL_DIM);
                foot = "Effect 1: go back to it      TEST: leave it";
            } else {
                ezDrawText(20, 110, "there is no version before this one here", COL_DIM);
            }
        } else if (u.state == EZ_UPDATE_CHECKING) {
            ezDrawText(20, 110, "asking GitHub...", COL_TEXT);
        } else if (u.state == EZ_UPDATE_CURRENT) {
            ezDrawText(20, 110, "it is the newest", COL_GOOD);
        } else if (u.state == EZ_UPDATE_AVAILABLE) {
            can = 1;
            snprintf(line, sizeof line, "b%d is out  (%.1f MB)", u.build, u.size / 1e6);
            ezDrawText(20, 110, line, COL_GOOD);
            ezDrawText(20, 144, "Only the port's own files are replaced. Settings, scores", COL_DIM);
            ezDrawText(20, 164, "and the game's files stay as they are, and this version", COL_DIM);
            ezDrawText(20, 184, "is kept, to go back to.", COL_DIM);
            foot = "Effect 1: install it and start again      TEST: not now";
        } else if (u.state == EZ_UPDATE_DOWNLOADING) {
            double part = u.size > 0 ? u.done / u.size : 0.0;

            if (part > 1.0)
                part = 1.0;
            ezFillRect(20, 114, 600, 16, COL_TRACK);
            ezFillRect(20, 114, (int)(600 * part), 16, COL_BAR);
            snprintf(line, sizeof line, "%.1f of %.1f MB", u.done / 1e6, u.size / 1e6);
            ezDrawText(20, 142, line, COL_TEXT);
            foot = "TEST: stop";
        } else {
            ezDrawText(20, 110, u.why[0] ? u.why : "nothing asked yet", COL_WARN);
            ezDrawText(20, 134, "nothing was changed", COL_DIM);
        }
        ezDrawText(20, 440, foot, COL_DIM);
        ezEndFrame();
        if (frame_limit > 0 && frames == frame_limit - 1)
            take_shot(shot);
        ezPresent();
        frames++;
        if (frame_limit > 0 && frames >= frame_limit)
            running = 0;
        frame_pace();

        nev = menu_events(ev, 16, TT_NONE);
        for (i = 0; i < nev; i++) {
            if (!ev[i].down)
                continue;
            if (ev[i].channel == EZ_IN_EFFECT1 && can) {
                can = 0;
                if (go_back)
                    ezUpdateBack();
                else
                    ezUpdateInstall();
            } else if (ev[i].channel == EZ_IN_TEST) {
                if (u.state == EZ_UPDATE_DOWNLOADING)
                    ezUpdateCancel();
                else if (u.state != EZ_UPDATE_INSTALLING && u.state != EZ_UPDATE_INSTALLED)
                    running = 0;
            }
        }
    }
    return 1;
}

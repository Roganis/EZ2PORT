/* ezupdate.h - a newer release of the port: asked for, fetched, put in place.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * Only a RELEASE asks: tools/release.py configures with EZ2_UPDATES, and a
 * build somebody made themselves is theirs to update. Nothing is ever put in
 * place without ezUpdateInstall, which only a person's button calls.
 *
 * What goes over the network is one request to GitHub's public list of
 * releases and, on an install, one download; both say "EZ2PORT/<build>" and
 * nothing else about the machine or its player.
 *
 * On disk, beside the program: `ez2port/update/new` while a release is
 * unpacked, and `ez2port/update/b<build>` - every file the last update
 * replaced, so ezUpdateBack can put that build back.
 */
#ifndef EZ2_EZUPDATE_H
#define EZ2_EZUPDATE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum EzUpdateState {
    EZ_UPDATE_OFF,             /* not a release, or not asked yet */
    EZ_UPDATE_CHECKING,
    EZ_UPDATE_CURRENT,         /* this is the newest */
    EZ_UPDATE_AVAILABLE,
    EZ_UPDATE_DOWNLOADING,
    EZ_UPDATE_INSTALLING,      /* not to be interrupted: files are moving */
    EZ_UPDATE_INSTALLED,       /* restart to run it */
    EZ_UPDATE_FAILED
} EzUpdateState;

typedef struct EzUpdateInfo {
    EzUpdateState state;
    int    build;              /* the release's, once it is known */
    double size, done;         /* bytes of the download */
    char   why[160];           /* FAILED: one line */
} EzUpdateInfo;

/* First thing, before any file can move: which program this is. 1 when this
 * build updates itself. */
int  ezUpdateInit(int build);
int  ezUpdateEnabled(void);
/* Ask, on a thread of its own. Does nothing while one is under way or a
 * release is already known; a screen reads the answer with ezUpdateGet. */
void ezUpdateCheck(void);
/* Fetch and put in place what the check found. */
void ezUpdateInstall(void);
/* The build the last update replaced, 0 for none, and putting it back. */
int  ezUpdateKept(void);
void ezUpdateBack(void);
void ezUpdateCancel(void);     /* a check or a download; not an install */
void ezUpdateGet(EzUpdateInfo *out);

/* Closes the game as its window does; ezUpdateRestarted, the last thing main
 * does, then starts the program again with the same arguments. */
void ezUpdateRestart(void);
void ezUpdateRestarted(char **argv);
/* On the way out: stops what can be stopped and waits for what cannot. */
void ezUpdateClose(void);

#ifdef __cplusplus
}
#endif

#endif

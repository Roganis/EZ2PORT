/* Which game and which theme the editor works on (EZ2EDIT-ROADMAP.md step 0).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * The rules are the ones clipedit.sh had (the browser editor's launcher,
 * retired in step 9), so a project opens as it always has:
 *
 *   ROOT   --root, else $EZ2_ROOT, else EZ2_ROOT= in ~/.config/ez2port.conf
 *          (a quoted block of the reconstruction is left out of this copy)
 *   THEME  --theme, else $EZ2_THEME, else EZ2_THEME= in that file, else the
 *          first name of settings.ini's `Themes =` line (what ez2play
 *          plays), else the theme folder under <config>/themes touched most
 *          recently that HAS content (a system/ folder - a card-only one
 *          does not count), else <config>/themes/mine.
 *
 * <config> is ez2_cfgdir() (ez2/cfgdir.h). Every answer says where it came
 * from, for the title bar and the log. Nothing here touches the disk but
 * ez2_project_ensure_theme, which makes the folder and its card.
 */
#ifndef EZ2EDIT_PROJECT_H
#define EZ2EDIT_PROJECT_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ez2_project {
    char root[1024];        /* "" when no game root was found */
    char theme[1024];       /* never "" after resolve */
    char root_from[48];     /* "--root", "EZ2_ROOT", "ez2port.conf", "" */
    char theme_from[48];    /* "--theme", ..., "settings.ini", "newest", "default" */
    /* the game's executable, which ez2play needs to decrypt the data
     * (--exe): $EZ2_EXE, else EZ2_EXE= in ez2port.conf, else
     * <root>/EZ2AC_Unpacked.exe; "" when none of them is there */
    char exe[1024];
} ez2_project;

/* Fill `p` by the rules above. `root_arg` / `theme_arg` may be 0. Returns 1
 * when a root that exists was found, 0 otherwise (the editor still opens and
 * asks for one). */
int ez2_project_resolve(ez2_project *p, const char *root_arg, const char *theme_arg);

/* The theme folder made if absent, with a card (theme.ini) if it has none.
 * Returns 1 when the folder exists afterwards. */
int ez2_project_ensure_theme(const ez2_project *p);

/* The theme's short name: its folder's last component. */
const char *ez2_project_theme_name(const ez2_project *p);

/* The theme folders under <config>/themes, newest first, as names; returns
 * how many were written (at most `max`). */
int ez2_project_list_themes(char names[][128], int max);

#ifdef __cplusplus
}
#endif

#endif

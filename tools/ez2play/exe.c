/* ez2play/exe.c - the program: the session (main.c's ez2play_main) run as
 * the process. The editor runs the same function in-process (EZ2EDIT-
 * ROADMAP.md 7b), which is why everything else is a library.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 */
#include "ez2play.h"

#include "../../platform/common/ezupdate.h"

int main(int argc, char **argv)
{
    int rc;

    ezUpdateInit(EZ2PORT_BUILD);
    if (argc > 1 && strcmp(argv[1], "--update") == 0)
        return update_command(argc > 2 ? argv[2] : "check");
    rc = ez2play_main(argc, argv);
    ezUpdateRestarted(argv);        /* a new version, just put in place */
    return rc;
}

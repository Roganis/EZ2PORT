/* test_tree - core/tree.c's tree written as JSON, for tests/test_tree.py to
 * hold against tools/gametree.py node for node (EZ2EDIT-ROADMAP.md step 5).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 *     test_tree SCREENS OUT.json [THEME [TRACE [RESET...]]]   (the game from EZ2_ROOT)
 *
 * RESET: game paths the theme stops carrying (ez2_tree_reset), then the
 * tree re-badged before it is written.
 *
 * Exits 77 without the game. THE JSON LISTS THE USER'S GAME DATA: it goes
 * to the build folder, never to the source tree. */
#include "../tools/ez2edit/core/tree.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

int main(int argc, char **argv)
{
    const char *root = getenv("EZ2_ROOT");
    ez2_tree_node *t;
    FILE *f;
    clock_t c0;

    if (argc < 3) {
        fprintf(stderr, "usage: test_tree SCREENS OUT.json [THEME [TRACE]]\n");
        return 2;
    }
    if (!root || !root[0]) {
        printf("SKIP: EZ2_ROOT is not set\n");
        return 77;
    }
    c0 = clock();
    t = ez2_tree_build(root, argc > 3 ? argv[3] : 0, argv[1], argc > 4 ? argv[4] : 0);
    printf("tree: %d top-level nodes in %.0f ms\n", t->nkids, (double)(clock() - c0) * 1000.0 / CLOCKS_PER_SEC);
    if (argc > 5) {
        int i, gone = 0;
        for (i = 5; i < argc; i++) {
            char msg[1200] = "";
            gone += ez2_tree_reset(t, argv[i], msg, sizeof msg);
            if (msg[0])
                printf("FAIL: %s\n", msg);
        }
        ez2_tree_rebadge(t, argv[3]);
        printf("reset: %d files deleted\n", gone);
    }
    if (!(f = fopen(argv[2], "w"))) {
        printf("FAIL: cannot write %s\n", argv[2]);
        return 1;
    }
    ez2_tree_write_json(t, f);
    fclose(f);
    ez2_tree_free(t);
    return 0;
}

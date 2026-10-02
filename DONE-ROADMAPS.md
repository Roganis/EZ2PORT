# Finished roadmaps

Roadmaps whose every item is done are removed from the tree, so the
remaining `*-ROADMAP.md` files are only the ones with work still open.
Source comments still cite the finished ones by section (`SKIN-EDITOR-ROADMAP.md
A3`, `EDITOR-ROADMAP.md step 6` ...). Read them where they last stood:

    git show 26ec6f2:SKIN-EDITOR-ROADMAP.md

| roadmap | what it delivered | its rules and reference now live in |
|---|---|---|
| `SKIN-EDITOR-ROADMAP.md` (2026-09-30 - 10-01) | EZ2SKIN as the skin editor: `[scene.skin]` on every screen (A), the play field and the `.pvi` by scenes (B), the classic screen imported (C), the theme workflow in EZ2SKIN (D), packaging (E). Its deferred phase 0, the cabinet proof, carries on in SKIN-EDITOR-NEXT.md | MODDING.md 2.9 (the lists each screen sends, once its SKIN-INVENTORY) and 5.1 (the owner's S1-S4, P1-P4) |
| `SKIN-EDITOR-UX.md` (2026-10-01) | EZ2SKIN made for skins, U1-U9: a project names the theme screen it skins, the start window's skin tab, Screen and Game pages, plates dragged in the design space, the onion skin, every game name from a menu, the vocabulary window, always-on checks | EZ2SKIN.md "Editing a skin" |
| `SKIN-NATIVE-ROADMAP.md` (2026-10-02) | skins made in EZ2SKIN alone, N1-N9: a theme's scene opened to edit, folders, looks, drawings and recolour, text plates, pinned game values, folders copied between scenes; Nuit de lune rebuilt with them, no script left in the theme | EZ2SKIN.md "Skins made in EZ2SKIN alone (format 6)", MODDING.md 2.11 |
| `EDITOR-ROADMAP.md` (2026-09-17 - 18) | the browser theming editor (tools/editor/): composer, textures, flipbooks, text plates, sounds. RETIRED and deleted 2026-09-30 (its two passes' last TODOs went with it); ez2edit reached parity with it | EZ2EDIT-ROADMAP.md, MODDING.md 2.7 |

All three: `git show 26ec6f2:<file>`; SKIN-NATIVE-ROADMAP.md: `git show 0144e9e:SKIN-NATIVE-ROADMAP.md`.

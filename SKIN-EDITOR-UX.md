# EZ2SKIN made for skins - the usability roadmap

Written 2026-10-01 after reading the editor's interface. Like the other
roadmaps it keeps its status table at the top and the reasons below.

The editor is still EZ2DEMOSCENE with the skin features added on. A skin
author works in three places at once: the floating EZ2PORT window (theme,
screen, save, check), the Game preview under **Timing & music**, and the
`~` panel of each value (links). The demoscene features take the prime
space. Each item below moves skin work to the front. The demoscene
features stay where they are when a project is not a skin.

The idea that ties the items together: **a project may name the screen
it skins** (`Project::skin`, a theme, a screen, a role, a mode, two
players). Once it does, the editor knows which screen's vocabulary
applies, which recording to play, and where Save puts the file.

## Status

| item | state |
|---|---|
| U1. Start a skin: target, start window, save into the theme | DONE (EZ2SKIN e17345b) |
| U2. Skin layout: Screen and Game pages, recording timeline, top bar | DONE (e17345b) |
| U3. 2D viewport: plates picked and dragged, design-space guides, camera lock, classic onion skin | DONE (fd468b0) |
| U4. Pickers for every game name, links that declare their channel | DONE (5d9e0ea) |
| U5. Game vocabulary panel | DONE (6014909) |
| U6. Always-on checks | DONE (6014909) |
| U7. Plate inspector in plain words | DONE (5d9e0ea) |
| U8. Plates and logos side by side | DONE (0234caa) |
| U9. Record a run, Help on skins, the EZ2SKIN name | DONE (0234caa, docs 0b71ad9) |

## What was built (2026-10-01)

All of it is in EZ2SKIN. EZ2SKIN.md "Editing a skin" is the map of the
code.

* **Tests**: `app_tests.rs` drives the whole editor under egui_kittest
  with wgpu. It covers:
  - a skin opening on its Screen page while its sample plays;
  - Save writing the theme;
  - a plate clicked, dragged in whole pixels and nudged, with the camera
    still;
  - a game channel dragged from the vocabulary onto a slider (linked and
    declared);
  - the onion skin drawn;
  - the start window starting a skin from Fit, the Add menu, the help.
* **Pictures**: `cargo test -p ez_app ui_shots -- --ignored` and the app
  tests leave pictures of the panels in `ez2skin/target/ui-shots`.
* **Changed on the way**:
  - `ez_game::examples` (the bundled examples and Fit) now serves the
    editor and MCP alike.
  - `Stream::values` names a list entry's four numbers.
  - The list inspector gained the missing **Height by**.
  - A recording cut short (the game killed mid-line) reads up to its
    last whole line.
  - The eframe id and the data folder keep the EZ2DEMOSCENE name, so
    settings and presets carry over.
* **Not done**:
  - The phone layout (`narrow`) has no skin row. It is the web and
    Android build's, and neither has themes.
  - The classic onion skin and Record a run need the game's paths (the
    EZ2PORT window → The game, kept in `ez2skin.ini`). The run's command
    is checked by a test. The game itself was tried by hand (a title run
    recorded into a file).

## U1. Start a skin

* **Today**: there is no "new skin for screen X" step. The start window
  offers only demoscene presets. The bundled skin examples are reachable
  only through MCP's `list_examples`. The Fit sample is reachable only by
  importing its zip. Saving into a theme happens in the EZ2PORT window,
  and only after the scene was made.
* **Change**:
  - The project names its target: `Project::skin` (`SkinTarget`: theme
    folder, screen key, role, mode, two players, scene name). It is
    editor metadata, ignored by the port's library.
  - The start window gets a first tab, **Skin for EZ2PORT**, which asks
    for a theme (or makes one), a screen, Skin or Background, a mode
    and two players. It then asks what to start from:
    - the classic screen, imported;
    - the Fit panel of that screen;
    - a bundled example for that screen;
    - an empty screen to fill with game kits.
  - Once the project has a target:
    - **Ctrl+S saves into the theme** (`save_scene`, `set_scene`, and
      the check);
    - the screen's sample recording plays by itself.

## U2. Skin layout

* **Change**: when the project names a target:
  - **Top bar**: shows the EZ2SKIN name and a target chip (theme ·
    screen · role). Next to it sit Save to theme, ▶ Try in game and the
    check count.
  - **Demoscene menu**: Randomize, Surprise me, Simple/Nodes and Export
    loop move into it. They stay reachable.
  - **Left panel**: **🎮 Screen** (the target, what the screen sends)
    and **▶ Game** (the recording, the game's pictures, the channels,
    the words) become their own pages. Timing & music keeps the music.
  - **Bottom timeline**: while a recording plays, it is the recording's
    transport, with its time, its screens as segments and the
    one-screen picker. It shows no beats and BPM.

## U3. 2D viewport

* **Today**:
  - Plates are skipped by picking (`gizmo.rs`, "Plates live in the
    design space") and placed only with sliders.
  - Dragging empty space orbits the camera and writes into
    `project.camera`.
  - There is no guide for the 640 x 480 design space or for the 4:3
    area inside 16:9.
* **Change**:
  - **Plates**: click a plate to select it; drag it in design pixels;
    arrow keys nudge it 1 px (Shift: 10 px). Positions snap to whole
    pixels, and Ctrl snaps to an 8 px grid.
  - **Guides**: a design-space toggle draws the 640 x 480 frame, the
    side columns and a 32 px grid.
  - **Camera lock**: on by default for a skin.
  - **Classic onion skin**: the classic import of the same screen (or
    any project chosen as the reference) is drawn over the preview, on
    the same recording frame, at an opacity slider. The classic import
    is the classic screen pixel for pixel, so this compares the skin
    against the original directly.

## U4. Pickers for every game name

* **Today**: only the list Stream has a ▾ picker and a warning. These are
  free text that nothing checks:
  - plate Slot;
  - Frames "Starts on";
  - "Shown when";
  - "Cell number";
  - digits "Words";
  - the theme window's "Only for mode".
* **Change**:
  - All of these get a ▾ menu of the game's names: channels grouped by
    screen, slots, words, modes. Each also gets a warning under it when
    the name is not one the game sends.
  - The `~` panel's link menu gets **🎮 Game** submenus with every game
    channel, declared or not. Picking one that is not declared declares
    it: no separate declaring step.

## U5. Game vocabulary panel

* **Change**: a window, **📖 What the game sends** (opened from the
  ▶ Game page and the top bar, so it stays up beside a layer's
  sliders), lists what the target screen sends:
  - values, with their live number from the recording or the hand
    sliders;
  - hits, flashing as they fire;
  - words, lists and slots.
* Each row says whether the scene uses it.
* A channel can be **dragged onto any value's slider** to link it, and
  is declared on the drop.
* This is MCP's `game_vocabulary` for a person.

## U6. Always-on checks

* **Today**: `ez_game::check` runs only in the EZ2PORT window.
* **Change**: a "⚠ N" counter in the top bar, recomputed twice a second
  for a skin (or any project with channels). It opens the list; clicking
  a finding that names a layer selects that layer. The last budget
  measurement shows in the same list.

## U7. Plate inspector in plain words

* **Change**:
  - **Number fields 1..4**: "Place x by / Place y by / Width by / Shade by"
    and the digits "Number" become menus of the stream's own values
    (`Lanes`: x, width, key, role), from a `values` list added to
    `ez_game::Stream`.
  - **Blend**: the custom factors are named (Zero, One, Source colour…,
    not 1..11), and they and the texture recipe move under an
    **Advanced** fold.
  - **Logo effects**: a logo shows the effect sections in use. The rest
    are behind **+ Effect**.

## U8. Plates and logos side by side

* **Change**:
  - **Add menu**: says which to pick: a plate is the game's exact 2D
    art; a logo is text and pictures with effects.
  - **Layer list**: shows the draw order a skin gets (3D scene, then
    logos, then post effects, then plates).
  - **Logo position**: in a skin, a logo shows its position in design
    pixels (read-out and drag values), beside the screen fractions.

## U9. Record a run, help on skins, the name

* **Record a run**: runs the game at the target screen with
  `EZ2_SCENE_RECORD`. The recording opens in the preview when the game
  closes.
* **Help**: How it works gets a **Skins** chapter (the ten-minute title
  walkthrough of MODDING.md 2.9, shortened).
* **The name**: the window title, the top bar's name and the recovery
  text say EZ2SKIN.

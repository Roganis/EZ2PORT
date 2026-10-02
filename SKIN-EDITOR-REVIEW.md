# EZ2SKIN for skinning - an interface review

Written 2026-10-02 after driving the whole editor through a skinning
session on the owner's own theme, nuit-de-lune:
- the start window;
- every page;
- each layer kind;
- the windows;
- a 1280 x 720 screen.

The pictures come from EZ2SKIN's `cargo test -p ez_app ui_tour -- --ignored`
(target/ui-shots/tour-*.png). The test opens the theme's real scenes:
mode select, song select, play (5KeyMix), result.

The first usability pass (SKIN-EDITOR-UX, DONE-ROADMAPS.md) gave a skin
its target, the Screen and Game pages, plates you can drag, the onion
skin, pickers for every game name, the vocabulary and the checks. That
pass made skinning possible. This review is about making it natural: the
places where an EZ2 skin author still has to think like a demoscene
author, or like the program.

## Status

All sixteen were built on 2026-10-02, after the owner's answers (below).
Each item says what was seen, why it hurts and the change, with its rough
size (S = an hour or two, M = a day, L = several). "What was built" at the
end says where the result differs from the proposal.

| item | pain | size | state |
|---|---|---|---|
| R1. Following the game has its own row | high | M | DONE (EZ2SKIN a805aae) |
| R2. Logos picked and dragged in the viewport | high | M | DONE (EZ2SKIN a67fb0f) |
| R3. One way to place things: design pixels | high | M | DONE (EZ2SKIN a67fb0f) |
| R4. Skin time in seconds, not beats and loops | high | M | DONE (EZ2SKIN a805aae) |
| R5. The theme's words once, not per scene | high | S-M | DONE (EZ2SKIN 01c47fe, port 41c4b98) |
| R6. One Theme page instead of page + window | medium | M | DONE (EZ2SKIN 01c47fe) |
| R7. The theme's scenes listed, every mode's | medium | S | DONE (EZ2SKIN 01c47fe) |
| R8. A skin-first + Add menu | medium | S | DONE (EZ2SKIN 01c47fe) |
| R9. A skin's own left panel | medium | S | DONE (EZ2SKIN 01c47fe) |
| R10. "Why can't I see it?" | medium | S | DONE (EZ2SKIN fde20e7) |
| R11. The Game page's channel list | medium | S | DONE (EZ2SKIN fde20e7) |
| R12. Layer list: find, dim, tell kinds apart | medium | S-M | DONE (EZ2SKIN fde20e7) |
| R13. A skin's own toolbar | low | S | DONE (EZ2SKIN fde20e7) |
| R14. Lists by recipe, not by numbers | low | M | DONE (EZ2SKIN c6c5dba) |
| R15. Inspector help on demand | low | S | DONE (EZ2SKIN c13d4e3) |
| R16. The start window for skinners | low | S | DONE (EZ2SKIN c6c5dba) |

Suggested order:
1. Quick wins first: R7, R8, R9, R10, R13.
2. Then the four that change everyday work: R1, R2, R3, R4.
3. R5 and R6 once the owner has answered the questions below.

## What already works, keep it

- **The target chip** in the top bar (`nuit-de-lune · Mode select · skin`).
- **Ctrl+S into the theme**, and **▶ Try in game**.
- **The checks** (✓ when the game sends everything the scene asks for).
- **The sample run playing** with its screen picker in the bottom bar.
- **The 640 x 480 frame and side columns** drawn over the preview.
- **Dragging a channel** from *What the game sends* onto a slider.
- **The onion skin**.
- **Several layers edited at once**.
- **Words given in the game's own names** (`{deck.fx1}`, `{mode.0.a}`).
- **The theme start tab**: it found the theme's own title scene and
  offered it first.

## R1. Following the game has its own row

* **Seen** (tour-04-plate, tour-10-folder, tour-17-link):
  - A value follows the game through its `~` panel. That panel is the
    demoscene's modulation stack: a wave (`Sine`, `amount`), `8 ×/loop`,
    `offset`, then `music: off ▾` with a 🎮 button, then `once by`, with
    the oscilloscope drawn under it.
  - The nuit-de-lune folder *Nuit 1* follows `Menu page` × -640. That
    link appears as a music-modulation row, under a sine wave of
    amount 0.
* **Why it hurts**: "this follows that game value" is THE skinning
  operation. Today it is the third thing inside a panel built for LFOs.
  Nothing on the slider's own row says a value is linked, except a pink
  `~`.
* **Change**:
  - Under any linked value, a row of its own, always visible:
    `🎮 follows Menu page × -640 + 0 [smooth] [×]`.
  - The `~` button splits in two:
    - **🎮** opens a picker of the screen's channels, the same list as
      the vocabulary;
    - **〜** keeps the wave and the music for demoscene animation.
  - The slider shows the live result (the thumb moves while the sample
    plays). The row turns red if the channel is one the target screen
    never sends.

## R2. Logos picked and dragged in the viewport

* **Seen** (tour-06-logo, tour-20-result; `design_view.rs`
  `plate_boxes`, `renderer.plate_rects`):
  - Only plates have boxes in the viewport.
  - Logos are most of a skin's words. On the result screen 20 of the 25
    layers are logos (song, mode, score, KOOL ... FAIL, the verses).
    Logos can't be clicked or dragged, and they get no outline when
    selected.
  - 3D layers can't be picked in a skin either: the camera is locked and
    picking skips them.
* **Why it hurts**: an author clicks the word they want to move and
  nothing happens. They then hunt for it in a list of 134 layers.
* **Change**:
  - The renderer already measures each logo (`logo_rects`, used by MCP,
    in the same form as `plate_rects`). Feed those rects into the
    design boxes, alongside the plates.
  - Click selects; drag moves in design pixels (with R3); the arrow keys
    nudge.
  - Ctrl/Shift+click groups, as plates do now.
  - Corner handles resize (a logo's Size, a plate's Width/Height or
    Scale).

## R3. One way to place things: design pixels

* **Seen**:
  - A plate or text plate is placed by `X / Y / Width / Height` in
    design pixels, y down (tour-04).
  - A logo is placed by `Attach to`, a 3 x 3 `Place` grid, `Offset
    across 0.2812`, `Offset up 0.5625` (fractions of the screen),
    `Measured from: Bottom left`, `Anchor`, and `Size 0.042` (a
    fraction of the height). Below that sits a read-only-looking
    `Design pixels x 133 y 210` (tour-06).
  - A text plate inside a moved folder shows `X 17.76 Y -19.92`
    (tour-05): folder-relative, with fractions and negatives, and
    nothing says so.
* **Why it hurts**:
  - Two coordinate systems, upside down from each other, for things that
    sit side by side on the same 640 x 480 screen.
  - Lining a logo up with a plate means converting by hand.
* **Change**:
  - Every 2D thing gets the same **Place** block: `X, Y` in design
    pixels (y down, from the top left), `Size` in pixels (a logo's line
    height), and an anchor point picked on a small 3 x 3 grid.
  - The logo's screen-fraction fields move under Advanced, for layouts
    that must follow the window.
  - Inside a folder, say so: `X 18 (folder at 640) = 658 on screen`.
  - Round positions to whole pixels on display; drags already snap.

## R4. Skin time in seconds, not beats and loops

* **Seen**:
  - Pulses are `8 ×/loop` (tour-04).
  - The song select's bar slides in with `once by -60 from beat 0.00
    over 1.40 beats, Ease out` (tour-21-select-list).
  - The backdrop moves at `Motion / loop 1` (tour-09-3d).
  - The bottom bar shows seconds, but the Timing page still shows 120 BPM
    and 16 beats.
* **Why it hurts**:
  - A skin runs on the game's clock, so "per loop" and "beats" mean
    nothing to its author.
  - "over 1.40 beats" is 0.7 s only because the editor's arbitrary
    project tempo is 120 BPM.
* **Change**: in a skin project (`Project::skin` set), the editor shows
  and edits these as time:
  - `pulses every 1.0 s`;
  - `slides in over 0.7 s, starting 0 s after the screen opens`;
  - frames at 60 fps where the game counts frames.

  Only the editor's view changes. Underneath they remain loop-locked
  numbers converted with the project's timing, so nothing changes in
  the file or in the port. The Timing page's BPM and beats hide for a
  skin.

## R5. The theme's words once, not per scene

* **Seen**:
  - nuit-de-lune's French words are copied into each scene: the same 19
    in lune-mode, lune-title and lune-result, and 55 in lune-select
    (counted in the packs).
  - The Game words page edits the open scene's copy only (tour-12).
* **Why it hurts**:
  - Renaming one button (`Valider`) means opening and saving four
    scenes.
  - Forget one and the theme speaks two languages.
* **Change** (decided by the owner, question A):
  - The theme keeps one word list, `words.ini` beside `theme.ini`.
  - The page edits it, with a "this scene only" toggle per word for an
    exception.
  - Saving any scene writes the theme's words into every scene of the
    theme (EZ2SKIN-side, so the port and the format stay as they are).
    Alternatively, the port's library reads `words.ini` itself.

## R6. One Theme page instead of page + window

* **Seen** (tour-15-ez2port):
  - The floating **EZ2PORT theme** window repeats the Screen page's
    theme, screen, Skin/Background, mode, file, save and check.
  - It also holds what is found nowhere else:
    - the card (`theme.ini`);
    - "played by the game" (settings.ini);
    - sounds;
    - the port budget, which is on the Screen page too;
    - the game's paths;
    - Import the classic screen;
    - Export zip.
  - It opens over the layer list and the viewport.
* **Why it hurts**:
  - Two places hold the same settings, and the window hides the work
    under it.
  - Theme-wide things (card, sounds, words, play list) are mixed with
    this-screen things.
* **Change**:
  - The **🎮 Screen** page keeps this screen: target, file, save, try,
    checks, budget.
  - A new **🎨 Theme** page (left panel, skin mode) holds the whole
    theme:
    - the card;
    - on the game's play list;
    - the scenes (R7);
    - sounds;
    - the theme's words (R5);
    - export zip.
  - The game's paths go to a Settings dialog (File menu).
  - The window goes away (owner, question B).

## R7. The theme's scenes listed, every mode's

* **Seen**:
  - nuit-de-lune's play skin exists only for 5KeyMix
    (`[scene.skin.5KeyMix]`).
  - The start tab and the Screen page look up "every mode", and the
    EZ2PORT window says the theme "shows no scene for the Play screen".
  - Finding it means knowing to set Mode to 5KeyMix first.
* **Change**: the Theme page (R6) and the start tab list every scene
  the theme's manifests name, as rows: `Play · skin · 5KeyMix ·
  lune-play [Open]`, `Mode select · skin · lune-mode [Open]`, and so
  on. Plus `+ A screen` for the ones it lacks. One click opens a scene.

## R8. A skin-first + Add menu

* **Seen** (app-add):
  - "Plate" appears twice: `Plate: the game's own 2D art` and, lower
    down, `Plate (2D, the game's design space)`.
  - "Logo" appears twice too: `Logo: text or a picture with effects`
    and the `Logo ▸` submenu.
  - There are three ways to add words: the text plate, the logo, and
    `Text ▸` (3D text).
  - `Game kit ▸`, the quickest start for a game element, is last, under
    Waterfall and Mode 7 floor.
* **Change** in skin mode:
  - first the **2D** group:
    - Picture (plate);
    - Words, crisp (text plate);
    - Words with effects (logo);
    - Number;
    - Colour box;
  - then **🎮 Game kits ▸** (score, gauge, judgement, the field ...);
  - then **3D and effects ▸** (everything else).
  - Each entry says in one line which to use when. Duplicates go.

## R9. A skin's own left panel

* **Seen** (tour-02):
  - In skin mode the left panel lists 13 pages: Screen and Game, then
    all the demoscene pages - Timing & music, Camera, Light & fog,
    Colour scheme, Post effects, Retro 3D, Scenes & timeline, Between
    screens - plus Pictures and Game words.
  - *Between screens* shows on a mode select skin, where it does
    nothing.
* **Change**:
  - Skin mode shows Screen, Game, Theme (R6), Pictures and Words. The
    demoscene pages sit under one collapsed **3D scene ▸** header.
  - *Between screens* shows only on the transition target (or when the
    project has screen_transitions).

## R10. "Why can't I see it?"

* **Seen**:
  - Much of nuit-de-lune's mode select shows only in some states. Each
    night's ring and names follow `Menu item`, and the deck's words
    follow `Deck FX n does`. A selected layer whose `Shown when` is
    false at this moment has no outline and shows nothing.
  - The inspector doesn't say why.
* **Change**:
  - A line at the inspector's top whenever the layer draws nothing now:
    `Hidden now: Menu item is 2 (needs 0) - [show it anyway]`.
  - "Show it anyway" pins the channel (the Game page's 📌) until the
    layer is deselected.
  - The same check covers a disabled folder, a list with no entries, a
    look that hides it, and an opacity of 0.

## R11. The Game page's channel list

* **Seen** (tour-03):
  - `46 of the game's 221 channels declared` with **+ Declare the
    rest**.
  - Every channel row has an editable `Value ▾` kind, though the game
    fixes it.
  - Names are cut off (`Deck key 1 doe…`).
  - The list is one long column ordered by when channels were declared.
* **Why it hurts**:
  - "Declaring" is plumbing: the pickers already declare on use.
  - Changing a game channel's kind silently breaks it.
* **Change**:
  - The page shows the screen's channels grouped as the vocabulary
    groups them, each with:
    - its live value;
    - a hand slider;
    - the 📌 pin.
  - A game channel's kind is read-only.
  - "Declared" disappears from the wording. The page shows "used by this
    skin" (the vocabulary's □) instead.
  - Names wrap.

## R12. Layer list: find, dim, tell kinds apart

* **Seen**:
  - lune-mode has 134 layers, in folders 3 deep (tour-02).
  - There's no search.
  - Layers hidden at this moment look the same as drawn ones.
  - A text plate has the same ▣ icon as a picture plate (`Mot effet 1`
    vs `Anneau 0`).
* **Change**:
  - A filter box over the list (name or kind).
  - Layers not drawn now are dimmed, with R10's reason on hover.
  - Text plates get their own icon.
  - Optionally, "show only what's drawn now".

## R13. A skin's own toolbar

* **Seen**:
  - The viewport toolbar keeps the 3D gizmo's `Move / Rotate / Scale`
    and the 3D `Grid` next to the skin's `Design` and `Onion`.
  - The gizmo modes do nothing to plates.
  - Status messages ("Opened skin.ez2.json") push the toolbar onto a
    second row (tour-03, tour-21).
  - The top bar's vocabulary and check buttons are icon-only.
* **Change**:
  - The skin toolbar shows Design guides, Snap (1 / 8 px), Onion,
    Zoom and the preview size.
  - The gizmo and 3D grid move under the 3D scene header.
  - Status messages go to the bottom bar.
  - The two icons get words: `📖 Game values`, `✓ Checks`.

## R14. Lists by recipe, not by numbers

* **Seen**:
  - A song wheel's bar is `Step x -7 y 35`, `Gap before -12 after 12`,
    `Reach 3`, `Number: the plate's own`, `Place x by: the step`
    (tour-21-select-list).
  - A measure line is `Place y by: height up the field, Place scale
    x 0 y -366` (tour-21-play-list).
  - All correct and all powerful, but an author has to know the model.
* **Change**: a **Recipe** menu above the numbers, which fills them in:
  - vertical wheel;
  - horizontal wheel;
  - grid;
  - per lane;
  - along the field;
  - ranking rows.

  The numbers stay under it, so authors can tweak them.

## R15. Inspector help on demand

* **Seen**:
  - Every section opens with a grey paragraph in small type: Plate,
    Shown when, Per list entry, Game words, Live channels (tour-03,
    tour-04, tour-12).
  - Some fields' meanings are never said: `Width 0` is "the picture's
    own size"; `Cell number` is a blank box.
* **Change**:
  - The paragraphs fold into a `?` at the section header (hover or
    click).
  - Fields whose 0 means "automatic" show `auto`.
  - Empty optional fields show a placeholder of what goes there.

## R16. The start window for skinners

* **Seen** (tour-01):
  - The window is titled *Start from a preset*, over a demoscene scene
    (Sky, Floor, Cube) on the Camera page.
  - The top bar shows Randomize, Surprise me, Simple/Nodes and Export.
* **Change**:
  - Titled *Start*.
  - A **Recent** list (last skins and scenes opened, with their target).
  - The background project is empty and on the Screen page.
  - The demoscene's buttons wait for a demoscene project.

## The small screen

At 1280 x 720 (tour-30) everything is reachable. The toolbar wraps and
the inspector takes a third of the width, which is fine. R13 and R15
would give the viewport back its second toolbar row.

## The owner's answers (2026-10-02)

* **A.** The port reads the theme's `words.ini` itself.
* **B.** The EZ2PORT window may go.
* **C.** Yes: in skin mode the demoscene pages and the 3D toolbar fold
  behind one "3D scene" header.
* **D.** Skins store seconds (a format change).

The owner then asked for the whole list to be built.

## Questions for the owner

* **A.** Theme words (R5): should the editor copy the theme's
  `words.ini` into every scene when it saves, with no port change? Or
  should the port's library read `words.ini` itself? The second is
  cleaner, but older libraries ignore it.
* **B.** May the EZ2PORT window go, its contents split between the
  Screen page, a new Theme page and a Settings dialog (R6)?
* **C.** In skin mode, may the demoscene pages and the 3D toolbar fold
  behind one "3D scene" header (R9, R13)? They stay one click away.
* **D.** Skin time in seconds (R4): a view-only conversion, with files
  unchanged? Or should a skin's values be stored in seconds? The second
  needs a format change.

## What was built (2026-10-02)

Every item is in EZ2SKIN (commits in the table) and, for R5, in the port
(`scene/scenehost.c`, `scene/ez2embed.h`). Where it differs from the
proposal:

* **R1**: a skin's value has 🎮 (link) and ~ (animate) buttons; the
  follows row sits under the value; the music row stays for demoscene
  projects.
* **R4**: owner D chose stored seconds, a format change (8):
  `Param::period_s`, `Ramp::in_seconds`, `MusicMod::in_seconds`,
  `Blink::period_s` on `EvalCtx::seconds` / `clip_seconds`. A skin is
  turned to seconds when it opens (`ez_core::seconds::to_seconds`, a
  full-field JSON walk), keeping what it did. The 3D layers' many "per
  loop" motions stay per loop: in a skin their labels say the loop's
  length in seconds. Ramps inside a timeline clip count from the clip.
* **R5**: owner A - the port reads `words.ini` itself (MODDING.md "The
  theme's words"). The Words page edits it, keeps a scene's own
  exceptions, and can move words older themes copied into every scene
  ("⤴ All of them to the theme's words"; nuit-de-lune's scenes still
  carry their copies until that is pressed in each).
* **R6**: owner B - the window is gone; the game's paths are File →
  Settings; ⤓ Classic screen is on the Screen page.
* **R9, R13**: owner C - the 3D pages fold under "3D scene", the gizmo
  under "3D tools".
* **R15**: explanations fold into a "?" unless Edit → Explanations in
  full; lines under 60 characters always show. The pickers' ▾, which
  egui's fonts lack (drawn as a box), became "…".

`cargo test -p ez_app ui_tour -- --ignored` draws the editor on
nuit-de-lune again for the next review.

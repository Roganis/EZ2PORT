# Skins made entirely in EZ2SKIN - the roadmap

Owner, 2026-10-02: "Make it so that all of the skin can be
viewed/modified/created using ez2skin and no external python scripts. If
necessary change the skin to something that is already in ez2skin, or add
that feature to ez2skin, as you see fit. Make sure that ez2skin remains
user friendly with a clean UI as we are getting more and more features."

The skin is nuit-de-lune (`~/.config/ez2port/themes/nuit-de-lune`). Its scenes
were written by `source/build.py` through EZ2SKIN's MCP server, and its
pictures were drawn by `source/art.py` (PIL). What the scripts did that
EZ2SKIN could not do:

| the scripts | EZ2SKIN gets |
|---|---|
| art.py draws every picture: moon, crescent, halo, stars, phase strip, rings, glass panels, the whole control deck, callout lines | **N4 drawings**: a project picture made of shapes, drawn by EZ2SKIN |
| art.py recolours the classic play field (hue ranges remapped) | **N4 recolour** on a picture file |
| word strips: the deck's words, the legend, the option names and values, baked as pictures in French | **N5 text plates** + the existing word map (`deck.*`, `Options.*`) |
| a digit strip drawn from P052 | N5: a text plate shows the number |
| a deck of ~60 layers placed in reference units; tabs slid by one link per layer | **N2 folders**: layers grouped, a folder moves (and is linked) as one, and shows only while its conditions hold |
| every lit/dim state is two layers with opposite conditions | **N3 looks**: one layer with "looks different while ..." |
| renders with hand values (`DECK_SAMPLE`: the option card open, a tab, two players) | **N6 pinned values** on the Game page, kept while a recording plays |
| the same deck pasted into four scenes by a function | **N7** copy a folder to another scene; links follow channel names |
| opening the result: never (the scripts rebuild everything) | **N1** open a theme's scene in the editor and save it back |
| place_moon solved a 3D position with `locate` | nothing new: the 3D move gizmo works in a skin (camera locked) |
| relief chosen by size (RELIEF) | nothing new: each logo keeps its own look (copy a logo to reuse it) |

Then **N8** rebuilds nuit-de-lune with them (no Python left in the theme)
and **N9** documents them.

## Rules for the UI (owner: "clean UI")

- A feature shows where it is used and stays out of the way elsewhere:
  folders in the layer list, looks in the inspector's header, drawings on
  the pictures page. Nothing new in the top bar.
- No new window when a page or a section will do.
- New fields use the existing widgets (`section`, `param`, `when_list`,
  `texture_picker`, `combo`).
- Every new piece gets an `app_tests.rs` click test and a ui shot.

## Steps

### N1 Open a theme's scene

- Skin start tab: when the theme already shows a scene for the chosen
  screen/role/mode, "Start from" offers **The theme's scene
  (scenes/X.ez2pack)** first, selected by default. It unpacks the pack
  and opens it with the target set (the scene name kept, so Ctrl+S
  writes the same file).
- The EZ2PORT window's screen row: **Open** next to `[scene.skin] shows
  ...`.

### N2 Folders

- Data: `Layer::folder` (a path, `Pupitre/Gauche`) and
  `Project::folders` (path, x/y offset Params in design pixels, `when`,
  hidden). A folder's offset and conditions apply to its 2D layers
  (plates, logos, text) and its conditions and hiding to every layer, in
  `Project::scene_layers` (after the list copies: a folder's conditions
  are on channels). A folder of a folder adds its parent's.
- Layer list: a folder is a collapsible row (arrow, show box, name); its
  layers are indented under it. 📁 beside + Add: a new folder with the
  selected layer. A layer's context menu: Put in folder ▸ (or a new one),
  Out of the folder; a folder's: move, duplicate, copy, Take apart (its
  layers kept), Delete with its layers.
- A selected folder has an inspector: name (renaming moves its layers),
  offset (Params, linkable), shown when, how many layers.
- Viewport: selecting a folder outlines all its plates; dragging one of
  them (or the arrow keys) moves the folder.
- Format 6.

### N3 Looks

- Data: `Layer::looks: Vec<Look>`: a name, `when` (channel or list-entry
  conditions) and the fields that differ (a JSON patch of the layer's
  kind). The first look whose conditions hold is drawn. Applied before
  the list copies, cached by layer (the patch is worked out again only
  when the layer changes).
- Inspector header: **Look: Normal ▾** (Normal, each look, + New look).
  Editing a look edits the patch: changed fields go in it, a field put
  back to the layer's value comes out of it. The viewport shows the look
  being edited. A look cannot change the layer's words (they are the
  game's to fill).
- Format 6.

### N4 Pictures EZ2SKIN draws, and recoloured pictures

- The "Your images" page becomes **Pictures**: every project picture with
  a thumbnail, its name (renamable: plates and logos follow), and
  + Picture file / + Drawing.
- A file picture: mirror, retro-ize (as now) and **Colours**: hue ranges
  moved to another hue, saturation scaled (the classic field in
  moonlight).
- A **drawing** (`UserTexture::drawing`): its size in design pixels, its
  detail (pixels per design pixel, 2 = the port's HD), its frames (side
  by side; a shape's value may run across them) and its shapes, drawn in
  order: ellipse, box (rounded), star, moon phase, line, scattered stars,
  text. Each has a fill (flat, down, across, round gradient), an outline,
  a glow, or cuts what is under it.
- The drawing editor is a window beside the scene (see Status): the
  drawing large (shapes picked and dragged on it), the shape list (⬆⬇,
  duplicate, delete, eye) and the selected shape's fields.
- Packs carry the drawing's fonts. Format 6.

### N5 Text plates

- `PlateSource::Text` ("Text"): the plate's `words` drawn in a font (a
  file or a built-in), a size in design pixels, a colour or a gradient,
  outline, shadow, aligned in the plate's box. Crisp like every plate,
  drawn with them (over the logos). `{0}` shows the plate's value; game
  words and list words fill as for a digits plate.
- Format 6.

### N6 Pinned values

- Game page, Live channels: a 📌 on a channel keeps its slider's value
  while a recording plays. Unpin all. Editor-only (never saved in the
  scene).

### N7 Copy a folder to another scene

- Copy (Ctrl+C) of a selected folder copies the folder and its layers.
  Paste in another scene recreates the folder; every channel link is
  re-pointed by the channel's name, and a game channel the scene lacks is
  declared. A layer's copy and the templates do the same.

### N8 nuit-de-lune, rebuilt

- Every picture a drawing, every word strip a text plate with French in
  the word map, lit/dim pairs as looks, the deck and the tabs in folders,
  the play field's pictures recoloured, the same screens as before.
- `source/` loses build.py, art.py, mcp.py and verify_play.py (kept
  outside the theme as a backup). README.txt says how to open and edit
  each screen in EZ2SKIN.
- Checked: each scene opens in EZ2SKIN; the game shows it (title, mode
  select tabs, song select with options, result, play, transitions).

### N9 Docs

- EZ2SKIN.md: folders, looks, drawings, text plates, pinned values, open
  a theme's scene. MODDING.md: what format 6 brings.

## Status

| step | state |
|---|---|
| N1 open a theme's scene | DONE 2026-10-02 - skin start tab "The theme's scene", EZ2PORT window Open |
| N2 folders | DONE 2026-10-02 - layer list tree, folder inspector, dragged in the viewport |
| N3 looks | DONE 2026-10-02 - 🌗 Look bar in the inspector, the viewport shows the look edited |
| N4 drawings, recolour | DONE 2026-10-02 - Pictures page, drawing window (ez_render::draw2d), Colours |
| N5 text plates | DONE 2026-10-02 - + Add → ▣ Text plate, the Text section |
| N6 pinned values | DONE 2026-10-02 - 📌 on the Game page's Live channels |
| N7 copy a folder | DONE 2026-10-02 - Ctrl+C/V between scenes, links by channel name |
| N8 nuit-de-lune rebuilt | DONE 2026-10-02 - format 6 packs, no script in the theme (below) |
| N9 docs | DONE 2026-10-02 - EZ2SKIN.md "Skins made in EZ2SKIN alone", MODDING.md 2.11 |

One rule changed while building: the drawing editor is a window of its
own (beside the scene, which keeps playing), not a page - a canvas, a
shape list and a shape's fields do not fit the inspector's column.

## What nuit-de-lune became (N8)

The conversion was a one-off (EZ2SKIN's MCP server, a script kept out of
the theme); the theme as it was, with build.py and art.py, is kept in
`~/.config/ez2port/theme-backups/nuit-de-lune-python-2026-10-02`. Its
README.txt says how to edit each screen.

- Every picture is a drawing: the deck's panel (sections, wells ringed by
  their phases, starry skies), its buttons and their lit looks, the
  turntables' moons and rings, the callout lines, the phase strip (13
  frames, one Moon shape whose Lit runs across them), the rings, the glass
  bars and card, the crescent, the halo, the sparkle.
- The deck is a folder `Pupitre` at its place (160, 382) with `Gauche`,
  `Droite`, `Effets`, `Légende`: a plate per control with two looks
  (Appuyée, Sans emploi) where there were three plates; the words are text
  plates (`{deck.fx1}`, "Platine : {deck.turntable}") in French by the word
  map's `deck.*` swaps. The legend is one style now (the prefix and the
  word were two).
- The mode select (219 layers before, 134 now): a folder per night
  (`Nuits/Nuit N`, `(seul)` / `(duo)` under `P2 Seated`), slid by
  `Menu page` on the folder alone; a mode's moon and names lit by a look;
  the tab bar's words lit by a look.
- The song select: the wheel in `Roue` (hidden while the card is up), the
  chosen entry a look; the levels text plates; the option card a folder
  `Options` of text plates with `{item.name}` / `{item.value}` in French
  by `Options.name` / `Options.value` swaps. One value word has one French
  word now (OFF is "Non" for every option - the strips had "Normal",
  "Aucun" ...).
- The play field: the classic 5KeyMix pictures with the moonlight recipe
  (Colours: three hue ranges), the night's pictures drawings, the verse a
  text plate, the sparkles one picture twinkling by scale.
- Checked in the game (ez2play with the theme alone): title, mode select,
  song select, play, result; and every scene opened in EZ2SKIN.

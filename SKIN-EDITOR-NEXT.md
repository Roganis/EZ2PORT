# EZ2SKIN as a full skin editor - the next roadmap

Where SKIN-EDITOR-ROADMAP.md (A-E done 2026-10-01, removed: DONE-ROADMAPS.md) leaves off. That
roadmap made every screen skinnable, imported the classic screens and the
`.pvi` play field, and gave EZ2SKIN an EZ2PORT window that saves a theme
the port plays. What is left: an author cannot yet try a skin's game
values by hand, the play-field import is incomplete, a few `.pvi` sections
reach no skin, and nothing has been tried on the cabinet or by a second
author. Written 2026-10-01. Each item was checked against the code that
day; "Checked and dropped" lists what turned out to exist already.

The rules do not change (SCENE-RENDERER.md "rules", SKIN-EDITOR-ROADMAP.md
S1-S4, P1-P4):
- game logic stays in C, and a skin only draws;
- faithful mode never loads a skin;
- the port builds C-only, and the library stays optional;
- the scene ABI (`scene/ez2embed.h` ↔ `crates/ez_embed`) is append-only.

## Status

| phase | state |
|---|---|
| F. authoring without the game | DONE 2026-10-01 - F1-F4 below |
| G. the play-field import, complete | DONE 2026-10-01 - G1-G9 (G3's beams rise and fall as the classic's since follow-up 3) |
| H. the `.pvi` sections the port does not draw yet | PARKED (owner N1: no chart the port plays uses them) |
| I. the ranking board with two players | DROPPED - the board never runs for two players (below) |
| J. trial and release | J1, J3, J4, J5 DONE; J2 under wine (below), the cabinet with the finished port's public release (owner) |
| 0. cabinet proof, cabinet-class budget | DEFERRED (unchanged, owner) |

## What was built (2026-10-01)

* **F1** Live channels the game declares slide over the game's own range
  (`ez_game::value_range`); "Game words by hand" fills `{title}`-style
  words without a recording.
* **F2** a list's Stream has a ▾ of every stream the game sends
  (`ez_game::LISTS`, `PLACES` for Live copies) with what its entries are,
  and flags a name the game never sends.
* **F3** recordings ship: `assets/ez2/recordings.zip` (every screen once,
  5KeyMix / 7StreetMix / two-player stages, a Radio session to the
  board), "Samples" in the Game preview, and an imported classic screen
  plays its own. Made by `tools/mkrecs.sh`; the port's recorder writes
  at most 60 lines a second now (a stage was 4 MB).
* **F4** `ez_game::check`: misspelt or kind-swapped channels, unknown
  lists and places, pictures no screen fills, a screen without what it is
  for - listed on Check and on every save, never refused.
* **G1-G9** the play export: every note style (Note style, a new
  per-player value), animated notes / target bar / measure line (beat
  sixths, the panel clock), press beams, a COOL's fast and slow plates
  (Timing, new), the target bar's sway and the bombs' with it (Target
  sway, new), the BGA across the canvas as the port lays it out, the
  port's grade / rate readout ({grade}, {rate}), player two's field
  (`--export-skin play2p`), judgements one at a time (plate groups,
  `latest_in_groups`).
* **J1** the EZ2PORT window clicked through in a test (egui_kittest):
  theme, card, save, Check, play list, budget request, and the classic
  import against the real game when it is there. The file dialogs (zip,
  sounds) and "Try it in the game" are not driven; their theme code has
  its own tests.
* **J3** the sample theme "Fit" (`tools/mksample.sh`, EZ2SKIN's
  `sample_theme` example): every element of every screen and both play
  fields redrawn as a labelled panel of new art, each checked against
  the classic's rectangle; `themes/fit-theme.zip` in the bundle; the
  tutorial is MODDING.md 2.9's "A first skin, end to end".
* **J2** under wine: the mingw build's ez2play.exe with the cross-built
  ez2embed.dll plays the Fit theme's play skin (a fresh prefix, the GL
  backend through wine's OpenGL: "ez2embed.dll up in 34 ms", 1.24 ms a
  frame in the library). The cabinet run is still to do.
* **J5** EZ2SKIN pushed.

## Follow-ups (2026-10-01, after the roadmap)

* **Sample recordings** made again with the port's newest words (Note
  style, Target sway, `{grade}` / `{rate}`, `{song}`); the ez2edit step
  scripts that drive the game's screens say `needs root` and skip without
  it.
* **The game's pictures in the preview** (EZ2SKIN's slot_feed.rs): a
  labelled stand-in at the game's size for each picture slot, or a picture
  or video of the author's; "The song's video" asks `ez2play --song ...
  --auto --fast --bga-out` for a recorded play's own background (a Radio
  stage too: `--song` plays one stage of a course by its name).
* **Press beams rise and fall** as the classic's: `Beam 1..10` per player
  (EZS_SIG_BEAM_1 = 192), the classic skin's own grow and shrink.
* **Note beams**: each note's thin edge lines reach a skin
  (`set_note_beams`, appended) and the play import draws them (Note beams
  up / down).
* **The Fit theme's panels** cover only where each frame's classic art
  shows (alpha, light or dark by the quad's blend), and a held clip is
  sampled until it settles.
* **The EZ2PORT window's dialogs and the game** under test (dialog.rs).
* **Format 3** (J4): plates in a one-at-a-time group; a file says the
  lowest format that draws it.

## F. Authoring without the game

EZ2SKIN already has a Game preview: it plays a recorded run, scrubs it,
plays one screen of the run alone, and declares the game's channels with
"+ Declare the rest". It also has Live channels with a slider and a hit
button for each channel. The gaps:

* **F1. Game values in the game's units.** The Live channels slider runs
  from 0 to 1, so Score, Combo count, Max combo, Grade (0-10), Note skin
  (0-11) and the credit values cannot be tried by hand. A channel the game
  declares should carry its range (in `ez_game`'s channel table, next to
  each channel's help text), and the slider should use it. The same panel
  needs a text box for the words (`{title}`, `{name}` ...), which today
  only a recording supplies.
* **F2. A picker for the list stream.** A list's Stream is a free text
  box (inspector.rs, "Wheel, Categories, Tiers, Ranking, Letters, Lanes
  ..."). Offer the names the game sends: `ez_game::field::list` / `is_list`
  plus the menu lists, each with its item values described from the
  lists table (MODDING.md 2.9). A misspelled stream draws nothing, silently.
* **F3. Recordings shipped with EZ2SKIN.** To make a recording today, an
  author must run the port with `EZ2_SCENE_RECORD`. Ship one short
  recording per screen, plus a 1P and a 2P play run, beside the examples,
  and open the one that matches when the EZ2PORT window imports a classic
  screen.
* **F4. Checks before a save.** Today the EZ2PORT window warns only about
  frame cost (D6). Add warnings, never refusals (S4), for:
  - a link to a channel or stream the game does not send;
  - a play skin with no `Notes` list, and so no notes on screen;
  - a `slot:` other than `bga`;
  - a screen whose skin leaves out what that screen exists to show (the
    result's score, the select's wheel). Leaving these out is allowed
    (S1); the warning just says so.

## G. The play-field import, complete

`ez2play --export-skin play --mode M` (tools/ez2play/skinexport.c) prints
its own list of what it leaves out. Each item below was checked in that
code:

* **G1. Every note style.** The exporter loads the skin with note style
  0 only (`ez2_skin_load(..., 0)`). The port already sends the player's
  pick as `Note skin` (EZS_SIG_NOTE_SKIN, 0-11). Export each style the
  `.pvi`'s `NoteAniTexture` lists, gated `when Note skin is N`. This is
  the last part of S3: scenes replace `.pvi` note skins.
* **G2. Animated parts as clips.** The notes (`NoteAniTexture` frames,
  up to 8), the target bar's cycling marker (6 frames) and the measure
  line's frames are exported as stills (`capture` takes one draw). Bake
  them as looping clips the way the bombs already are.
* **G3. The press bars**, which rise while a key is held. They are not
  exported today; the `Lanes` list's state value (1 down, 2 holding)
  already carries what they need.
* **G4. COOL fast and slow.** Every COOL wears the slow plate: the clip
  starts on the Cool hit, but its plate would need the press's timing,
  and a skin cannot pair one hit with another. DECIDED (owner N2): the
  port sends a "last press timing" value (fast 1 / slow 0), appended to
  the ABI next to EZS_HIT_FAST/SLOW and set on each press's judgement.
  The importer then gives the COOL clip both plates, picked by that
  value.
* **G5. The BGA at its real size.** The `bga` slot is fixed at 640x480;
  a widescreen BGA is wider. Size the slot from what the port draws, and
  export the slot plate to match.
* **G6. Player two's field.** The roles `skin.2p` and `skin.<mode>.2p`
  exist in play.ini, but the exporter builds player one only. Export the
  second field from the `P2 ` lists.
* **G7. The port's grade / rate readout** (the port's own, not the
  `.pvi`'s) is left out. Export it as Digits / a Grade-picked plate.
* **G8. Only the latest pop.** Judgement and combo clips can overlap,
  while the classic shows only the newest. Add a "one at a time" option
  to clips started by hits (a new hit cuts the running copy short), so
  the import matches without tricks.
* **G9. The target bar's sway.** skin.c `target_sway` moves the bar by
  ±2 px over a 960 ms period, unless FIX TARGETBAR is on. The beam's
  clamp and the bombs' row move with it. The export takes the bar into a
  still and the bombs at a fixed row. Have the port send the sway's
  offset as a value (the option already decides whether it is zero), and
  link the bar and the bomb layers' y to it.

## H. The `.pvi` sections the port does not draw yet

ez2/pvi.h skips these sections by name: ComboGauge, Effector,
SpecialNote, PuzzleNote, ComboEffect, PlayerSide and AudienceRating
(MODDING.md rule 12). Today they reach neither the classic screen nor a
skin. The order for each section:
1. parse it;
2. draw it the classic way;
3. send its data to a skin, with new ABI words appended (MODDING.md 2.9's lists);
4. import it (G).

PARKED (owner N1, 2026-10-01): no chart the port plays uses special
notes, puzzle notes or the effector. Take this up again only if such
charts arrive, together with the session that owns `pvi.c` /
`scene/skin.c`.

## I. The ranking board with two players

DROPPED (2026-10-01): built, then found unreachable and reverted. The
board never runs for two players - every runner guards it with
`countListA() < 2` (main.c, "neither face runs for two players"), and the
original's own two-player session goes result > modeintro > select - so
rank_column's two-column half is never shown. The work did find that
`--players 2` left player two unseated for the rest of a command-line
session (it then ran the board and the name entry); that is fixed.

ranking.c uses other geometry when two players are seated (base 129 /
edge 451 / pin 138, against 189 / 465 / 92). screens/ranking.ini and its
import model only the one-player board. The port already sends `P2
Seated`, so the work is: a second set of rows in ranking.ini gated on
it, and the same in the exporter. Verify against a classic two-player
board as the one-player one was.

## J. Trial and release

* **J1. Click through the EZ2PORT window** in a running editor:
  - make a theme, import a screen, save it, put it on the play list;
  - set a sound, check the budget;
  - try it in the game (live reload);
  - export and import a zip.

  The theme code under the window is tested, and the same chain passed
  from the command line; nobody has used the window itself yet.
* **J2. `ez2embed.dll` under wine and on the cabinet**, with a skinned
  play screen. It cross-builds, but no one has run it since phase E.
* **J3. A sample theme and a short tutorial** in the bundle. release.sh
  ships no theme today. DECIDED (owner N3): the sample is a NEW design
  that keeps the classic's placement and size. Every element sits in the
  rectangle the classic gives it, on every screen and the play field,
  with new art. It shows how well a scene fits the game's layout. Build
  it on the imports (C): keep each layer's position and size and replace
  its look. Check it by comparing each layer's rectangle against the
  import's, and with screenshots side by side with the classic. The
  tutorial should be one screen end to end (MODDING.md 2.9 is the
  reference, not a walkthrough).
* **J4. A version upgrade path** before the first format change.
  PROJECT_VERSION is still 2 and the gate only refuses newer files;
  the first bump needs an upgrader for version 2 projects. Mind the
  trap: Project::from_json must not go through serde_json::Value.
* **J5. Push EZ2SKIN** to the fork. DECIDED (owner N3): pushed when
  the work is in a good state, at the implementer's judgement.

## 0. Cabinet proof (still deferred)

This is unchanged from SKIN-EDITOR-ROADMAP.md: the cabinet run, and a
baked-video fallback for when the governor gives up. The budget the
EZ2PORT window shows is timed on the editor's own GPU; a cabinet-class
figure needs this phase.

## Checked and dropped (2026-10-01)

* **A game-feed preview in the editor.** It exists: the Game preview
  panel, with play/pause, a time slider, a loop, one screen alone, and
  the game's channels.
* **Aspect previews.** They exist: the viewport's aspect picker (16:9,
  4:3 ...).
* **The note style as a channel.** It exists: `Note skin` (0-11) and the
  `Style` signal. What remains is the import, G1.
* **The EZ2PORT window on the web.** A browser build cannot reach the
  game's config folder, and the zip export covers sharing. Not planned
  unless asked.

## Order

1. F1, F2 and F3 first, so every later item can be tried in the editor
   without the game running.
2. G1, G4, G8 and G9, since they matter most for an imported play skin to
   look right.
3. The rest of G, with I alongside.
4. J1-J3 before handing EZ2SKIN to another author.
5. J4 when a format change is due.

H is parked (N1).

## Owner decisions (2026-10-01)

* **N1.** No chart the port plays uses special notes, puzzle notes or
  the effector: H is parked.
* **N2.** COOL fast and slow (G4): the port sends a "last press
  timing" value.
* **N3.** EZ2SKIN is pushed at the implementer's judgement (J5). The
  sample theme (J3) is a new design that keeps the classic's placement
  and size, so it shows how well a skin fits.

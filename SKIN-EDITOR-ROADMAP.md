# EZ2SKIN as the skin editor - roadmap

Where SCENE-RENDERER.md (steps 1-5, done) leaves off: from scenes BEHIND
the port's screens to SKINS that ARE the screens, authored end to end in
EZ2SKIN. Written 2026-09-30 from the owner's answers the same day.

## Status (kept current as phases land)

| phase | state |
|---|---|
| A. a skinned screen is the scene's alone | not started |
| B. notes and the play field by scenes (the .pvi's replacement) | not started |
| C. start from the classic | not started |
| D. EZ2SKIN replaces ez2edit for skins | not started (the Game preview, step 5, is its first piece) |
| E. packaging | not started |
| 0. cabinet proof, baked-video fallback | DEFERRED (owner: the cabinet's GPU can be upgraded) |

## The owner's decisions (2026-09-30)

* **S1. A skin replaces ALL of a screen's classic assets.** Not element by
  element: a skinned screen draws nothing of the classic skin. A skin that
  shows less (no score, no combo) is a stripped-down variant, and that is
  the author's choice - the port does not check what a skin keeps.
* **S2. EZ2SKIN fully replaces ez2edit for skins.** ez2edit stays the
  classic / OG skin editor (clips, manifests, text plates, the composer);
  a skin author never needs it.
* **S3. Scenes eventually replace the `.pvi` note skins.**
* **S4. The cabinet is not the gate.** A heavy scene is never refused;
  the frame budget governor's fallback at run time is enough, and the
  editor warns (phase 0 deferred - the cabinet's GPU can be upgraded).

What does not change (MODDING.md section 5, SCENE-RENDERER.md "rules"):
the game's logic, timing and rules stay in C and the port computes every
position and moment - a skin only draws; a skin never carries the game's
words, it shows the ones the port sends; faithful mode never loads a
skin; the port stays C-only to build, the library is optional, and a
screen with no skin (or a skin that fails) is the classic screen.

## What S1 changes

Steps 3-4 HAND OVER pieces (the field with `EZ2_SCENE_FIELD`, the
backdrop with `[scene.background]`) and the port draws the rest over
them. Under S1 a skin takes the whole screen, so:

* the port must send EVERYTHING a classic screen shows, as data - the
  skin decides what to draw of it. The classic manifests are the
  inventory: every role is something drawn, driven by some state
  (screens/*.ini: select 100 roles, result 81, mode select 37, ranking /
  name entry 22, title 12, the clip screens 1-3 each; the play screen's
  `.pvi`);
* the per-element handover and its "same information" check (proposed
  in chat) are dropped, and drawing OVER the port (need 9) is only for
  `[scene.background]`, which stays as the lighter option;
* sounds are assets too: a skin brings its own (P1 below, accepted).

## Phases

### A. A skinned screen is the scene's alone

* **A1. `[scene.skin]`** in a theme's screen manifest: the whole screen.
  The port runs the screen's logic, draws none of its art, clips, plates
  or text, and feeds the scene. `[scene.background]` stays for a scene
  behind the classic screen. Players see skins with `Scenes = on`.
* **A2. The screen inventory, screen by screen.** For every role of the
  classic manifest, the state that drives it becomes a channel, a word or
  a stream in ez_game's vocabulary (append-only, ids shared with
  scene/ez2embed.h). Already sent: the menu's item / count / position /
  scroll / page and move / decide / back, the song's words, the result's
  grade / score / max combo / rate / gauge / cleared. Missing, e.g.: the
  select's countdown, option panel state (speed, fader, panel, note style,
  order), the difficulty page's charts, credits and coins, the result's
  KOOL..MISS counts and new-record flags, the ranking table, the name
  entry's cursor and letters, the mode select's locks. A checklist per
  screen, done when every classic role has its data.
* **A3. Lists and images through the ABI.** Streams for lists like the
  field's (the song wheel's entries with title / level / tier per copy,
  the ranking rows, the result's per-player stats), and the words per
  copy they need; image slots the port fills (need 11): the jacket, the
  card art, and the live BGA frame - a skin places, frames or warps the
  BGA.
* **A4. The play screen themeable.** `screens/play.ini` with
  `[scene.skin]` per mode (every key mode, and two players); `EZ2_SCENE`
  / `EZ2_SCENE_FIELD` stay as developer switches. Everything the play
  screen shows is sent (most already is: combo, gauge, score, rate,
  grade, judgements, lanes held, the field, bursts; missing: stage /
  song info plates, the options in force, the ready count, stage clear /
  fail as states, the BGA frame).
* **A5. Hits that carry a lane and a player, readable per copy** (need 2)
  - per-lane effects without one channel per lane.

### B. Notes and the play field by scenes (the .pvi's replacement)

Step 3's field streams already place notes, long notes, beams and lanes
where the port computes them. To replace a `.pvi` (S3), a skin must cover
every section the port draws from one:

* parsed today (ez2/pvi.c): General, Track, KeyPanel, RubyKeyPanel,
  Judgment (KOOL..MISS, FAST / SLOW), Score, GrooveGauge, RubyGauge,
  MeasureLine, TargetBar, the bombs (Cool, Good, LongNote), CoolCombo /
  MaxCoolCombo, PressBar / PressKey;
* not yet parsed (MODDING.md rule 12, another session's): ComboGauge,
  Effector, SpecialNote, PuzzleNote, ComboEffect, PlayerSide.

What that needs from the library: note kinds per copy (special, puzzle,
long head / body / tail), the measure line and target bar as streams,
key panel states per lane, bombs as a stream (bursts are the start), the
turntable / pedal / effector lanes per mode, and **the player's note style
as a channel** - a skin carries its note-style variants and the player's
option picks one, as `.pvi` files do today. The port keeps the scroll,
the judgement windows and every position: faithful timing is untouched.
Coordinated with the session that owns `pvi.c` / `scene/skin.c`.

### C. Start from the classic

A skin replaces everything (S1), so an author should not start from a
blank canvas. **An importer builds an EZ2SKIN project from a classic
screen**: every role of its manifest (or `.pvi` section) becomes a layer
at the same design-space position, with the game's art converted
(`.abm` / `.dds` to PNG, need 12) and each layer linked to the channel
that drives it (A2). The result looks like the classic screen and is
every author's template (need 21) - restyle or strip from there.
Needs design-space 2D layers first (D3).

### D. EZ2SKIN replaces ez2edit for skins

* **D1. The theme workflow in EZ2SKIN**: make a theme, its card
  (`theme.ini`), its screens and each one's skin, save a scene into
  `scenes/` and write its `[scene.*]` role; export / import the theme
  zip; enable it in settings.ini. The INI writing follows ez2edit's rules
  (core/screens.c: comments kept, sections appended) - the scene roles
  only, which are the theme's own.
* **D2. Previews against the real game.** Done: recorded runs
  (`EZ2_SCENE_RECORD`, step 5). To come: **live reload** (need 18) - the
  running port re-opens a scene when EZ2SKIN saves it - and "try it in
  the game" (`ez2play --start <screen> --theme <dir> --scenes on`), since
  ez2edit's in-process live screen cannot be hosted by a Rust editor
  without linking the port.
* **D3. 2D layers in the port's design space** (need 7): 640x480 plus the
  widescreen columns, pixel positions, the left / center / right / cover
  anchors of WIDESCREEN.md section 4.
* **D4. Game component kits**: a combo counter, a judgement pop, a gauge,
  score digits, a song-wheel entry, a key panel - presets built from
  ordinary layers and the game's channels, for the common pieces.
* **D5. Sounds** (P1, accepted): the screen's sound roles (decide, move and the
  rest of its manifest's `[sound.*]`) pointed at the skin's files - the port plays them on
  its own events, so their timing stays the game's.
* **D6. Budget warnings** (S4): the scene's cost at the port's resolution
  and a preview of the governor's half-size / half-rate levels - warnings,
  never a refusal.

### E. Packaging

* A theme's scenes as `.ez2pack` with their assets; a format-version gate
  (the port refuses a scene newer than its library) - need 19.
* `ez2embed.dll` built (x86_64-pc-windows-gnu) and shipped with the
  port's Windows builds.
* `Scenes` on the TEST MENU's port settings page, for operators.

### 0. Cabinet proof (deferred)

The step 1 cabinet run and a baked-video fallback (a scene exported as
the theme's `.mp4` for the screen's movie role, used when the governor
gives up). Deferred by the owner: the cabinet's GPU can be upgraded.

## Order

A1-A2 on the smallest screens first (the clip screens, then title and
mode select) to settle the skin mode and the inventory's shape; D3 and C
right after, so every later screen is imported rather than drawn from
nothing; then A2-A3 through the song select, result and ranking; then
A4-A5 and B (the play screen, the largest); D1-D2, D4-D6 and E alongside
as each becomes useful.

## Proposals - ACCEPTED by the owner (2026-09-30)

* **P1. Sounds come with the skin** (D5): a skin supplies the files, the
  port keeps playing them on its events. Scenes stay silent.
* **P2. The test menu is never skinned** - it is the operator's screen
  (the composer already refuses a scene there).
* **P3. Credits and coins are data like the rest** (A2): a skin that
  leaves them out is a stripped-down variant (S1), even on a cabinet in
  coin mode.
* **P4. `[scene.skin]` is a new role**, not `[scene.background]` with a
  flag: the two stay distinct, and a manifest with both uses the skin.

# The Skin Tree - a theme's screens as a graph, with skips and variants

The owner's sketch (2026-10-03): a new EZ2SKIN window showing the theme's
way through the game as a tree - Warning, a transition, Attract, a
transition, Mode select ... - where a right-click on a link offers **New
scene…** (from a list of models: attract, tutorial), **Paste**, **Import
from…**, so a modder builds "Attract → Tutorial" or "Attract → Song select"
as they want. And: a way to change what a screen DOES - the example being
the song select's difficulty tab. Written 2026-10-03; each item was
checked against the code that day.

## The owner's decisions (2026-10-03, MODDING.md 5.2)

* **R1. A theme may SKIP game screens**, not only insert its own. A skip
  that leaves the session without something it needs (the mode select's
  mode) names the default it uses instead. Amends decision 1.
* **R2. A theme may pick a VARIANT of a C screen's step** from a list the
  port defines and tests. Not a script: a new variant is new C, written
  when a modder asks for it. Amends decision 7.
* **R3. The first variant: the song select without its difficulty page.**
  The wheel already chooses the tier (B2 / B4 step it while browsing,
  `m4458d0`, tools/ez2play/select.c:3950), so the page is redundant: the
  confirm goes straight to the game at the wheel's tier.

Unchanged: faithful mode reads no flow file, so it has no inserts, skips
or variants (decision 2); the four screens' logic stays C (decision 7 -
a variant is C too); a theme still carries no words (decision 8).

## Status

| phase | state |
|---|---|
| A. the port: skips | DONE 2026-10-03 - as below, with the differences noted |
| B. the port: variants | DONE 2026-10-03 - `[select] difficulty = page \| none` |
| C. EZ2SKIN: the flow model | DONE 2026-10-03 - as below |
| D. EZ2SKIN: the Skin Tree window | DONE 2026-10-03 - EZ2SKIN.md "The Skin tree" |
| E. docs | DONE 2026-10-03 - MODDING.md 2.5, screens/flow.ini, EZ2SKIN.md |

What A and B became (2026-10-03):

* ez2/flowspec.{h,c}: `[skip.X]` (`EZ2_FLOW_SKIP`, its `screen =` is its
  point, `mode =`, `name = last | none` as `name_rule`), `[screen] key =
  value` variants (`ez2_flow_variant`, sixteen; a later file replaces),
  `ez2_flow_skippable`, `ez2_flow_check` / `ez2_flow_variant_check` (the
  reason, in English), `ez2_flow_variant_get`. EZ2_FLOW_MAX 16 -> 32.
* tools/ez2play/flow.c: themes are read LOWEST first now, so the highest
  theme's variant wins (inserts at one point therefore run lowest theme
  first); refused entries are printed once at load; `flow_skip`,
  `flow_variant`, `flow_variant_is` - all 0 in faithful mode.
* main.c asks `flow_skip` at every A2 point. **The name entry's skip is
  `name = last`, not `card`**: the port's carried name is the one typed
  earlier in the credit (`credit_name`), not a card's. A skipped mode
  select with two seated and a one-player `mode =` runs the screen
  (`mode_seats_two`, the two-player graph moved to file scope in title.c).
* select.c: `straight` - the white key's confirm on the wheel after the
  page's own gates, the clock's end confirms (CV2's arm), the deck's white
  keys say PLAY.
* Tests: tests/test_flowspec.c (30 checks) and tests/test_flow.py
  (`flow_played`): an oracle script drives a credit - warning and mode
  select skipped, B4 + B1 plays the HD chart at once, a select skip
  refused; with `page` one B1 plays nothing; faithful mode runs the
  warning and prints no flow line. The `ez2play --list-points` dump C2
  asks for is not built yet.

What C became (2026-10-03):

* The port's points are ONE table, `ez2_flow_points` (ez2/flowspec.c):
  every screen a credit meets, in order, with its hooks (before / after /
  overlay / skip) and what a skip needs. `ez2_flow_skippable` and the
  insert check read it - an insert where nothing runs (after the ranking,
  after the ending, an overlay off the play) is now refused and printed,
  where it used to load and never fire - and flow.c says once if a call
  site names a point the table lacks. `ez2play --list-points` prints it.
* EZ2SKIN `ez_game::flow`: `Flow` (sections in file order; an unknown
  section kept as text in place; the theme's own prelude kept, a header
  written when it has none), `Entry` / `Kind` (insert, overlay, skip),
  variants (`VARIANTS`, the port's k_variants), `check` / `check_variant`
  (the port's refusals), `SPINE` (with a `Branch` per point for D) - and
  the test `the_spine_matches_the_port` runs `ez2play --list-points`
  (EZ2PLAY, or ../port/build/ez2play) and compares every line.
* MCP `get_theme_flow` / `set_theme_flow` (skip, unskip, insert, overlay,
  remove, variant), refusing what the game would ignore.

What D became (2026-10-03): crates/ez_app/src/skin_tree.rs - the window
(🌳 Skin tree on the Theme page and the start window's skin tab), node
states, the menus of D2 and D3 (with the details panel under the picture
holding the same actions and the When / Once checkboxes), New scene… from
`ez_game::flow::MODELS` (Tutorial, Attract, Notice, Blank skin - phases and
no words; the look is the `[scene.skin]`), Paste, Import from…, Play from
here (`try_command`). `theme::manifest_for` lets a skin target the theme's
own screen. Tests: skin_tree's kittest (skip with a mode, the variant, a
Tutorial after the title, its conditions, the title refused a skip, play
from here; shot target/ui-shots/skin-tree.png) and ui_tour's
tour-15b-skin-tree. Not built: the per-node thumbnails (a node says
"skinned" instead), and a dragged layout.

## What exists (checked)

* **The flow file** `screens/flow.ini` (ez2/flowspec.h, tools/ez2play/
  flow.c, MODDING.md 2.5): `[insert.X]` with `screen =`, `before =` /
  `after =` a point (title, mode, select, play, result, gameover, ending),
  `when =` (solo, duo, credited, freeplay, first_stage, later_stage,
  mode:<name>), `once =`; `[overlay.X] on = play`. Sixteen at most.
  Points are called from tools/ez2play/main.c (1343-1353, 1685-1757,
  1905, 1927, 2056-2059).
* **A custom screen** is a manifest run by `run_screen_spec`
  (tools/ez2play/screens.c:777) - clips, sounds, text plates, phases,
  `press` - and it takes a `[scene.skin]` like any other screen, so an
  inserted screen can be an EZ2SKIN scene and nothing else.
  `screens/tutorial.ini` is the shipped example, inserted by nothing.
* **The way between screens** (MODDING.md 2.10) already has per-screen
  rules; T2 already drops the classic timed holds under a theme
  transition unless skinned.
* **EZ2SKIN** knows the screens as a flat list (`ez_game::theme::SCREENS`)
  and does not read or write `flow.ini` at all.
* **The song select**: phase 0 the wheel, phase 1 the difficulty page
  (select.c:3877 opens it on a white key, :3950 the black keys step the
  tier on the wheel too). CV2Mix already confirms straight from the wheel
  (select.c:3904), and the Radio four and CV2 already confirm straight
  when the clock runs out (select.c:2427). The deck already has
  `EZS_ACT_PLAY`.

## Phase A - the port: skips   [DONE 2026-10-03]

**A1. `[skip.NAME]` in the flow file.** ez2/flowspec.h gains a third kind
beside insert and overlay:

    [skip.no_mode_select]
    screen = mode            ; a skippable point (table below)
    mode   = 5KeyMix         ; what the skipped screen would have decided
    when   = solo            ; the same conditions as an insert (optional)

`when` and `once` work as for inserts, so "skip the result after the
first stage" is `screen = result` + `when = later_stage`. A theme's
skips add to the port's file like its inserts. Parsing refuses an
unknown screen or a missing required default, and says so on stdout.

**A2. What can be skipped, and what each skip supplies.**

| point | skippable | the skip supplies |
|---|---|---|
| warning, warningshort | yes | nothing |
| title (attract) | **no** - the credit gate, coins, the test menu's way in | - |
| mode | yes | `mode =` (required; a mode for one player - player two can then join only on the title) |
| modeintro, interlude, eyecatch | yes | nothing |
| channel select (Radio) | no - it is the Radio modes' song select | - |
| select, play | **no** | - |
| result, totalresult | yes | nothing (the score is still kept and written) |
| ranking (the Radio scroll) | yes | nothing |
| name | yes | `name = last` (the name typed earlier this credit, else no write) or `name = none` (no write) |
| gameover, ending | yes | nothing |
| test menu | never (P2) | - |

**A3. main.c honours them** at each call site: one
`flow_skips(point, &ctx)` before the runner, and the default handed on
(the mode buffer the mode select would have filled). The session machine
is untouched - a skip removes a screen, never a step.

**A4. Tests**: test_flowspec.c - parse, refuse, `when` / `once` on
skips; an ez2play `--auto` run with a theme that skips the mode select
and the result reaches play on the default mode (the trace has no
`modeselect` and no `result`).

## Phase B - the port: variants   [DONE 2026-10-03]

**B1. `[select]` in the flow file** - the rules file, not the skin's
manifest, because a variant is behaviour:

    [select]
    difficulty = page        ; page (the original) | none (R3)

Read once with the flow file; faithful mode = `page` always. One
variant table in ez2/flowspec.h (`ez2_flow_variant`, name → value) so the
next screen's variants reuse it.

**B2. `difficulty = none`** in tools/ez2play/select.c:

* A white key on the wheel (phase 0) confirms the cursor's song at
  `st->tier_chart` - the CV2 arm (:3904) with the tier, DECIDE sounding,
  `fade_leave`. Same gates as the page's open: FX1 and both STARTs up,
  the option layer closed (its white keys still confirm the options).
* The clock's end confirms directly, as the Radio four do (:2427).
* No `phase = 1` ever, so `Menu page` stays 0 and `rank_on` is FX4's
  alone; a skin's difficulty card simply never shows.
* The deck says so: white keys `does = EZS_ACT_PLAY` on the wheel.
* Two players share one tier (as now), so nothing changes there.
* Not in the Radio modes or CV2Mix (they have no page already).

**B3. Tests**: an auto select with `difficulty = none` picks the
wheel's tier (B4 once from NM, confirm → the HD chart); the scene trace
shows no phase 1; the deck's recording shows PLAY on B1/B3/B5.

## Phase C - EZ2SKIN: the flow model   [ ]

**C1. `ez_game::flow`** - the Rust twin of flowspec: inserts, overlays,
skips, variants; parse and write. EZ2SKIN owns the theme's
`screens/flow.ini` once it has saved it: it writes a header comment
(like the port's) and keeps any section it does not understand as text,
in place, so hand edits survive.

**C2. The game's spine** - a table in ez_game, beside `SCREENS`, of the
order the port runs (main.c), with its branches: the stage loop (select
→ play → result → ranking/name → interlude → back to select), Radio's
channel select and total result, game over on a death, the two-player
arm (no ranking, mode intro between stages), the test menu off the title.
Each node: its point name, skippable or not, the defaults a skip needs,
the variants it has. A test checks it against `ez2play --list-points` (a
new one-line dump of main.c's points), so the two cannot drift apart.

**C3. MCP**: `flow.get` / `flow.set` (inserts, skips, variants) next to
the skin tools, so the theme's flow can be built and checked like a skin.

## Phase D - EZ2SKIN: the Skin Tree window   [ ]

**D1. The window.** 🌳 Skin tree, opened from the Theme page and the
start tab. The spine left to right, the stage loop drawn as a loop back,
branches below their point. A node shows:

* **classic** (grey), **skinned** (the skin's thumbnail), **skipped**
  (dashed, struck through, its default as a badge: "→ 5KeyMix"),
  **inserted** (the theme's colour; `once` as a badge);
* a ⚙ when a variant is not the original ("no difficulty page");
* double-click opens it to edit (the skin, or an inserted screen's scene).

Each link carries a ◆ - its transition. Clicking opens that screen's rule
in 🌗 Between screens (the default way when it has none). An insert with
`when` hangs as a fork labelled with its conditions ("solo, 1st credit").

**D2. Right-click on a link** (between two screens):

* **New scene…** - a model: *Tutorial* (text pages, wait for a key),
  *Attract* (a clip / scene loop on a timer, any key leaves), *Notice*
  (one card, press START), *Blank skin* (a `[scene.skin]` only). It
  writes the manifest and the `[insert.X]`, then opens it.
* **Paste** - a copied inserted screen (its manifest, its scene, its
  insert).
* **Import from…** - an inserted screen from another theme, with its
  files.

**D3. Right-click on a node**: *Skin it / Open*, *Skip* (asks for the
defaults A2 needs; refused on title, select, play, channel select, test
menu - greyed with why), *Unskip*, *Steps…* (the node's variants as
dropdowns: Song select → Difficulty page: *Page (original)* / *None -
play from the wheel*), *Conditions…* (`when`, `once`), *Copy*,
*Delete* (inserts only).

**D4. Previewing a path**: "Play from here" runs the port from that node
with the theme (`--start`), as the Screen page's "Try it in the game".

**D5. Tests**: the kittest harness clicks a New scene… → Tutorial after
the title, a Skip on the mode select (default 5KeyMix), the difficulty
variant, saves, and the theme's flow.ini is the golden; ui_tour shot.

## Phase E - docs   [ ]

MODDING.md 2.12 (skips and variants), the flow.ini header, EZ2SKIN.md
"The Skin Tree", and this file to DONE-ROADMAPS.md when it closes.

## Order

A and B are independent port work and come first (each is small and
useful by hand-written ini); C before D. B before D3's *Steps…*.

## Open (ask the owner when met)

* Which variant next - candidates seen in the code: the option layer as
  its own page vs on the wheel, the name entry's wheel vs a keyboard
  grid, the result's hold length. None is wanted yet.
* A skipped title with free play (straight into the mode select) - the
  table says no; ask if a cabinet-less theme wants it.

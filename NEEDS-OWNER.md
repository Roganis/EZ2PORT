# Things that need the project owner

Written while working the roadmap unattended. Everything here is a decision
or an observation only someone with the cabinet, the hardware, or the
project's intent can settle - I have deliberately NOT guessed at any of them.

Newest first within each group. When one is settled, fold the answer into the
code or the doc that needs it and delete the entry.

---

## THE SHORT VERSION, 2026-08-31

Six open items, in the order I would take them:

| # | What | What it costs | What it unblocks |
| --- | --- | --- | --- |
| A | **A live trace of one finished 3-stage set** | one credit, one run | settles where the TOTAL RESULT screen goes (below), and the flow either side of it |
| B | **A live trace of an EZ2Catch and a scratch stage** | two credits | confirms the paddle model, and the note-reskin trigger below |
| C | **Decide: build the in-game option panel, or park CV2's speed** | a real UI, or nothing | the CV2 scroll rate is wrong until this is built - see below. No other mode is affected |
| D | **Three feel calls only you can make** | a few minutes each | the result screen's 8 s (item 1), the catcher's keyboard speed (item 2), which Catcher art the cabinet shows (item 3) |
| E | **Say whether the cabinet test pages are wanted** | small | SOUND TEST and GAME OPTION; the rest are cabinet hardware and worthless on a PC |
| F | **PuzzleNote's trigger** | probably falls out of B | a per-note texture swap the port cannot turn on without knowing what turns it on |
| G | **Play 7dolls and listen for a gap** | one song | whether four self-inconsistent samples play on the cabinet - if they do, our .ssf rule is too strict |
| H | **Start EZ2CATCH and say which fruit the notes are** | one look | the default noteskin - the game's own default names a .pvi that does not ship, so I cannot derive it |
| I | **Match the cabinet's 5Radio channel-tag bug, or fix it?** | a decision | the radio result's channel tag - the original sends mode 6 to a directory that may not hold its channels |

**A and B are the same evening's work** and between them settle three of the
six. If you only do one thing, do A.

Nothing here is blocking ordinary progress - everything else on the roadmap
is either done, verified, or deliberately parked with its reasoning written
down in `GAMEPLAY-AUDIT.md`.

---

## 1. Does the result screen sit for eight seconds on the cabinet?

`ResultDirector::update2` @0x451550's case 4 leaves at `f2c48 >= 0x1e0` -
480 ticks, which is eight seconds if the counter is one per frame at 60 Hz.
Nothing I can read says the counter IS per frame; it is bumped in the shared
tail of update2, and update2's own call rate is the screen driver's
(@0x401930, `wip/screenrun.cpp`). Eight seconds feels long for a result you
can skip with any button, and 780 ticks for the battle transfer would be
thirteen.

**What would settle it:** time the real machine's result screen from the
fade-in to when it leaves on its own, without touching anything. If it is
about eight seconds the reading is right; if it is nearer four, the counter
runs at half rate and both numbers halve.

The port uses 480 today. It is skippable, so a wrong reading is a mild
annoyance rather than a blocker.

## 2. EZ2CATCH's paddle speed on a keyboard

m46d360 @0x46d360 takes the turntable's `delta` and puts it through
`v = (5 > v) ? v*v*6 : v*30`. A cabinet feeds a real spin; a keyboard has
one bit, so the port holds `delta` at 1 while a scratch key is down, which
the curve turns into 6 px a frame - about 0.85 s to cross a seven-lane
field.

**What would settle it:** play a catch chart and say whether the catcher
moves too slowly, too fast, or about right. There is no decomp answer here -
the game never had to map a key to a spin - so this is a feel call and it is
yours. The number is one constant in `ez2play.c` (the `v = 1.0f` in the
paddle block).

## 3. Which Catcher does the cabinet show?

The catch tree ships `Catcher1` .. `Catcher7`. The port draws Catcher1. The
cabinet presumably picks per player or per option and I have not found the
selector in reconstructed code.

**What would settle it:** whether the character differs between 1P and 2P,
or changes with an option - and if so which one. Cheap to wire once known.


## The TOTAL RESULT screen - where does it go?

`TotalResultDirector` (@0x454990 / @0x4546e0 / @0x454800) is fully decoded -
state machine, 18-second timeout, asset manifest, and the whole `.str` cell
map - and written up as the eighth pass of `GAMEPLAY-AUDIT.md`. It could be
built in an afternoon. What is missing is the one thing the binary will not
tell us cheaply: **when does the cabinet show it?**

`createTotalResultDirector` @0x455ad0 has no `call` site in `.text` and
appears in no table; it is created through the `KRuntimeClass` name registry
by a screen-flow dispatcher that has not been reconstructed. The only clue
found is that the ranking screen takes a different exit when
`g_elemCount >= 2` (`../src/rankingtick.cpp:206`), i.e. for multi-stage
sessions, and likewise for the course modes.

**What would settle it:** either a live trace of the cabinet finishing a
full 3-stage set (which screens appear, in order, between the last stage's
result and the attract), or the decomp side reconstructing the flow
dispatcher. A trace is the cheaper of the two and the port session can run
one - it just needs to be a real finished set, not a quit.

Until then the port shows Result -> Ranking and skips it, which is what it
has always done.

## The in-game OPTION PANEL - it now owns the CV2 scroll rate

Audit finding 6 filed the forty-slot option table as "a feature, not a
correction", to be built from the panel outward rather than bolted to a spare
key. That judgement was right at the time. Finding 27 changes the stakes: the
CV2Mix scroll rate is `g_panelRateLadder[slot->f4e0]`, and `slot->f4e0` moves
**only** through that option table. So the panel is no longer only a missing
feature - it is the reason CV2's speed dial cannot be made correct.

Nothing is being guessed at in the meantime: the port's CV2 speed still runs
the effector's own index and ladder, which is wrong, and `ez2/speed.h` now
says so at length rather than quietly describing the wrong thing.

**What I need from you:** whether to build the option panel properly - it is
a real UI, the cabinet reaches it with a button combination during play, and
getting the input right probably wants a live trace - or whether to leave
CV2's speed as it is and treat this as documented-and-parked. It only affects
CV2Mix; every other mode's speed comes from `g_speedPercent` and is correct.

## And a smaller one: the cabinet TEST pages are low value

The test menu's five greyed rows are VIDEO TEST, LIGHTING TEST, SOUND TEST,
BOOKKEEPING and GAME OPTION. Having read what they hold, none is worth much
on a PC: video and lighting are cabinet hardware, bookkeeping is coin
counters, and GAME OPTION is exactly two settings - `CreditCoins` (0/1/4/5
coins per credit) and `AdvSound` (a 0/1 flag) - written back into `EZ2AC.ini`
(`TestGameOptionSink::onMenu` @0x474ee0). SOUND TEST is the only one with any
use.

I have not built any of them, and I have deliberately not written anything to
your `EZ2AC.ini` while you are away. Say the word if you want GAME OPTION or
SOUND TEST anyway.

## Does 7dolls sound complete on the cabinet?

`sound/7dolls/sl04.ssf` and `sl06.ssf` (and the same two under `7dolls2`) are
the only four samples of the shipped 179,542 whose headers contradict
themselves: 3 channels at 24 bits with a block_align of 6, where three 24-bit
channels give 9, and a byte_rate that matches neither. They are not
truncated - the declared data length matches the file byte for byte - and no
read offset makes the fields line up, so it is not a header variant we are
missing. The port rejects them, and has done since before this sweep.

**Every 7dolls chart's `.ezi` references both**, so this is two silent
keysounds in that song rather than two unused files.

**What I need from you:** play 7dolls on the cabinet and listen for a gap. If
the original plays them, our parser is stricter than the game and should be
loosened for this shape; if the original is silent there too, we match it and
nothing needs doing. One song, one listen, and it settles which.

I have not guessed. Loosening the consistency rule on a format with no magic
number is how a parser starts accepting junk, so it wants evidence first.

## Which noteskin does default EZ2CATCH show on the cabinet?

You said the default character is right but the noteskin is not. The character
is right for a reason I can see - `CatchPlayer`'s loader
(`../src/playersink.cpp:78`) reads `Catcher1` - but the NOTE skin comes from
the `.pvi`, and which `.pvi` is chosen leads somewhere I do not want to guess
at.

The prefix is built in the song select
(`../src/songselectupdate2.cpp:440`):

    (the original statement is not quoted here)

and `CatchPlayer` completes it as `"%s.pvi"`. Both globals are reset to **0**
by `resetGlobals430b50` @0x430b50 (`../src/gamestate.cpp:230`), and the only
things that move them are option steppers inside `inputEZ2Catch` @0x43a150
(the writes are at 0x43a956/0x43a95e and 0x43a983/0x43a98b - I checked every
reference in `.text`, and there are no others).

So the default prefix is `STYLE_ez2catch0_0.pvi` - **and no such file ships**.
The tree carries `STYLE_ez2catch1_0` through `ez2catch10_6`. On the cabinet
that load must fail and log "CatchPlayer: Can't PVI", leaving whatever the
panel defaults to.

The port instead loads style 1, which is `note\strawberry\note_`, and a
strawberry is what it draws. The styles run: 1 strawberry, 2 melon, 3
pineapple, and the rest of `note/` is box, coin, emerald, fish, heart,
longnote, sapphire, tomato.

**What I need from you:** start EZ2CATCH on the cabinet without touching any
option and tell me which of those the notes are. If it is not the strawberry,
that names the real default and I will set it; if the notes look like nothing
in that list, the panel has a built-in fallback and I will go and find it.

(For CV2's EZ2Catch the answer is already known and different: that path is
hard-coded to `STYLE_EZ2Catch1_0.pvi`, or `EZ2Catch3_0` for the two songs
`8ashtray-ca1` and `therhythm-ca1`.)


## The radio result's channel tag - match the cabinet's slip, or fix it?

Audit finding 29. In the radio modes the result screen shows the CHANNEL tag
where every other mode shows a difficulty tag; the port shows the difficulty
tag everywhere, so a course result wears a difficulty it does not have.

Straightforward enough to build, except that the original's map looks wrong.
`ResultDirector`'s ctor (`../src/resultctor.cpp:508`) sends **mode 6 to
`Channel_Tag\Radio`** and mode 7 to the same place, while 8 and 9 get
`10Radio` and `14Radio`. Mode 6 is 5RadioMix, and:

* `Channel_Tag\5radio` exists and holds **89** files;
* `Channel_Tag\Radio` holds **56**;
* the SONG SELECT ctor sends mode 6 to `channel_disc\5radio`
  (`../src/songselectctor.cpp:795`), not to `radio`.

So on the cabinet a 5Radio channel that is not also present in `Radio\`
should show no tag at all. That reads like a copy-paste slip.

**What I need from you:** play any 5RadioMix course and look at the result -
is there a channel tag beside the disc, or a blank? If blank, we match the
cabinet by reproducing it; if there is a tag, my reading of the mode numbering
is wrong somewhere and I will go back to it. Either answer is quick to act on.

Not built in the meantime - the port keeps showing the difficulty tag, which
is wrong for the radio modes either way, but wrong in a way that does not
pretend to be a decision.

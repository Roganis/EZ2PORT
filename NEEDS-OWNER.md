# Things that need the project owner

Written while working the roadmap unattended. Everything here is a decision
or an observation only someone with the cabinet, the hardware, or the
project's intent can settle - I have deliberately NOT guessed at any of them.

Newest first. When one is settled, fold the answer into the code or the doc
that needs it and delete the entry.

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

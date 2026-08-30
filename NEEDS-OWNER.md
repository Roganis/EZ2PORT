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


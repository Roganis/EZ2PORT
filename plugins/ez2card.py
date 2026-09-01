#!/usr/bin/env python3
"""ez2card - feed the NFC card reader's host bridge from the port.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    ez2play --plugin "python3 plugins/ez2card.py --out /tmp/ez2cmd"
    ez2play --plugin "python3 plugins/ez2card.py"          # stdout, for a pipe

WHAT THIS IS FOR

There is an ESP32 NFC card reader for this game with a host-side bridge that
keeps per-card profiles and score files. Its design (`cardreader/`) names three
hooks it needs from the game:

    H1  login window      a card is present, before the player picks a mode
    H2  options restore   apply the card's options before song select
    H3  score capture     a stage finished - song, score, grade, place

**H3 is what the port's plugin interface already delivers**, and this file is
the translation: one `stage_result` in, one `@CMD result` out, in the reader's
own vocabulary. Until now the bridge faked that event (`--demo`) because the
shim to get it out of the original game did not exist.

H1 and H2 are NOT covered, and cannot be, because the port's plugin interface
is one-way - the port talks and a plugin listens. See "The return channel" in
../PLUGINS.md. This gets scores onto cards; it does not get a card's options
into the game.

WHY THIS IS SMALLER THAN THE SHIM WOULD HAVE BEEN

The reader's H3 was blocked on `INTEGRATION-QUESTIONS.md` #1: the original
game's `g_elemCount` is documented two ways, and which reading is right decides
*which card a score belongs to* in a two-player credit. Against the port that
question does not arise - a result is emitted per stage with the player, the
stage number and the round count already attached, because the port is the code
rather than a guess about it. There is nothing to disambiguate.
"""

import argparse
import json
import sys

PROTO_SUPPORTED = 1
CMD_PREFIX = "@CMD "


def log(msg):
    print("ez2card: " + msg, file=sys.stderr, flush=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", metavar="PATH",
                    help="write @CMD lines here (a fifo, or a file). "
                         "Default: stdout, so this can be piped.")
    ap.add_argument("--family", default="",
                    help="also send @CMD family once, if the reader needs it")
    args = ap.parse_args()

    out = sys.stdout
    if args.out:
        try:
            # Line-buffered: a reader on the other end of a fifo should see
            # each command as it happens, not when a block fills.
            out = open(args.out, "w", buffering=1, encoding="utf-8")
        except OSError as e:
            log("cannot open {}: {} - falling back to stdout".format(
                args.out, e))
            out = sys.stdout

    def send(**fields):
        try:
            out.write(CMD_PREFIX + json.dumps(fields) + "\n")
            out.flush()
        except OSError as e:
            log("cannot write: {}".format(e))

    sent = 0
    for line in sys.stdin:
        line = line.strip()
        if not line:
            continue
        try:
            ev = json.loads(line)
        except ValueError as e:
            log("skipping a line that is not JSON: {}".format(e))
            continue

        kind = ev.get("ev")

        if kind == "hello":
            if ev.get("proto") != PROTO_SUPPORTED:
                log("the port speaks protocol {}, this knows {}".format(
                    ev.get("proto"), PROTO_SUPPORTED))
            if args.family:
                send(cmd="family", name=args.family)
            continue

        if kind != "stage_result":
            continue

        # THE FIELD MAP, and the parts that are not one-to-one.
        #
        # `song` is the SONG STEM ALONE, lowercased - not the port's full
        # `key`. The bridge packs this into `char[8]` (`_song_key`), so
        # sending "streetmix/babydance/hd" would truncate to "streetmi",
        # which is identical for every StreetMix song and would merge a
        # player's whole mode into one record. "babydance" truncates to
        # "babydanc", which at least distinguishes songs - and is what the
        # game's own ranking files do.
        #
        # `grade` is the game's 0..10 rank index, not the letter: the bridge
        # stores an int because the game's own ranking files store one. The
        # port emits both.
        #
        # `mode`, `tier` and `key` are EXTRA. The bridge ignores unknown
        # fields today, and they are here because its record key is
        # `(song[8], mode)` - which carries no tier, so two difficulties of
        # one song collide, and gets `mode` from nowhere on the wire (its
        # own `fake_result` hardcodes 0). The port knows all three exactly;
        # they are sent so the bridge can start using them without the port
        # needing another change. See INTEGRATION-QUESTIONS.md #5.
        key = ev.get("key", "")
        parts = key.split("/")
        stem = parts[1] if len(parts) >= 2 else (ev.get("song") or "").lower()

        send(cmd="result",
             song=stem,
             score=ev.get("score", 0),
             grade=ev.get("grade", 0),
             place=ev.get("place", -1),
             mode=ev.get("mode", ""),
             tier=ev.get("tier", ""),
             key=key)
        sent += 1
        log("{} (stem {}) score={} grade={} place={}".format(
            key or "?", stem, ev.get("score", 0),
            ev.get("grade", 0), ev.get("place", -1)))

    log("{} result(s) forwarded".format(sent))
    if out is not sys.stdout:
        out.close()
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        sys.exit(0)

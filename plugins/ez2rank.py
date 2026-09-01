#!/usr/bin/env python3
"""ez2rank - turn finished stages into a ranking JSON, and optionally POST it.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    ez2play --plugin "python3 plugins/ez2rank.py --out ranking.json"
    ez2play --plugin "python3 plugins/ez2rank.py --post https://example/scores"

This is the port's first plugin and it is meant to be read as much as run: it
is the whole protocol in one short file. The port spawns it, writes one JSON
object per line to its stdin, and closes that stdin when the game exits. There
is nothing else to implement - no header to include, no ABI, no build step, and
no reason it has to be Python.

WHAT IT DOES

Keeps a local table of the best score per (mode, song, tier), writes it as
JSON, and - with --post - sends each finished stage to an HTTP endpoint. The
local table is the useful half on a cabinet with no network: it survives, it is
readable, and it is what you would sync later.

THREE THINGS IT DOES ON PURPOSE, because a plugin on a cabinet has to

  1. **It never lets the game down.** Every failure - a bad line, a dead
     network, an unwritable path - is caught and logged, never raised. The port
     survives a plugin that crashes, but a plugin that crashes stops doing its
     job, which is worse than one that carries on.
  2. **It checks `proto`.** The greeting says which protocol version the port
     speaks. A plugin that ignores it will one day misread a changed field in
     silence; one line of checking turns that into a clear message.
  3. **It saves on EOF, not on every line.** Closing stdin is the port's
     goodbye (platform/common/ezplugin.c waits for it), so the natural
     `for line in sys.stdin` gets a clean end - and a cabinet writing a file
     once per session is friendlier to an SD card than one writing per stage.
     `--flush-every` opts into the paranoid version.
"""

import argparse
import json
import os
import sys
import tempfile

PROTO_SUPPORTED = 1


def log(msg):
    """Plugin output is inherited from the port, so this lands wherever the
    port's own output does - including ez2port/ez2play.log on a cabinet."""
    print("ez2rank: " + msg, file=sys.stderr, flush=True)


def chart_key(ev):
    """What identifies a chart.

    The port sends a normalised `key` and this uses it, because building one
    from `mode`/`song`/`tier` is a trap: those are spelled the way the game's
    data spelled them, and that data is not consistent about case. Of 436 song
    keys only 340 match their folder exactly (port/ez2/vfs.h). Key on the
    readable fields and one chart becomes two rows the first time somebody
    reaches it a different way, and their best score appears to vanish.

    The fallback is for an older port that predates `key`; note it lowercases,
    which is what the port itself does."""
    key = ev.get("key")
    if key:
        return key
    return "{}/{}/{}".format(ev.get("mode", "?"),
                             ev.get("song", "?"),
                             ev.get("tier") or "nm").lower()


def better(new, old):
    """Score first, then rate. Both, because two plays can tie on score - the
    game's score is not a pure function of accuracy - and the more accurate
    one is the one worth keeping."""
    if old is None:
        return True
    if new.get("score", 0) != old.get("score", 0):
        return new.get("score", 0) > old.get("score", 0)
    return new.get("rate", 0.0) > old.get("rate", 0.0)


def save(path, table):
    if not path:
        return
    try:
        # Written to a temporary file and renamed, so a cabinet losing power
        # mid-write is left with the previous table rather than half of one.
        d = os.path.dirname(os.path.abspath(path)) or "."
        os.makedirs(d, exist_ok=True)
        fd, tmp = tempfile.mkstemp(dir=d, prefix=".ez2rank-")
        with os.fdopen(fd, "w", encoding="utf-8") as f:
            json.dump({"proto": PROTO_SUPPORTED, "best": table}, f,
                      indent=2, sort_keys=True)
        os.replace(tmp, path)
    except OSError as e:
        log("could not write {}: {}".format(path, e))


def post(url, ev, timeout):
    """One stage, to an HTTP endpoint. Imported lazily so that a cabinet with
    no network never pays for the import, and wrapped because a plugin that
    raises on a timeout stops recording scores locally too."""
    try:
        import urllib.request
        import urllib.error

        body = json.dumps(ev).encode("utf-8")
        req = urllib.request.Request(
            url, data=body,
            headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=timeout) as r:
            if r.status >= 300:
                log("{} returned HTTP {}".format(url, r.status))
    except Exception as e:                     # noqa: BLE001 - see docstring
        log("POST to {} failed: {}".format(url, e))


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", default="ranking.json",
                    help="where to keep the local best-score table")
    ap.add_argument("--post", metavar="URL",
                    help="also POST each finished stage as JSON")
    ap.add_argument("--timeout", type=float, default=5.0,
                    help="seconds to wait on --post (default 5)")
    ap.add_argument("--flush-every", action="store_true",
                    help="write the table after every stage, not just at exit")
    args = ap.parse_args()

    table = {}
    if args.out and os.path.exists(args.out):
        try:
            with open(args.out, encoding="utf-8") as f:
                table = json.load(f).get("best", {})
            log("{} known charts in {}".format(len(table), args.out))
        except (OSError, ValueError) as e:
            log("ignoring unreadable {}: {}".format(args.out, e))

    stages = 0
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
                log("the port speaks protocol {}, this plugin knows {} - "
                    "carrying on, but fields may have moved"
                    .format(ev.get("proto"), PROTO_SUPPORTED))
            continue

        if kind != "stage_result":
            continue                      # a newer port may send more; ignore

        stages += 1
        key = chart_key(ev)
        record = {
            "player":    ev.get("player") or "",
            "score":     ev.get("score", 0),
            "rate":      ev.get("rate", 0.0),
            "rank":      ev.get("rank", ""),
            "max_combo": ev.get("max_combo", 0),
            "counts":    ev.get("counts", {}),
            "cleared":   bool(ev.get("cleared")),
            "level":     ev.get("level", 0),
            "t":         ev.get("t", 0),
        }

        log("{} {} {:.2f}% {} by {}".format(
            key, record["score"], record["rate"], record["rank"],
            record["player"] or "(no name)"))

        if better(record, table.get(key)):
            table[key] = record
            log("  new best for {}".format(key))

        if args.post:
            post(args.post, ev, args.timeout)
        if args.flush_every:
            save(args.out, table)

    # stdin closed: the game is done with us.
    save(args.out, table)
    log("{} stage(s) this session, {} charts in the table".format(
        stages, len(table)))
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        sys.exit(0)

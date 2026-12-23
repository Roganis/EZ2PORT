#!/usr/bin/env bash
# EZ2PORT - one-click session launcher.
#
# Runs the full port session: mode intro -> song wheel -> stages -> result ->
# name entry -> outro, with the game's own art, sounds and transitions.
#
# Configuration comes from, in order:
#   1. arguments:      ez2port.sh [MODE] [extra ez2play args...]   (a leading
#                      --flag is passed through, e.g. ez2port.sh --songs DIR)
#   2. environment:    EZ2_ROOT, EZ2_EXE, EZ2_MODE
#   3. config file:    ~/.config/ez2port.conf   (KEY=VALUE lines)
#
# The config file is per-machine and not part of the repository; the desktop
# entry this repo's tooling writes points here.
#
# Keys (the built-in defaults; --keys FILE overrides, see tools/ez2play/keys.example.ini):
#   P1  Z S X D C   five keys     LCTRL / LSHIFT  scratch up / down
#       SPACE       pedal         ENTER           start / confirm
#   FX  F G H J     effector row
#   P2  M K , L .   five keys     RCTRL / RSHIFT  scratch up / down
#       RALT        pedal         \                start / confirm
#   ESC         quit
set -u

# Launched from a desktop entry there is no terminal to print to, so an
# error goes to a notification as well as stderr.
fail() {
    echo "ez2port: $*" >&2
    command -v notify-send >/dev/null && notify-send "EZ2PORT" "$*"
    exit 1
}

HERE="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")/.." && pwd)"
CONF="${XDG_CONFIG_HOME:-$HOME/.config}/ez2port.conf"

# The environment outranks the config file, so remember it before the
# config is sourced - sourcing would otherwise silently clobber it.
ENV_ROOT="${EZ2_ROOT:-}"
ENV_EXE="${EZ2_EXE:-}"
ENV_MODE="${EZ2_MODE:-}"

[ -f "$CONF" ] && . "$CONF"

# A first argument that starts with "--" is an ez2play flag, not a mode -
# `ez2port.sh --songs DIR` must not become `--mode --songs`.
MODE="${ENV_MODE:-${EZ2_MODE:-}}"
if [ $# -gt 0 ] && [ "${1#--}" = "$1" ]; then
    MODE="$1"
    shift
fi

ROOT="${ENV_ROOT:-${EZ2_ROOT:-}}"
EXE="${ENV_EXE:-${EZ2_EXE:-}}"

if [ -z "$ROOT" ] || [ ! -d "$ROOT" ]; then
    fail "set EZ2_ROOT to the game directory (holding EZ2AC_Unpacked.exe, system/ and sound/) in the environment or in $CONF"
fi
[ -z "$EXE" ] && EXE="$ROOT/EZ2AC_Unpacked.exe"
[ -f "$EXE" ] || fail "no executable at $EXE (set EZ2_EXE)"

BIN="$HERE/build/ez2play"
[ -x "$BIN" ] || fail "$BIN is not built - from $HERE/build run: cmake .. && make ez2play"

# STALENESS IS THE EXPENSIVE FAILURE HERE, because it does not look like one:
# a fix lands, the binary is not rebuilt, and the screen still shows the old
# bug - so the fix gets reported as not working and re-investigated. It is an
# easy trap to fall into because there are TWO build trees: check.sh builds
# `build-check/` and this script launches `build/`, and building one leaves
# the other behind. So say so, loudly, rather than launching quietly.
STALE="$(find "$HERE/ez2" "$HERE/tools" "$HERE/scene" "$HERE/platform" \
              "$HERE/media" \( -name '*.c' -o -name '*.h' \) \
              -newer "$BIN" -print -quit 2>/dev/null)"
if [ -n "$STALE" ]; then
    echo "ez2port: WARNING - $BIN is older than $STALE" >&2
    echo "ez2port:           rebuild first: cmake --build $HERE/build" >&2
    command -v notify-send >/dev/null &&
        notify-send "EZ2PORT" "the binary is out of date - rebuild build/"
fi

# A theme's scenes and skins are drawn by EZ2SKIN's library, looked for
# beside the binary. A development tree has none there, but the sibling
# EZ2SKIN checkout builds one - without it every skinned screen silently
# falls back to the classic art.
if [ -z "${EZ2_EMBED_LIB:-}" ] && [ ! -e "$HERE/build/libez2embed.so" ] &&
   [ -f "$HERE/../ez2skin/target/release/libez2embed.so" ]; then
    export EZ2_EMBED_LIB="$(cd "$HERE/../ez2skin/target/release" && pwd)/libez2embed.so"
fi

# --save is what the cabinet does: finishing a chart writes its top five,
# and a placing session gets the name-entry screen. It touches only the
# rank_*.bin files beside the sounds.
#
# With no MODE this is the ARCADE LOOP: title, mode select, session, and
# back to the title. Naming a mode skips straight to its song select.
if [ -n "$MODE" ]; then
    exec "$BIN" --exe "$EXE" --root "$ROOT" --mode "$MODE" --select --save "$@"
fi
exec "$BIN" --exe "$EXE" --root "$ROOT" --select --save "$@"

#!/usr/bin/env bash
# EZ2PORT - one-click launcher for the clip editor (tools/clipedit.py,
# MODDING.md 2.7): the page opens in the browser on a picker of every clip
# and scene, edits go to the theme folder, previews come from the port's own
# renderer.
#
#   ./clipedit.sh                     open the picker
#   ./clipedit.sh 'system\title\Common\InsertCoin.str'   open that clip
#   ./clipedit.sh --install           write the desktop entry (a launcher
#                                     icon in the application menu)
#   ./clipedit.sh --theme DIR ...     another theme folder
#
# Configuration, in order: environment (EZ2_ROOT, EZ2_THEME), then
# ~/.config/ez2port.conf (KEY=VALUE lines, the same file ez2port.sh reads).
# The theme defaults to ~/.config/ez2port/themes/mine, created if absent,
# which is where `ez2play --theme` and the Themes= line in settings.ini
# look (MODDING.md decision 6).
set -u

fail() {
    echo "clipedit: $*" >&2
    command -v notify-send >/dev/null && notify-send "EZ2 clip editor" "$*"
    exit 1
}

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CONF="${XDG_CONFIG_HOME:-$HOME/.config}/ez2port.conf"
ENV_ROOT="${EZ2_ROOT:-}"
ENV_THEME="${EZ2_THEME:-}"
[ -f "$CONF" ] && . "$CONF"
ROOT="${ENV_ROOT:-${EZ2_ROOT:-}}"
THEME="${ENV_THEME:-${EZ2_THEME:-}}"

if [ "${1:-}" = "--install" ]; then
    APPS="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
    mkdir -p "$APPS"
    cat > "$APPS/ez2clipedit.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=EZ2 Clip Editor
Comment=EZ2AC port - edit a clip or scene of a theme, live, in the browser
Exec=$HERE/clipedit.sh
Path=$HERE
Terminal=false
Categories=Game;Graphics;
EOF
    command -v update-desktop-database >/dev/null && update-desktop-database "$APPS" 2>/dev/null
    echo "clipedit: wrote $APPS/ez2clipedit.desktop"
    exit 0
fi

if [ "${1:-}" = "--theme" ] && [ $# -ge 2 ]; then
    THEME="$2"
    shift 2
fi

[ -n "$ROOT" ] && [ -d "$ROOT" ] ||
    fail "set EZ2_ROOT to the game directory (holding system/ and sound/) in the environment or in $CONF"
# no theme named: the first of settings.ini's Themes= line (what ez2play
# plays), else the theme folder touched most recently, else a new "mine"
CFG="${XDG_CONFIG_HOME:-$HOME/.config}/ez2port"
if [ -z "$THEME" ] && [ -f "$CFG/settings.ini" ]; then
    first="$(sed -n 's/^[[:space:]]*Themes[[:space:]]*=[[:space:]]*\([^;]*\).*/\1/p' "$CFG/settings.ini" | head -1 | sed 's/[[:space:]]*$//')"
    [ -n "$first" ] && [ -d "$CFG/themes/$first" ] && THEME="$CFG/themes/$first"
fi
if [ -z "$THEME" ] && [ -d "$CFG/themes" ]; then
    # the most recently touched theme that HAS content (a system/ folder);
    # a card-only folder such as a fresh "mine" does not count
    for d in $(ls -1dt "$CFG"/themes/*/ 2>/dev/null); do
        if [ -d "$d/system" ]; then THEME="${d%/}"; break; fi
    done
fi
if [ -z "$THEME" ]; then
    THEME="$CFG/themes/mine"
fi
echo "clipedit: theme $THEME" >&2
mkdir -p "$THEME" || fail "cannot create the theme folder $THEME"
if [ ! -f "$THEME/theme.ini" ]; then
    printf '[Theme]\nName = %s\nVersion = 0.1\nAuthor = %s\nDescription = edited with clipedit\n' \
        "$(basename "$THEME")" "$USER" > "$THEME/theme.ini"
fi

# the renderer and the converter; build them when they are missing
for t in ez2bga ez2asset; do
    if [ ! -x "$HERE/build/$t" ]; then
        ( cd "$HERE" && cmake --build build --target "$t" >/dev/null 2>&1 ) ||
            fail "$HERE/build/$t is not built - from $HERE/build run: cmake .. && make $t"
    fi
done
command -v python3 >/dev/null || fail "python3 is needed"

# ALREADY RUNNING? Open that one instead of failing on the bound port.
# (Before this a second launch died with a Python traceback, "Address
# already in use" - EDITOR-ROADMAP.md Q1.)
PORT="${EZ2_EDITOR_PORT:-8765}"
prev=""
for a in "$@"; do
    [ "$prev" = "--port" ] && PORT="$a"
    prev="$a"
done
if command -v curl >/dev/null &&
   curl -s -m 1 "http://127.0.0.1:$PORT/theme" >/dev/null 2>&1; then
    echo "clipedit: already running on http://127.0.0.1:$PORT/"
    case " $* " in
        *" --no-browser "*) ;;
        *) command -v xdg-open >/dev/null && xdg-open "http://127.0.0.1:$PORT/" >/dev/null 2>&1 & ;;
    esac
    exit 0
fi

# --auto-exit: from a desktop entry nothing else would ever end the server;
# it stops when no page has pinged for ten minutes (the pages ping every
# 5 s). Thirty seconds was too short: closing the tab to look something up
# and coming back found a dead link.
exec python3 "$HERE/tools/clipedit.py" --root "$ROOT" --theme "$THEME" --auto-exit 600 "$@"

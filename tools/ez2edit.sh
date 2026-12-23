#!/usr/bin/env bash
# EZ2PORT - one-click launcher for ez2edit, the native theming editor
# (EZ2EDIT-ROADMAP.md). It replaced clipedit.sh and the browser editor
# (retired in step 9).
#
#   tools/ez2edit.sh                  open the editor
#   tools/ez2edit.sh 'bg\Complex\b3.str'   ...on that clip (from step 1)
#   tools/ez2edit.sh --theme DIR ...  another theme folder (any ez2edit option)
#   tools/ez2edit.sh --install        write the desktop entry (a launcher icon
#                                 in the application menu)
#
# Which game and which theme: ez2edit decides (tools/ez2edit/core/project.c,
# the rules clipedit.sh had) - --root / --theme, then EZ2_ROOT / EZ2_THEME in the
# environment or in ~/.config/ez2port.conf, then settings.ini's Themes=, then
# the newest theme with content, then themes/mine.
set -u

HERE="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")/.." && pwd)"

fail() {
    echo "ez2edit: $*" >&2
    command -v notify-send >/dev/null && notify-send "EZ2 editor" "$*"
    exit 1
}

if [ "${1:-}" = "--install" ]; then
    APPS="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
    mkdir -p "$APPS"
    cat > "$APPS/ez2edit.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=EZ2 Editor
Comment=EZ2AC port - the theming editor: clips, scenes and screens of a theme
Exec=$HERE/tools/ez2edit.sh
Path=$HERE
Terminal=false
Categories=Game;Graphics;
EOF
    command -v update-desktop-database >/dev/null && update-desktop-database "$APPS" 2>/dev/null
    echo "ez2edit: wrote $APPS/ez2edit.desktop"
    exit 0
fi

if [ ! -x "$HERE/build/ez2edit" ]; then
    ( cd "$HERE" && cmake --build build --target ez2edit >/dev/null 2>&1 ) ||
        fail "$HERE/build/ez2edit is not built - from $HERE/build run: cmake .. && make ez2edit"
fi
exec "$HERE/build/ez2edit" "$@"

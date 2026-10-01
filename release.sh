#!/bin/sh
# Build the Windows drop-in bundle - the folder somebody copies onto a cabinet,
# packaged together with the source it was built from.
#
# SPDX-License-Identifier: GPL-3.0-or-later
# Part of the EZ2DECOMP port. See LICENSE.
#
#   ./port/release.sh              # cross-build, stage, zip
#   ./port/release.sh --no-build   # package whatever build-win already holds
#
# WHY THE SOURCE IS IN THE SAME ZIP. The executable statically links a minimal
# ffmpeg (LGPL-2.1-or-later) and the port itself is GPL-3.0-or-later, so a
# binary handed to somebody has to arrive with the corresponding source and
# with a way to relink it. Shipping them as two downloads is how the second one
# goes missing. One zip, two folders, and neither can be separated by accident.
#
# It ships NO GAME CONTENT and must never start to - no executable, no assets,
# no key tables (docs/DISTRIBUTION.md section 4). The staging below copies from
# the build tree and from git's index only, so nothing from a data folder can
# wander in.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/.." && pwd)
build=${EZ2_RELEASE_BUILD:-$here/build-win}
dist=${EZ2_RELEASE_DIST:-$here/dist}

dobuild=yes
[ "${1:-}" = "--no-build" ] && dobuild=no

if [ "$dobuild" = yes ]; then
    sh "$here/thirdparty/fetch.sh"
    sh "$here/thirdparty/fetch-ffmpeg.sh"
    cmake -S "$here" -B "$build" \
          -DCMAKE_TOOLCHAIN_FILE="$here/cmake/mingw-w64.cmake" \
          -DCMAKE_BUILD_TYPE=Release
    cmake --build "$build" -j"$(nproc 2>/dev/null || echo 4)"
fi
cmake --build "$build" --target dropin

# THE NAME IS THE BUILD NUMBER the title screen shows (cmake/version.cmake),
# so a person reporting a bug from the title bar names a folder that exists.
num=$(git -C "$root" rev-list --count HEAD 2>/dev/null || echo 0)
hash=$(git -C "$root" rev-parse --short HEAD 2>/dev/null || echo unknown)
dirty=""
[ -n "$(git -C "$root" status --porcelain --untracked-files=no -- "$here" 2>/dev/null)" ] && dirty="-dirty"
name=ez2port-b$num-win64
stage=$dist/$name

rm -rf "$stage"
mkdir -p "$stage/dropin" "$stage/source"

cp -a "$build/dropin/." "$stage/dropin/"

# THE SCENE RENDERER'S LIBRARY (SKIN-EDITOR-ROADMAP.md E): ez2embed.dll beside
# the executable, which loads it by name, built from the EZ2SKIN checkout
# beside this one (EZ2SKIN_DIR) when cargo can reach the Windows target - and
# its source in source/ez2skin, GPL-3.0-or-later as the port is. Without it
# the bundle is the port alone: scenes stay off and everything else is the
# same (the port runs without the library).
skin=${EZ2SKIN_DIR:-$here/../ez2skin}
cargo=${CARGO:-$(command -v cargo || echo "$HOME/.cargo/bin/cargo")}
if [ -f "$skin/Cargo.toml" ] && [ -x "$cargo" ] &&
   "$cargo" build --release -p ez_embed --target x86_64-pc-windows-gnu \
            --manifest-path "$skin/Cargo.toml"; then
    cp "$skin/target/x86_64-pc-windows-gnu/release/ez2embed.dll" "$stage/dropin/"
    git -C "$skin" archive --prefix=ez2skin/ HEAD | tar -C "$stage/source" -xf -
    git -C "$skin" rev-parse --short HEAD > "$stage/source/ez2skin/REVISION.txt"
    # the sample theme (SKIN-EDITOR-NEXT.md J3): new art in the classic's
    # places, made by tools/mksample.sh - no game data in it
    if [ -f "$skin/assets/ez2/fit-theme.zip" ]; then
        mkdir -p "$stage/themes"
        cp "$skin/assets/ez2/fit-theme.zip" "$stage/themes/"
    fi
else
    echo "release.sh: no ez2embed.dll (no EZ2SKIN checkout at $skin, or no cargo"
    echo "release.sh: with the x86_64-pc-windows-gnu target) - scenes stay off"
fi

# THE SOURCE IS THE WORKING TREE'S TRACKED FILES, not `git archive HEAD`: the
# binaries beside it were built from the working tree, and a source folder that
# does not rebuild them is worse than none. `git ls-files` also guarantees that
# only tracked paths go in - build trees, fetched third-party binaries, keytable
# dumps and anything decrypted out of the game are all gitignored, so none of
# them can reach the zip.
#
# docs/DISTRIBUTION.md is deliberately NOT in the list. It is the owner's
# internal assessment of the project's legal exposure, not part of the
# corresponding source, and whether that reasoning is published is a decision
# rather than a side effect of packaging. Add it here if the answer is yes.
( cd "$root" && git ls-files -z -- port docs/PORT*.md \
      docs/judge-timing.md docs/gds-slots.md docs/oracle-trace.md \
      docs/PACKAGE-OVERVIEW.md LICENSE ) \
  | tar -C "$root" --null -T - -cf - | tar -C "$stage/source" -xf -

# ffmpeg's own source, because the executable contains a static slice of it and
# LGPL-2.1 section 6 wants the library's source ACCOMPANYING the binary, not a
# URL somebody has to trust is still up. Unmodified upstream - fetch-ffmpeg.sh
# applies no patches, it only turns components off - and the script unpacks a
# tarball sitting beside it in preference to downloading one, so the shipped
# source relinks with no network. zlib rides along for the same reason: its own
# licence asks for nothing, but the ffmpeg build needs it.
for t in ffmpeg-7.1.tar.xz zlib-1.3.1.tar.gz; do
    if [ -f "$here/thirdparty/$t" ]; then
        cp "$here/thirdparty/$t" "$stage/source/port/thirdparty/$t"
    else
        echo "release.sh: WARNING - $here/thirdparty/$t is missing, so the"
        echo "release.sh: bundle will not carry that library's source."
    fi
done
( cd "$stage/source/port/thirdparty"
  { echo "The upstream sources the Windows build links, unmodified."
    echo "thirdparty/fetch-ffmpeg.sh unpacks these rather than downloading."
    echo
    echo "ffmpeg-7.1.tar.xz    https://ffmpeg.org/releases/ffmpeg-7.1.tar.xz"
    echo "zlib-1.3.1.tar.gz    https://github.com/madler/zlib/releases/download/v1.3.1/zlib-1.3.1.tar.gz"
    echo "SDL3 3.4.14          https://github.com/libsdl-org/SDL/releases/download/release-3.4.14/SDL3-devel-3.4.14-mingw.tar.gz"
    echo "                     (a binary package under the zlib licence, fetched by fetch.sh;"
    echo "                      its source is at https://github.com/libsdl-org/SDL)"
    echo
    sha256sum *.tar.* 2>/dev/null || echo "(no tarball in this bundle)"
  } > SOURCES.txt )
sed -e "s/@BUILD@/$num/g" -e "s/@GIT@/$hash$dirty/g" \
    "$here/cmake/release-README.txt.in" > "$stage/README.txt"
cp "$here/cmake/release-third-party.txt" "$stage/THIRD-PARTY.txt"
cp "$root/LICENSE" "$stage/LICENSE"

( cd "$dist" && rm -f "$name.zip" && 7z a -tzip -bso0 -bsp0 "$name.zip" "$name" >/dev/null )

echo
echo "staged $stage"
du -sh "$stage" "$dist/$name.zip" | sed 's/^/  /'

#!/usr/bin/env python3
"""release.py - the downloads of a release: Windows, Linux, and their source.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    python3 tools/release.py                      all three, into dist/
    python3 tools/release.py windows linux source   some of them

What is in the first two is copied into a game folder as it is (cmake's
`dropin` target; WINDOWS.md). It ships NO GAME CONTENT and must never start
to: everything staged comes from the build tree or from git.

THE SOURCE IS THE THIRD DOWNLOAD OF THE SAME RELEASE, never left out: the port
is GPL-3.0-or-later and links a static ffmpeg (LGPL-2.1-or-later), so the
source of both, zlib's and SDL's goes up beside the programs.

Run it in a clean clone of what is published. The build number is the commit
count, and a tree that names this machine's home folder is refused.

The Linux programs run wherever the C library is as new as the build system's,
so they are built in the docker image EZ2_LINUX_IMAGE: an old distribution with
gcc, cmake, nasm, git and SDL's build packages (X11, Wayland, ALSA, PulseAudio,
PipeWire, udev). Without the variable they are built right here.
"""
import hashlib, os, subprocess, sys, tarfile, zipfile

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DIST = os.path.join(HERE, "dist")
THIRD = os.path.join(HERE, "third_party")
JOBS = os.environ.get("JOBS", str(os.cpu_count() or 4))
SDL = "3.4.14"
SDL_TAR = "SDL3-%s.tar.gz" % SDL
TOOLS = ["ez2play", "ez2input", "ez2lights", "ez2reader", "ez2phones"]


def run(*args, **env):
    print("+", " ".join(args), flush=True)
    subprocess.run(args, cwd=HERE, check=True, env=dict(os.environ, **env))


def out(*args):
    return subprocess.run(args, cwd=HERE, stdout=subprocess.PIPE, text=True).stdout.strip()


def sdl_source():
    tar = os.path.join(THIRD, SDL_TAR)
    if not os.path.isfile(tar):
        run("curl", "-fL", "-o", tar, "https://github.com/libsdl-org/SDL/releases/download/"
            "release-%s/%s" % (SDL, SDL_TAR))


def stage(build, *options, **env):
    """The dropin folder of a build tree, as {name in the download: file}."""
    if os.path.exists(os.path.join(HERE, build, "dropin")):
        sys.exit("release.py: %s is from an earlier run - remove it first" % build)
    run("cmake", "-S", ".", "-B", build, "-DCMAKE_BUILD_TYPE=Release",
        "-DEZ2_UPDATES=ON", *options, **env)
    run("cmake", "--build", build, "-j" + JOBS, "--target", *TOOLS)
    run("cmake", "--build", build, "--target", "dropin")


def files(build):
    top = os.path.join(HERE, build, "dropin")
    for d, _, names in sorted(os.walk(top)):
        for n in sorted(names):
            path = os.path.join(d, n)
            yield os.path.relpath(path, top), path


def windows(name):
    run("sh", "third_party/fetch.sh")
    run("sh", "third_party/fetch-ffmpeg.sh")
    stage("build-release-win", "-DCMAKE_TOOLCHAIN_FILE=" + os.path.join(HERE, "cmake", "mingw-w64.cmake"))
    dest = os.path.join(DIST, name + "-windows-x64.zip")
    with zipfile.ZipFile(dest, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for rel, path in files("build-release-win"):
            z.write(path, rel)
    return dest


def linux_build():
    run("sh", "third_party/fetch-ffmpeg.sh", "linux")
    prefix = os.path.join(THIRD, "sdl-linux")
    if not os.path.exists(os.path.join(prefix, "lib", "libSDL3.so.0")):
        work = os.path.join(HERE, "build-release-sdl")
        os.makedirs(work, exist_ok=True)
        run("tar", "xf", os.path.join(THIRD, SDL_TAR), "-C", work)
        run("cmake", "-S", os.path.join(work, "SDL3-" + SDL), "-B", os.path.join(work, "b"),
            "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_INSTALL_PREFIX=" + prefix,
            "-DCMAKE_INSTALL_LIBDIR=lib", "-DSDL_STATIC=OFF", "-DSDL_TESTS=OFF")
        run("cmake", "--build", os.path.join(work, "b"), "-j" + JOBS)
        run("cmake", "--install", os.path.join(work, "b"))
    stage("build-release-linux", "-DEZ2_BUNDLE_SDL=ON", "-DCMAKE_PREFIX_PATH=" + prefix,
          PKG_CONFIG_LIBDIR=os.path.join(THIRD, "ffmpeg-linux", "lib", "pkgconfig"))


def owned_by_nobody(info):
    info.uid = info.gid = 0
    info.uname = info.gname = "root"
    return info


def linux(name):
    sdl_source()
    image = os.environ.get("EZ2_LINUX_IMAGE", "")
    if image:
        run("docker", "run", "--rm", "--network", "none", "--user",
            "%d:%d" % (os.getuid(), os.getgid()), "-e", "HOME=/tmp", "-e", "JOBS=" + JOBS,
            "-v", HERE + ":/src", "-w", "/src", image, "sh", "-c",
            "git config --global --add safe.directory /src && python3 tools/release.py linux-build")
    else:
        linux_build()
    dest = os.path.join(DIST, name + "-linux-x64.tar.gz")
    with tarfile.open(dest, "w:gz") as t:
        for rel, path in files("build-release-linux"):
            t.add(path, rel, filter=owned_by_nobody)
    return dest


def source(name):
    sdl_source()
    top = name + "-source"
    dest = os.path.join(DIST, top + ".tar.xz")
    tree = os.path.join(DIST, top + ".tar")
    run("git", "archive", "--prefix=%s/port/" % top, "-o", tree, "HEAD")
    with tarfile.open(tree) as t, tarfile.open(dest, "w:xz") as o:
        for m in t:
            o.addfile(m, t.extractfile(m) if m.isfile() else None)
        for n in ("ffmpeg-7.1.tar.xz", "zlib-1.3.1.tar.gz", SDL_TAR):
            o.add(os.path.join(THIRD, n), "%s/port/third_party/%s" % (top, n), filter=owned_by_nobody)
    os.remove(tree)
    return dest


def main():
    what = sys.argv[1:] or ["windows", "linux", "source"]
    if what == ["linux-build"]:             # inside the image
        return linux_build()
    kinds = {"windows": windows, "linux": linux, "source": source}
    if any(w not in kinds for w in what):
        sys.exit(__doc__)
    if out("git", "status", "--porcelain", "--untracked-files=no"):
        sys.exit("release.py: uncommitted changes - commit them first")
    home = os.path.expanduser("~") + "/"
    named = out("git", "grep", "-lIF", home)
    if named:
        sys.exit("release.py: these name %s, a folder of this machine:\n%s" % (home, named))
    name = "EZ2PORT-b%d" % (int(out("git", "rev-list", "--count", "HEAD")) + 2000)   # cmake/version.cmake's
    os.makedirs(DIST, exist_ok=True)
    made = [kinds[w](name) for w in what]
    for f in made:
        with open(f, "rb") as h:
            print("%s  %s  %.1f MB" % (hashlib.sha256(h.read()).hexdigest(), os.path.basename(f),
                                       os.path.getsize(f) / 1e6))


main()

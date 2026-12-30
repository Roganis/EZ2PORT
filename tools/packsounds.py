#!/usr/bin/env python3
"""Put an added song's sounds in one compressed file (ez2/soundpack.h).

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

    packsounds.py --out DIR SONG...      packed copies in DIR; SONG is not touched
    packsounds.py --in-place SONG...     pack SONG itself, then delete its .ssf

SONG is a song's folder (the one with song.ini) or a folder of them. Every
.ssf becomes an Ogg Vorbis inside `sounds.zip`, or stays as it is in there when
that is smaller; the preview becomes `preview.ogg`. Charts, pictures and movies
are left alone.

--originals DIR, for one song: the folder it was converted from (bmson2ez.py's
input). A sound that was an Ogg there, and is that Ogg whole, goes in as that
file: nothing is lost by compressing it twice, and it takes no time.

NOTHING IS DELETED BEFORE IT IS CHECKED. Each Ogg is decoded again and compared
with its sound: as long, in the same place, and close to it. One that is not is
kept uncompressed. The finished zip is read back whole before --in-place
removes a file, and a run that was stopped can be started again.

Needs ffmpeg with libvorbis, and numpy.
"""
import argparse
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile
from concurrent.futures import ThreadPoolExecutor

import numpy as np

PACK = "sounds.zip"
RATE = 44100
PAD = 2048          # frames encoded after the sound's end, cut again by lengths.txt
BATCH = 10          # sounds to one ffmpeg
NEAR = 6.0          # dB: an Ogg further than this from its sound is not used


class Problem(Exception):
    pass


def ffmpeg(args):
    r = subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-y"] + args,
                       stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    if r.returncode:
        raise Problem("ffmpeg: " + r.stderr.decode("utf-8", "replace").strip()[-300:])


def ssf_pcm(data):
    """A .ssf's samples as frames x 2, or None for one that is not 44.1 kHz
    16-bit stereo: those go in the zip as they are."""
    if len(data) < 18:
        return None
    ch, rate, _, _, bits, size = struct.unpack("<HIIHHI", data[:18])
    if (ch, rate, bits) != (2, RATE, 16) or size > len(data) - 18 or size < 4:
        return None
    return np.frombuffer(data, "<i2", size // 4 * 2, 18).reshape(-1, 2)


def padded(pcm):
    """The sound and its last moments backwards: no step for the codec to smear."""
    tail = pcm[::-1][:PAD]
    if len(tail) < PAD:
        tail = np.concatenate([tail, np.zeros((PAD - len(tail), 2), np.int16)])
    return np.concatenate([pcm, tail])


def near(pcm, got):
    if len(got) < len(pcm):
        return False
    a = pcm.astype(np.float64)
    noise = float(((got[:len(pcm)] - a) ** 2).mean())
    return noise <= 16.0 or float((a ** 2).mean()) >= noise * 10 ** (NEAR / 10)


def originals(folder):
    """{name bmson2ez.py gives it: path} for the Oggs of a source folder."""
    found = {}
    for f in sorted(os.listdir(folder)) if folder else []:
        stem, ext = os.path.splitext(f)
        if ext.lower() == ".ogg":
            name = re.sub(r"[^A-Za-z0-9_\-]", "_", stem)[:40].lower()
            found[name] = None if name in found else os.path.join(folder, f)
    return {n: p for n, p in found.items() if p}


def original(path, pcm):
    """The Ogg at `path` if it is this very sound, else None."""
    r = subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-threads", "1", "-i", path,
                        "-f", "s16le", "-ac", "2", "-ar", str(RATE), "-"],
                       stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    if r.returncode or len(r.stdout) != pcm.nbytes:
        return None
    got = np.frombuffer(r.stdout, "<i2").reshape(-1, 2)
    if np.abs(got.astype(np.int32) - pcm).max() > 2:
        return None
    return read(path)


def encode(sounds, quality):
    """[pcm] -> [ogg bytes, or None where it did not come out near enough]."""
    fmt = ["-f", "s16le", "-ar", str(RATE), "-ac", "2"]
    with tempfile.TemporaryDirectory(prefix="packsounds-") as d:
        at = lambda i, ext: os.path.join(d, "%d.%s" % (i, ext))
        cmd, out = [], []
        for i, pcm in enumerate(sounds):
            padded(pcm).tofile(at(i, "in"))
            cmd += fmt + ["-i", at(i, "in")]
            out += ["-map", str(i), "-c:a", "libvorbis", "-q:a", str(quality), "-threads", "1",
                    "-flags:a", "+bitexact", "-fflags", "+bitexact", at(i, "ogg")]
        ffmpeg(cmd + out)
        cmd, out = [], []
        for i in range(len(sounds)):
            os.unlink(at(i, "in"))
            cmd += ["-threads", "1", "-i", at(i, "ogg")]
            out += ["-map", str(i)] + fmt + [at(i, "raw")]
        ffmpeg(cmd + out)
        res = []
        for i, pcm in enumerate(sounds):
            got = np.fromfile(at(i, "raw"), "<i2").reshape(-1, 2)
            with open(at(i, "ogg"), "rb") as f:
                res.append(f.read() if near(pcm, got) else None)
        return res


def read(path):
    with open(path, "rb") as f:
        return f.read()


def plain(name):
    return os.path.splitext(name)[0].lower()


def pack(folder, zip_path, opts, pool):
    """`folder`'s sounds into `zip_path`. Returns (files that are now in it,
    {new file: bytes} to put beside it, song.ini's new text or None, counts)."""
    ini_raw = read(os.path.join(folder, "song.ini"))
    ini = ini_raw.decode("utf-8", "surrogateescape")
    names = sorted(f for f in os.listdir(folder)
                   if f.lower().endswith(".ssf") and os.path.isfile(os.path.join(folder, f)))
    said = re.search(r"(?mi)^(\s*Preview\s*=\s*)([^\r\n;]*?\.ssf)(?=\s*(?:;|\r?$))", ini)
    preview = next((f for f in names if said and f.lower() == said[2].lower()), None)
    used = re.findall(r"(?mi)=\s*([^\r\n;]*?\.ssf)\s*(?:;|\r?$)", ini)
    keep_loose = {u.lower() for u in used}
    names = [f for f in names if f.lower() not in keep_loose]
    if len({plain(f) for f in names}) != len(names):
        raise Problem("two of its sounds differ only in capital letters")

    # what an earlier, stopped run had put in already
    old = os.path.join(folder, PACK)
    kept, lengths = {}, {}
    if os.path.isfile(old):
        with zipfile.ZipFile(old) as z:
            for n in z.namelist():
                if n == "lengths.txt":
                    for line in z.read(n).decode("utf-8").splitlines():
                        frames, _, name = line.partition(" ")
                        lengths[name] = int(frames)
                else:
                    kept[plain(n)] = (n, z.read(n))
    if not names and not preview:
        return [], {}, None, None
    for f in names:
        kept.pop(plain(f), None)
    lengths = {n: v for n, v in lengths.items() if plain(n) in kept}
    if len(names) + len(kept) + 1 >= 0xffff:
        raise Problem("too many sounds for one zip")

    before = after = raw = whole = 0
    source = originals(opts.originals)

    def one_batch(batch):
        data = [read(os.path.join(folder, f)) for f in batch]
        pcm = [ssf_pcm(d) for d in data]
        todo = [i for i, p in enumerate(pcm) if p is not None and len(data[i]) > 2048]
        as_is = {i: original(source[plain(batch[i])], pcm[i]) for i in todo
                 if plain(batch[i]) in source}
        as_is = {i: o for i, o in as_is.items() if o and len(o) < len(data[i])}
        todo = [i for i in todo if i not in as_is]
        oggs = dict(zip(todo, encode([pcm[i] for i in todo], opts.quality))) if todo else {}
        oggs.update(as_is)
        res = []
        for i, f in enumerate(batch):
            o = oggs.get(i)
            if o is not None and len(o) < len(data[i]):
                res.append((f, os.path.splitext(f)[0] + ".ogg", o, len(pcm[i]), len(data[i]),
                            i in as_is))
            else:
                res.append((f, f, data[i], 0, len(data[i]), False))
        return res

    files = ([preview] if preview else [])
    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_STORED) as z:
        def put(name, data):
            z.writestr(zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0)), data)
        for n, d in kept.values():
            put(n, d)
        for res in pool.map(one_batch, [names[i:i + BATCH] for i in range(0, len(names), BATCH)]):
            for f, n, d, frames, size, same in res:
                put(n, d)
                files.append(f)
                before += size
                after += len(d)
                raw += not frames
                whole += same
                if frames:
                    lengths[n] = frames
        put("lengths.txt", "".join("%d %s\n" % (v, n) for n, v in sorted(lengths.items())).encode())
    with zipfile.ZipFile(zip_path) as z:
        bad = z.testzip()
        have = {plain(n) for n in z.namelist()}
        if bad or any(plain(f) not in have for f in names):
            raise Problem("the zip did not read back: %s" % bad)

    beside, new_ini = {}, None
    if preview:
        data = read(os.path.join(folder, preview))
        pcm = ssf_pcm(data)
        ogg = encode([pcm], opts.quality)[0] if pcm is not None else None
        if ogg:
            name = os.path.splitext(preview)[0] + ".ogg"
            beside[name] = ogg
            new_ini = (ini[:said.start(2)] + name + ini[said.end(2):]).encode("utf-8", "surrogateescape")
            before += len(data)
            after += len(ogg)
        else:
            files.remove(preview)
    return files, beside, new_ini, (len(names), raw, before, after, whole)


def write(path, data):
    with open(path + ".new", "wb") as f:
        f.write(data)
        f.flush()
        os.fsync(f.fileno())
    os.replace(path + ".new", path)


def one_song(folder, opts, pool):
    key = os.path.basename(os.path.normpath(folder))
    dest = folder if opts.in_place else os.path.join(opts.out, key)
    if not opts.in_place:
        if os.path.exists(dest):
            print("%-20s is in %s already" % (key, opts.out), flush=True)
            return None
        work = dest + ".part"
        if os.path.isdir(work):
            shutil.rmtree(work)         # a stopped run's
        os.makedirs(work)
    else:
        work = folder
    new = os.path.join(work, PACK + ".new")
    try:
        files, beside, ini, counts = pack(folder, new, opts, pool)
        if counts is None and opts.in_place:
            print("%-20s nothing to pack" % key, flush=True)
            return None
        if not opts.in_place:
            gone = {f.lower() for f in files}
            if counts:
                gone.add(PACK)
            shutil.copytree(folder, work, dirs_exist_ok=True,
                            ignore=lambda d, fs: [f for f in fs if d == folder and
                                                  f.lower() in gone])
        if counts:
            with open(new, "rb+") as f:
                os.fsync(f.fileno())
            os.replace(new, os.path.join(work, PACK))
            for name, data in beside.items():
                write(os.path.join(work, name), data)
            if ini:
                write(os.path.join(work, "song.ini"), ini)
        if opts.in_place:
            for f in files:             # each is in the zip, which was read back
                os.unlink(os.path.join(folder, f))
        else:
            os.replace(work, dest)
    finally:
        if os.path.exists(new):
            os.unlink(new)
        if not opts.in_place and os.path.isdir(work):
            shutil.rmtree(work)
    if counts:
        n, raw, before, after, whole = counts
        print("%-20s %5d sounds, %6.1f MB -> %5.1f MB%s%s" % (
            key, n, before / 1e6, after / 1e6,
            ", %d the original's own Oggs" % whole if whole else "",
            ", %d kept uncompressed" % raw if raw else ""), flush=True)
    return counts


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0],
                                 epilog="See the top of this file.")
    ap.add_argument("songs", nargs="+", metavar="SONG")
    how = ap.add_mutually_exclusive_group(required=True)
    how.add_argument("--out", metavar="DIR", help="packed copies go here; the songs stay as they are")
    how.add_argument("--in-place", action="store_true",
                     help="pack the songs themselves and delete the .ssf that are in the pack")
    ap.add_argument("--originals", metavar="DIR", help="the folder the one SONG was converted from")
    ap.add_argument("--quality", type=float, default=6, help="Vorbis quality, -1 to 10 (default 6)")
    ap.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 4) - 2),
                    help="ffmpegs at once (default: all cores but two)")
    opts = ap.parse_args()

    songs = []
    for s in opts.songs:
        if os.path.isfile(os.path.join(s, "song.ini")):
            songs.append(s)
        else:
            inside = sorted(os.path.join(s, d) for d in (os.listdir(s) if os.path.isdir(s) else [])
                            if os.path.isfile(os.path.join(s, d, "song.ini")))
            if not inside:
                ap.error("%s: no song.ini in it, nor in a folder in it" % s)
            songs += inside
    if opts.originals and (len(songs) != 1 or not os.path.isdir(opts.originals)):
        ap.error("--originals is one song's source folder")
    if opts.out:
        os.makedirs(opts.out, exist_ok=True)
    before = after = failed = 0
    with ThreadPoolExecutor(opts.jobs) as pool:
        for s in songs:
            try:
                c = one_song(s, opts, pool)
            except (Problem, OSError, ValueError, zipfile.BadZipFile) as e:
                print("%-20s LEFT AS IT IS: %s" % (os.path.basename(os.path.normpath(s)), e),
                      flush=True)
                failed += 1
                continue
            if c:
                before += c[2]
                after += c[3]
    print("%d songs, sounds %.2f GB -> %.2f GB%s" % (
        len(songs), before / 1e9, after / 1e9, ", %d left as they are" % failed if failed else ""))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

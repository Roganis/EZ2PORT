#!/usr/bin/env python3
"""One picture from both renderers: OpenGL 3.3 (gl_platform.c) and 2.1 (gl21.c).

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.

`ez2gfxdemo --recipes` draws the sixteen recipes under six blends. Run on 3.3,
on 2.1 by request (EZ2_GL=2.1) and, with Mesa, on a driver that has nothing
newer, where the port must find its own way down. A channel may differ by one.
"""
import os
import struct
import subprocess
import sys


def pixels(path):
    b = open(path, 'rb').read()
    off, = struct.unpack_from('<I', b, 10)
    w, h = struct.unpack_from('<ii', b, 18)
    bpp, = struct.unpack_from('<H', b, 28)
    row = (w * bpp // 8 + 3) & ~3
    return (w, h, bpp), [b[off + y * row:off + y * row + w * bpp // 8] for y in range(abs(h))]


def draw(exe, out, name, **env):
    shot = os.path.join(out, 'gl21_%s.bmp' % name)
    if os.path.exists(shot):
        os.remove(shot)
    r = subprocess.run([exe, '--recipes', '--shot', shot], text=True,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       env=dict({k: v for k, v in os.environ.items() if k != 'EZ2_GL'}, **env))
    return r.stdout, pixels(shot) if r.returncode == 0 and os.path.exists(shot) else None


def main():
    exe, out = sys.argv[1:3]
    log, want = draw(exe, out, 'on33')
    if want is None or 'OpenGL 2.1 renderer' in log:
        print('skip: no OpenGL 3.3 to compare with\n' + log)
        return 77
    if len(set(b''.join(want[1]))) < 50:
        print('FAIL: the 3.3 picture is all but blank')
        return 1
    runs = [('asked', dict(EZ2_GL='2.1'))]
    if 'Mesa' in log:
        runs.append(('old', dict(MESA_GL_VERSION_OVERRIDE='2.1', MESA_GLSL_VERSION_OVERRIDE='120',
                                 MESA_EXTENSION_OVERRIDE='-GL_ARB_framebuffer_object')))
    bad = 0
    for name, env in runs:
        log, got = draw(exe, out, name, **env)
        if got is None or 'OpenGL 2.1 renderer' not in log:
            print('FAIL: %s: no picture from the 2.1 renderer\n%s' % (name, log))
            bad = 1
            continue
        if got[0] != want[0]:
            print('FAIL: %s: %s against %s' % (name, got[0], want[0]))
            bad = 1
            continue
        off = [abs(a - b) for g, w in zip(got[1], want[1]) if g != w for a, b in zip(g, w)]
        n, worst = sum(d > 1 for d in off), max(off, default=0)
        print('%s: %s: %d channels off by more than one, the worst by %d'
              % ('FAIL' if n else 'ok', name, n, worst))
        bad |= n > 0
    return bad


if __name__ == '__main__':
    sys.exit(main())

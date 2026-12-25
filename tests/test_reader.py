#!/usr/bin/env python3
"""ez2reader against a reader made of a pseudo-terminal: what goes each way,
what is dropped, and a reader unplugged and plugged in again.

SPDX-License-Identifier: GPL-3.0-or-later
"""
import os, select, subprocess, sys, tempfile, time, tty


def until(fd, want, seconds=5.0):
    """All that comes from `fd` until `want` is in it."""
    got, end = b"", time.time() + seconds
    while want not in got:
        left = end - time.time()
        if left <= 0 or not select.select([fd], [], [], left)[0]:
            sys.exit("FAIL: waited for %r, got %r" % (want, got))
        got += os.read(fd, 4096)
    return got


def plug(link):
    a, b = os.openpty()
    tty.setraw(b)
    if os.path.lexists(link):
        os.remove(link)
    os.symlink(os.ttyname(b), link)
    return a, b


with tempfile.TemporaryDirectory() as d:
    link = os.path.join(d, "reader")
    p = subprocess.Popen([sys.argv[1], link], stdin=subprocess.PIPE,
                         stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    out = p.stdout.fileno()
    a, b = plug(link)                   # after the program: it waits for one
    got = until(a, b'@CMD {"cmd":"status","text":"HOST CONNECTED"}\n')
    assert got.startswith(b'@CMD {"cmd":"signout"}\n'), got

    os.write(a, b'I (312) nfc: card\r\n@NFC {"ev":"sign')
    time.sleep(0.1)
    os.write(a, b'in","uid":"04A2"}\r\n@NFC no\n')
    os.write(a, b'@NFC {"ev":"signout","uid":"04A2"}\n')
    got = until(out, b"signout")
    assert got == b'{"ev":"signin","uid":"04A2"}\n{"ev":"signout","uid":"04A2"}\n', got

    p.stdin.write(b'{"ev":"stage_result","score":1}\n{"cmd":"signout"}\n')
    p.stdin.flush()
    got = until(a, b"signout\"}\n")
    assert got == b'@CMD {"cmd":"signout"}\n', got

    # a second one, sent to the same reader, must leave it to the first
    q = subprocess.Popen([sys.argv[1], link, "quiet"], stdin=subprocess.PIPE,
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    assert not select.select([a], [], [], 1.5)[0], "a reader taken twice"
    q.stdin.close()
    assert q.wait(timeout=5) == 0
    assert q.stderr.read() == b""

    os.close(b)
    os.close(a)                         # unplugged
    p.stdin.write(b'{"cmd":"signout"}\n')
    p.stdin.flush()
    a, b = plug(link)
    until(a, b"HOST CONNECTED")
    os.write(a, b'@NFC {"ev":"signin","uid":"05"}\n')
    until(out, b'"05"}\n')

    p.stdin.close()
    assert p.wait(timeout=5) == 0
print("PASSED")

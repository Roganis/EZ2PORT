"""A card reader's ESP32-S3 at the end of a pseudo-terminal: its program, which
says `hello`, and the loader in its ROM, which writes the flash.

SPDX-License-Identifier: GPL-3.0-or-later

A pseudo-terminal has no DTR and RTS, so here the loader is entered by the first
packet, and left when the bit that keeps the chip in it is cleared, the last thing
said before the reset. The rest is held against esptool itself: its `write_flash`,
`read_flash` and `verify_flash` with --no-stub take this for the chip."""
import hashlib, os, select, struct, threading, time, tty

APP = 0x10000


def image(version, name=b"reader60", size=300000, seed=7):
    """A program in the chip's format, of one segment."""
    desc = struct.pack("<IIII32s32s", 0xabcd5432, 0, 0, 0, b"%d" % version, name)
    body = desc + b"\0" * (256 - len(desc)) + hashlib.shake_128(b"%d%d" % (seed, version)).digest(size)
    body += b"\0" * (-len(body) % 4)
    b = struct.pack("<BBBBI", 0xe9, 1, 2, 0x4f, 0x40380000) + b"\xee\0\0\0" + struct.pack("<H", 9) + b"\0" * 9 + b"\1"
    b += struct.pack("<II", 0x3c000020, len(body)) + body
    b += b"\0" * (15 - len(b) % 16)
    s = 0xef
    for c in body:
        s ^= c
    b += bytes([s])
    return b + hashlib.sha256(b).digest()


class Chip(threading.Thread):
    """`cut`: unplugged after so many blocks. `bad`: a block written wrong, once.
    `dead`: the loader never answers. `silent`: its program says no hello."""
    def __init__(self, link, app, side=1, cut=0, bad=0, dead=False, silent=False):
        super().__init__(daemon=True)
        self.flash = bytearray(b"\xff" * (4 << 20))
        self.flash[0x8000:0x8060] = b"".join(
            struct.pack("<HBBII16sI", 0x50aa, t, s, at, n, l, 0) for t, s, at, n, l in
            ((1, 2, 0x9000, 0x6000, b"nvs"), (1, 1, 0xf000, 0x1000, b"phy_init"), (0, 0, APP, 0x3f0000, b"factory")))
        self.flash[0x9000:0xf000] = hashlib.shake_128(b"players").digest(0x6000)
        self.flash[APP:APP + len(app)] = app
        self.link, self.side, self.cut, self.bad, self.dead, self.silent = link, side, cut, bad, dead, silent
        self.blocks, self.heard, self.loader, self.entered, self.ended = 0, [], False, 0, False
        self.plug()
        self.start()

    def plug(self):
        self.fd, self.other = os.openpty()
        tty.setraw(self.other)
        if os.path.lexists(self.link):
            os.remove(self.link)
        os.symlink(os.ttyname(self.other), self.link)

    def unplug(self):
        os.remove(self.link)
        os.close(self.other)
        os.close(self.fd)
        self.fd = -1

    def version(self):
        """What would start: 0 when the program is not whole."""
        b = self.flash[APP:]
        n = 32 + struct.unpack_from("<I", b, 28)[0]
        if b[0] != 0xe9 or n > 1 << 22:
            return 0
        n |= 15
        return int(bytes(b[0x30:0x50]).rstrip(b"\0")) if hashlib.sha256(b[:n + 1]).digest() == b[n + 1:n + 33] else 0

    def say(self, b):
        os.write(self.fd, b)

    def answer(self, op, data=b"", value=0, status=b"\0\0\0\0"):
        p = struct.pack("<BBHI", 1, op, len(data) + 4, value) + data + status
        self.say(b"\xc0" + p.replace(b"\xdb", b"\xdb\xdd").replace(b"\xc0", b"\xdb\xdc") + b"\xc0")

    def packet(self, p):
        _, op, n, check = struct.unpack("<BBHI", p[:8])
        d = p[8:]
        assert len(d) == n, (op, n, len(d))
        v = struct.unpack("<%dI" % (min(len(d), 24) // 4), d[:min(len(d), 24) // 4 * 4])
        if op == 0x08:
            self.entered += 1
            for _ in range(8):
                self.answer(op, value=0x20120707)
        elif op == 0x09:
            self.answer(op)
            if v[0] == 0x6000812c:
                self.loader = False
        elif op == 0x0a:
            self.answer(op, value={0x3fcef14c: 4, 0x60008098: 1}.get(v[0], 0))
        elif op == 0x0e:
            self.answer(op, bytes(self.flash[v[0]:v[0] + 64]))
        elif op == 0x02:
            size, self.count, self.block, self.at = v[:4]
            assert len(v) == 5 and self.block == 0x400 and self.at % 4096 == 0, v
            self.flash[self.at:self.at + (size + 4095) // 4096 * 4096] = b"\xff" * ((size + 4095) // 4096 * 4096)
            self.answer(op)
        elif op == 0x03:
            b, s = d[16:], 0xef
            for c in b:
                s ^= c
            assert v[0] == len(b) == self.block and v[1] < self.count and s == check, v
            self.blocks += 1
            if self.blocks == self.bad:
                b = b[:-1] + bytes([b[-1] ^ 1])
            at = self.at + v[1] * self.block
            self.flash[at:at + len(b)] = b
            if self.blocks == self.cut:
                self.unplug()
                return
            self.answer(op)
        elif op == 0x13:
            self.answer(op, hashlib.md5(self.flash[v[0]:v[0] + v[1]]).hexdigest().encode())
        else:                               # attach, parameters; what a ROM does not know is refused
            self.answer(op, status=b"\0\0\0\0" if op in (0x0b, 0x0d) else b"\1\5\0\0")

    def run(self):
        buf, seen = b"", 0.0
        while not self.ended and self.fd >= 0:
            if not select.select([self.fd], [], [], 0.05)[0]:
                if not self.loader and not self.version() and time.time() - seen > 0.3:
                    seen = time.time()
                    self.say(b"invalid header: 0xffffffff\r\n")
                continue
            buf += os.read(self.fd, 8192)
            while buf:
                if buf[0] == 0xc0:
                    end = buf.find(b"\xc0", 1)
                    if end < 0:
                        break
                    p, buf = buf[1:end], buf[end + 1:]
                    if p and not self.dead:
                        self.loader = True
                        self.packet(p.replace(b"\xdb\xdc", b"\xc0").replace(b"\xdb\xdd", b"\xdb"))
                        if self.fd < 0:
                            return
                    continue
                end = min(i for i in (buf.find(b"\n"), buf.find(b"\xc0"), len(buf)) if i >= 0)
                if end == len(buf):
                    break
                line, buf = buf[:end], buf[end:].removeprefix(b"\n")
                self.heard.append(line)
                v = 0 if self.loader or self.silent else self.version()
                if v and b'"hello"' in line:
                    self.say(b'@NFC {"ev":"hello","side":%d%s}\n' % (self.side, b',"fw":%d' % v if v > 1 else b""))


if __name__ == "__main__":
    import sys
    c = Chip(sys.argv[1], image(1))
    print("ready", flush=True)
    sys.stdin.read()

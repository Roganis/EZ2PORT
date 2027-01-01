"""A phone, as the game's phone tests need one: known by its card, signing with it.

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../LICENSE.
"""
import base64, hashlib, hmac, os, re, struct, time, urllib.parse

sha = lambda s: hashlib.sha256(s.encode()).hexdigest()
PRIME = int("".join(re.findall(r'"([0-9a-f]{64})"', open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "ez2", "dhkey.c")).read())), 16)


def totp(secret, at=None):
    h = hmac.new(base64.b32decode(secret), struct.pack(">Q", int((time.time() if at is None else at) // 30)), hashlib.sha1).digest()
    return "%06d" % ((struct.unpack_from(">I", h, h[19] & 15)[0] & 0x7fffffff) % 1000000)


class Phone:
    """`get(path, query)` asks the game and gives its answer."""
    def __init__(self, uid, get):
        self.uid, self.get = uid, get
        self.leaf = sha(uid)[:16]
        self.who = sha("EZ2PORT phone/" + self.leaf)

    def me(self):
        return self.get("/api/me", "who=" + self.who)

    def door(self):
        return self.get("/api/door", "")

    def signed(self, path, q, by=None):
        q = urllib.parse.urlencode(q)
        return self.get(path, q + "&sig=" + hmac.new((by or self.leaf).encode(), q.encode(), hashlib.sha256).hexdigest())

    def hidden(self, d):
        """The card's file name, for a game that does not know it (ez2/dhkey.h)."""
        mine = int.from_bytes(os.urandom(32), "big")
        both = "%0512x" % pow(int(d["pub"], 16), mine, PRIME)
        over = int(sha("EZ2PORT new/%s/%s" % (d["nonce"], both))[:16], 16)
        return {"pub": "%0512x" % pow(2, mine, PRIME), "box": "%016x" % (int(self.leaf, 16) ^ over)}

    def play(self, nonce=None, by=None, **q):
        d = self.door()
        if nonce:
            d["nonce"] = nonce
        if not self.uid.startswith("E4"):
            q.update(self.hidden(d))
        return self.signed("/api/play", dict(who=self.who, nonce=d["nonce"], **q), by)

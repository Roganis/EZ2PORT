/* The card's number, and what is proved with it (ez2/phoneapi.h). SPDX-License-Identifier: GPL-3.0-or-later.
 * Part of EZ2PORT. See ../../../../LICENSE.
 *
 * In the app the number is the phone's own (Card.java). In a browser it comes from the code on the game's
 * screen, behind the address' `#`, which no browser sends; it stays there, so that a page put on the Home
 * Screen has it too. A page from a plain address has no crypto.subtle, so the arithmetic is here. */
'use strict';
const Key = (() => {
  const K = [], H = [];
  for (let p = 2; K.length < 64; p++) {
    let prime = true;
    for (let d = 2; d * d <= p; d++) if (p % d === 0) prime = false;
    const part = x => (x - Math.floor(x)) * 4294967296 >>> 0;
    if (prime) { if (H.length < 8) H.push(part(Math.sqrt(p))); K.push(part(Math.cbrt(p))); }
  }
  const bytes = s => new TextEncoder().encode(s), hex = b => Array.from(b, x => x.toString(16).padStart(2, '0')).join('');

  function sum(b) {
    const size = (b.length + 72) >> 6 << 6, all = new Uint8Array(size), v = new DataView(all.buffer), h = H.slice(), w = new Array(64);
    const turn = (x, n) => x >>> n | x << 32 - n;
    all.set(b);
    all[b.length] = 128;
    v.setUint32(size - 4, b.length * 8);
    for (let at = 0; at < size; at += 64) {
      for (let i = 0; i < 64; i++) {
        if (i < 16) { w[i] = v.getUint32(at + i * 4); continue; }
        const x = w[i - 15], y = w[i - 2];
        w[i] = w[i - 16] + (turn(x, 7) ^ turn(x, 18) ^ x >>> 3) + w[i - 7] + (turn(y, 17) ^ turn(y, 19) ^ y >>> 10) | 0;
      }
      let [a, b_, c, d, e, f, g, z] = h;
      for (let i = 0; i < 64; i++) {
        const one = z + (turn(e, 6) ^ turn(e, 11) ^ turn(e, 25)) + (e & f ^ ~e & g) + K[i] + w[i] | 0;
        const two = (turn(a, 2) ^ turn(a, 13) ^ turn(a, 22)) + (a & b_ ^ a & c ^ b_ & c) | 0;
        z = g; g = f; f = e; e = d + one | 0; d = c; c = b_; b_ = a; a = one + two | 0;
      }
      [a, b_, c, d, e, f, g, z].forEach((x, i) => { h[i] = h[i] + x | 0; });
    }
    const out = new DataView(new ArrayBuffer(32));
    h.forEach((x, i) => out.setUint32(i * 4, x));
    return new Uint8Array(out.buffer);
  }
  const sha = s => hex(sum(bytes(s)));
  function hmac(key, s) {
    const pad = x => { const b = new Uint8Array(64).fill(x); bytes(key).forEach((v, i) => { b[i] ^= v; }); return b; };
    const join = (a, b) => { const c = new Uint8Array(a.length + b.length); c.set(a); c.set(b, a.length); return c; };
    return hex(sum(join(pad(0x5c), sum(join(pad(0x36), bytes(s))))));
  }

  const leaf = id => sha(id).slice(0, 16), who = id => sha('EZ2PORT phone/' + leaf(id));
  const sign = (id, q) => q + '&sig=' + hmac(leaf(id), q);

  /* For a game that does not know this card: its file's name, hidden from the network (ez2/dhkey.h). */
  function hide(id, door) {
    const P = BigInt('0xffffffffffffffffc90fdaa22168c234c4c6628b80dc1cd129024e088a67cc74020bbea63b139b22514a08798e3404ddef9519b3cd3a431b302b0a6df25f1437' +
      '4fe1356d6d51c245e485b576625e7ec6f44c42e9a637ed6b0bff5cb6f406b7edee386bfb5a899fa5ae9f24117c4b1fe649286651ece45b3dc2007cb8a163bf05' +
      '98da48361c55d39a69163fa8fd24cf5f83655d23dca3ad961c62f356208552bb9ed529077096966d670c354e4abc9804f1746c08ca18217c32905e462e36ce3b' +
      'e39e772c180e86039b2783a2ec07a28fb5c55df06f4c52c9de2bcbf6955817183995497cea956ae515d2261898fa051015728e5a8aacaa68ffffffffffffffff');
    const mine = crypto.getRandomValues(new Uint8Array(32)), long = v => v.toString(16).padStart(512, '0');
    const power = g => {
      let r = BigInt(1);
      for (const b of mine) for (let i = 7; i >= 0; i--) { r = r * r % P; if (b >> i & 1) r = r * g % P; }
      return long(r);
    };
    const over = sha('EZ2PORT new/' + door.nonce + '/' + power(BigInt('0x' + door.pub))), is = leaf(id);
    return { pub: power(BigInt(2)), box: Array.from(is, (c, i) => (parseInt(c, 16) ^ parseInt(over[i], 16)).toString(16)).join('') };
  }

  const number = s => { const t = String(s || '').replace(/[\s-]/g, '').toUpperCase(); return /^E[24][0-9A-F]{14}$/.test(t) ? t : ''; };
  return { who, sign, hide, number, sha };
})();
if (typeof module !== 'undefined') module.exports = Key;

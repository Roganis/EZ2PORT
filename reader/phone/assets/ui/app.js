/* The app's pages. SPDX-License-Identifier: GPL-3.0-or-later. Part of EZ2PORT. See ../../../../LICENSE.
 *
 * They only show: what the cabinet answers (ez2/phoneapi.h) comes through the same origin
 * the page has, which Main.java passes on to the game's address. `Phone` is the phone's own
 * side, the card; without it, in a browser, the pages that need the game still work.
 *
 * NAMES AND TITLES ARE SOMEBODY ELSE'S TEXT: they are put in as text, never as HTML. */
'use strict';
const phone = window.Phone ? JSON.parse(Phone.state()) : { id: '', who: '', nfc: 'none', host: '' };
const TIER = ['NM', 'HD', 'SHD', 'EX'], GRADE = ['', 'F', 'E', 'D', 'C', 'B', 'A', 'S', 'S1', 'S2', 'S3', 'S4'];
const $ = id => document.getElementById(id);
const G = { modes: [], mode: 'StreetMix', songs: {}, me: null, mine: {}, up: false, filter: 'every', text: '' };
let turn = 0, timer = 0;                    // the page being shown, and its next look

/* el('div.a.b', {onclick}, children...): strings become text. */
function el(what, more, ...kids) {
  const [tag, ...cls] = what.split('.'), e = document.createElement(tag);
  if (cls.length) e.className = cls.join(' ');
  for (const k in more || {}) k in e ? e[k] = more[k] : e.setAttribute(k, more[k]);
  e.append(...kids.flat().filter(k => k !== null && k !== undefined && k !== false));
  return e;
}
const n = v => Number(v).toLocaleString(LANG === 'fr' ? 'fr-FR' : 'en-US');
const pts = v => (v / 10).toLocaleString(LANG === 'fr' ? 'fr-FR' : 'en-US', { minimumFractionDigits: 1, maximumFractionDigits: 1 });
const words = m => m.replace(/([a-z])([A-Z])/g, '$1 $2').replace(/^(\d+)([A-Z])/, '$1 $2').toUpperCase();
const scale = f => 'scaleX(' + Math.max(0, Math.min(1, f || 0)) + ')';
const go = (...at) => { location.hash = at.map(encodeURIComponent).join('/'); };

function grade(g, failed) {
  if (failed) return el('div.grade.gf', null, 'F');
  const t = GRADE[g] || '';
  return el('div.grade' + (g ? '.g' + g : ''), null, t[0] || '', t[1] ? el('sup', null, t[1]) : null);
}
const head = (t, small) => el('div.head', null, t, small ? el('small', null, small) : null, el('i'));
const empty = t => el('div.empty', null, t);

/* ---- the game ---- */

async function ask(path, q) {
  const u = new URL(path, location.origin);
  for (const k in q || {}) u.searchParams.set(k, q[k]);
  const stop = new AbortController(), late = setTimeout(() => stop.abort(), 15000);
  try {
    const r = await fetch(u, { signal: stop.signal });
    if (r.status === 404) return null;
    if (!r.ok) throw new Error(r.status);
    const j = await r.json();
    linked(true);
    return j;
  } catch (e) {
    linked(false);
    throw e;
  } finally {
    clearTimeout(late);
  }
}

function linked(on) {
  if (on !== G.up || !$('link').textContent) {
    G.up = on;
    $('link').className = on ? 'on' : '';
    $('link').textContent = W(on ? 'connected' : 'offline');
  }
}

async function hello() {
  const h = await ask('/api/hello');
  if (!h || h.game !== 'EZ2PORT') throw new Error('not the game');
  G.modes = h.modes;
  if (!G.modes.includes(G.mode)) G.mode = G.modes[0] || G.mode;
  if (phone.who) {
    const me = await ask('/api/me', { who: phone.who });
    G.me = me && me.id ? me : null;
  }
}

/* The mode's songs, kept while the app is open, by key too. */
async function songs(mode) {
  if (!G.songs[mode]) {
    const r = await ask('/api/songs', { mode });
    const list = r ? r.songs : [], by = new Map();
    for (const s of list) {
      s.low = (s.title + ' ' + (s.artist || '') + ' ' + s.key).toLowerCase();
      by.set(s.key.toLowerCase(), s);
    }
    list.sort((a, b) => a.title.localeCompare(b.title));
    G.songs[mode] = { list, by };
  }
  return G.songs[mode];
}

/* My scores of a mode: 'key/tier' to a play; a fail has none. */
function table(of) {
  const t = new Map();
  for (const f of of.fails) t.set(f.key.toLowerCase() + '/' + f.tier, { failed: 1 });
  for (const p of of.plays) t.set(p.key.toLowerCase() + '/' + p.tier, p);
  return t;
}
async function mine(mode) {
  if (!G.me) return new Map();
  const r = await ask('/api/player', { id: G.me.id, mode });
  return r ? table(r.of) : new Map();
}

/* ---- pieces ---- */

function levels(lv, only) {
  return el('div.lv', null, lv.map((l, t) => el('span' + (l > 0 ? '.d' + t : '.none'), null, l > 0 ? String(l) : '–')));
}
function bestOf(t, s) {                     // mine on a song: its hardest chart that has one
  for (let i = 3; i >= 0; i--) {
    const p = t.get(s.key.toLowerCase() + '/' + i);
    if (p) return p;
  }
  return null;
}
function songRow(s, mode, p) {
  return el('button.row', { onclick: () => go('song', mode, s.key) },
    el('div.what', null, el('b', null, s.title), s.artist ? el('small', null, s.artist) : null),
    G.me ? grade(p ? p.grade : 0, p && p.failed) : null, levels(s.lv));
}
const gem = (t, small) => el('div.gem' + (small ? '.small' : ''), { style: 'background-image:url(gem' + t + '.webp)' });
function disc(mode, key, tier) {
  const i = el('img', { alt: '' });
  i.onerror = () => i.remove();
  if (key) i.src = '/disc?' + new URLSearchParams({ mode, key, tier: tier || 0 });
  return el('div.disc', null, key ? i : null);
}
function strip(list, now, then) {
  $('strip').replaceChildren(...list.map(m => el('button' + (m === now ? '.on' : ''), { onclick: () => then(m) }, words(m))));
  const on = $('strip').querySelector('.on');
  if (on) $('strip').scrollLeft = on.offsetLeft - ($('strip').clientWidth - on.clientWidth) / 2;
}
const show = (...k) => $('page').replaceChildren(...k.flat().filter(Boolean));
function long(list, make, room) {           // rows as they are scrolled to: a list may have thousands
  let at = 0;
  const box = el('div'), end = el('div', { style: 'height:1px' });
  const more = () => { box.append(...list.slice(at, at + 60).map(make)); at += 60; if (at >= list.length) eye.disconnect(); };
  const eye = new IntersectionObserver(e => e.some(x => x.isIntersecting) && more(), { root: $('page'), rootMargin: '800px' });
  more();
  if (at < list.length) eye.observe(end);
  return el('div', null, box, end);
}

/* ---- the card ---- */

function card() {
  const id = phone.id.replace(/(.{4})(?!$)/g, '$1 ');
  const draw = () => {
    const nfc = phone.nfc === 'ready' && phone.read ? 'read' : phone.nfc;
    show(el('div.card', null, el('div.head', null, 'EZ2PORT'),
        el('div.name', null, G.me ? G.me.name : ''), el('div.id', null, id), G.gem !== undefined && G.me ? gem(G.gem) : null),
      el('button.nfc.' + nfc, { style: 'display:block;width:100%', onclick: () => phone.nfc === 'off' && Phone.settings() }, W(nfc)),
      el('div.note', null, G.up && !G.me ? W('unknown') : W('note')),
      window.Phone ? el('div.acts', null, el('button.act', { onclick: () => Phone.save() }, W('save')),
        el('button.act', { onclick: () => Phone.bring() }, W('bring'))) : null);
  };
  draw();
  card.draw = draw;
  return async () => {
    const now = turn;
    if (!G.modes.length) await hello();
    if (G.me) {
      const p = await ask('/api/player', { id: G.me.id });
      if (p && p.rank[p.mode]) G.gem = p.rank[p.mode].tier;
    }
    if (now === turn) draw();
  };
}

/* ---- what is being played ---- */

function ago(s) { return s < 60 ? W('now') : s < 3600 ? W('min', Math.floor(s / 60)) : W('hour', Math.floor(s / 3600)); }
const nameOf = s => s.name || W('guest', s.side);

function live() {
  let had = '', at = -1;
  const top = el('div'), last = el('div');
  show(top, last);
  top.append(empty(W('loading')));
  const parts = {};
  function stage(r) {                       // built once a song, then only its numbers change
    const s = r.song;
    parts.at = el('div');
    parts.seats = r.sides.map(d => {
      const p = { score: el('div.big'), combo: el('div.combo'), bar: el('div'), };
      p.gauge = el('div.gauge', null, p.bar);
      p.box = el('div.seat', d.id ? { onclick: () => go('player', d.id, r.mode) } : null,
        el('div.name', null, nameOf(d), d.score !== undefined ? el('small', null, TIER[d.tier] + ' ' + d.lv) : null),
        p.score, p.combo, p.gauge);
      return p;
    });
    parts.deck = el('div.deck', null, el('img.base', { src: 'deck.webp', alt: '' }),
      disc(r.mode, s && s.key, s && r.sides[0] && r.sides[0].tier), el('img.arm', { src: 'arm.webp', alt: '' }));
    top.replaceChildren(parts.deck, el('div.song', null,
        s ? el('b', null, s.title) : el('b', null, W(r.at === 'select' ? 'choosing' : 'idle')),
        s ? el('span', null, words(r.mode)) : null, s && s.artist ? el('em', null, s.artist) : null),
      s ? el('div.at', null, parts.at) : el('div'),
      el('div.seats' + (r.sides.length > 1 ? '.two' : ''), null, parts.seats.map(p => p.box)));
  }
  function numbers(r) {
    parts.deck.classList.toggle('turns', r.at === 'play');
    parts.at.style.transform = scale(r.pos);
    r.sides.forEach((d, i) => {
      const p = parts.seats[i], sung = d.score !== undefined;
      p.score.textContent = sung ? n(d.score) : '';
      p.combo.replaceChildren(...(!sung ? [] : r.at === 'result'
        ? [grade(d.grade, d.failed), d.failed ? W('failed') : d.rate.toFixed(2) + ' %' + (d.all ? ' · ' + W('all') : '')]
        : [n(d.combo) + ' ' + W('combo')]));
      p.gauge.style.visibility = sung && r.at === 'play' ? '' : 'hidden';
      p.gauge.classList.toggle('low', d.gauge < .3);
      p.bar.style.transform = scale(d.gauge);
    });
  }
  function played(l) {
    const rows = l.flatMap(r => r.sides.map(d => el('button.row' + (G.me && d.id === G.me.id ? '.me' : ''),
      { onclick: () => go('song', r.mode, r.song.key) },
      el('div.what', null, el('b', null, r.song.title), el('small', null, nameOf(d) + ' · ' + ago(r.ago))),
      el('div.num', null, n(d.score), el('small', null, TIER[d.tier] + ' ' + d.lv)), grade(d.grade, d.failed))));
    last.replaceChildren(...(rows.length ? [head(W('last')), ...rows] : []));
  }
  return async () => {
    const now = turn, r = await ask('/api/live', { since: at });
    if (now !== turn) return 0;
    if (r && !r.same) {
      const is = [r.at === 'play' || r.at === 'result' ? 'song' : r.at, r.song && r.song.key, r.mode, r.sides && r.sides.map(d => d.name + d.side + d.tier)].join();
      r.sides = r.sides || [];
      if (is !== had) stage(r);
      had = is;
      at = r.turn;
      numbers(r);
      played(r.last);
    }
    return 1000;
  };
}

/* ---- the songs ---- */

function list() {
  const box = el('div', null, empty(W('loading')));
  let s, t = new Map();
  const find = el('input', { type: 'search', placeholder: W('find'), value: G.text, 'aria-label': W('find') });
  const chips = el('div');
  show(el('div.find', null, find), chips, box);
  function draw() {
    const q = G.text.toLowerCase().split(/\s+/).filter(Boolean);
    const got = s.list.filter(x => {
      if (!q.every(w => x.low.includes(w))) return false;
      if (!G.me || G.filter === 'every') return true;
      const p = bestOf(t, x);
      return G.filter === 'played' ? p : G.filter === 'new' ? !p : p && p.failed;
    });
    chips.className = G.me ? 'chips' : '';
    chips.replaceChildren(...(G.me ? ['every', 'played', 'notcleared', 'new'] : []).map(f =>
      el('button' + (f === G.filter ? '.on' : ''), { onclick: () => { G.filter = f; draw(); } }, W(f))));
    $('under').textContent = W('count', n(got.length));
    box.replaceChildren(got.length ? long(got, x => songRow(x, G.mode, bestOf(t, x))) : empty(W('nosongs')));
  }
  let soon;
  find.oninput = () => { G.text = find.value; clearTimeout(soon); soon = setTimeout(() => s && draw(), 150); };
  return async () => {
    const now = turn;
    if (!G.modes.length) await hello();
    strip(G.modes, G.mode, m => { G.mode = m; open_(); });
    const got = await Promise.all([songs(G.mode), mine(G.mode)]);
    if (now !== turn) return 0;
    [s, t] = got;
    draw();
  };
}

function song(mode, key) {
  show(empty(W('loading')));
  return async () => {
    const now = turn;
    if (!G.modes.length) await hello();
    const [r, me] = await Promise.all([ask('/api/song', { mode, key }), G.me ? ask('/api/player', { id: G.me.id, mode }) : null]);
    if (now !== turn) return 0;
    if (!r) return void show(empty(W('nosongs')));
    const rival = new Set(me ? me.rivals.map(x => x.id) : []);
    const body = el('div'), tabs = el('div.chips', { style: 'justify-content:center' });
    const art = el('div.deck', null, el('img.base', { src: 'deck.webp', alt: '' }), disc(mode, r.key), el('img.arm', { src: 'arm.webp', alt: '' }));
    const draw = c => {
      tabs.replaceChildren(...r.charts.map(x => el('button' + (x === c ? '.on' : ''), { onclick: () => draw(x) }, TIER[x.tier] + ' ' + x.lv)));
      const own = G.me && c.players.find(p => p.id === G.me.id);
      body.replaceChildren(head(W('machine')),
        ...(c.machine.length ? c.machine.map((m, i) => el('div.row', null, el('div.no', null, String(i + 1)),
          el('div.what', null, el('b', null, m.name)), el('div.num', null, n(m.score)), grade(m.grade))) : [empty(W('noscore'))]),
        head(W('best')),
        ...(c.players.length ? c.players.map((p, i) => {
          const is = G.me && p.id === G.me.id ? 'me' : rival.has(p.id) ? 'rival' : '', gap = own && is !== 'me' && p.score && own.score ? p.score - own.score : 0;
          return el('button.row' + (is ? '.' + is : ''), { onclick: () => go('player', p.id, mode) }, el('div.no', null, String(i + 1)),
            el('div.what', null, el('b', null, p.name), el('small', null, [is === 'me' ? W('you') : is ? W('rival') : '', (p.ach / 100).toFixed(2) + ' %', p.all ? W('all') : ''].filter(Boolean).join(' · '))),
            el('div.num', null, p.score ? n(p.score) : '–', gap ? el('small.' + (gap > 0 ? 'down' : 'up'), null, (gap > 0 ? '+' : '−') + n(Math.abs(gap))) : null), grade(p.grade));
        }) : [empty(W('noscore'))]));
    };
    show(art, el('div.song', null, el('b', null, r.title), el('span', null, words(mode)), r.artist ? el('em', null, r.artist) : null), tabs, body);
    if (r.charts.length) draw(r.charts.find(c => c.tier === G.tier) || r.charts[0]);
  };
}

/* ---- the players ---- */

function people() {
  show(empty(W('loading')));
  return async () => {
    const now = turn;
    if (!G.modes.length) await hello();
    const r = await ask('/api/players');
    if (now !== turn) return 0;
    const ranked = G.modes.filter(m => r.players.some(p => p.rank[m]));
    if (ranked.length && !ranked.includes(G.pmode)) G.pmode = ranked.includes(G.mode) ? G.mode : ranked[0];
    strip(ranked, G.pmode, m => { G.pmode = m; open_(); });
    const of = p => p.rank[G.pmode] ? p.rank[G.pmode].pts : -1;
    r.players.sort((a, b) => of(b) - of(a) || a.name.localeCompare(b.name));
    show(r.players.length ? long(r.players, p => {
      const k = p.rank[G.pmode];
      return el('button.row' + (G.me && p.id === G.me.id ? '.me' : ''), { onclick: () => go('player', p.id, G.pmode || '') },
        el('div.no', null, k ? String(r.players.indexOf(p) + 1) : ''), k ? gem(k.tier, 1) : el('div', { style: 'width:38px' }),
        el('div.what', null, el('b', null, p.name), el('small', null, W('stages', n(p.stages)))),
        k ? el('div.num', null, pts(k.pts)) : el('small', null, W('norank')));
    }) : empty(W('noplayers')));
  };
}

function person(id, mode) {
  show(empty(W('loading')));
  return async () => {
    const now = turn;
    if (!G.modes.length) await hello();
    const p = await ask('/api/player', mode ? { id, mode } : { id });
    if (!p) return void show(empty(W('noplayers')));
    const m = p.of.mode, self = G.me && id === G.me.id;
    const [s, t] = await Promise.all([songs(m), self ? new Map() : mine(m)]);
    if (now !== turn) return 0;
    strip(G.modes, m, x => location.replace('#' + ['player', id, x].map(encodeURIComponent).join('/')));
    const song_ = k => s.by.get(k.toLowerCase()) || { key: k, title: k, lv: [] };
    const o = p.of, c = o.tier || 0;
    let won = 0, lost = 0;
    for (const q of o.plays) {
      const w = t.get(q.key.toLowerCase() + '/' + q.tier);
      if (w && w.score && q.score && w.score !== q.score) q.score > w.score ? won++ : lost++;
    }
    const worth = r => el('button.row', { onclick: () => { G.tier = r.tier; go('song', m, r.key); } },
      el('div.what', null, el('b', null, song_(r.key).title), el('small', null, TIER[r.tier] + ' ' + r.lv + ' · ' + (r.ach / 100).toFixed(2) + ' %')),
      el('div.num', null, pts(r.pts)));
    const play = q => {
      const w = t.get(q.key.toLowerCase() + '/' + q.tier), gap = w && w.score && q.score ? q.score - w.score : 0, x = song_(q.key);
      return el('button.row', { onclick: () => { G.tier = q.tier; go('song', m, q.key); } },
        el('div.what', null, el('b', null, x.title), el('small', null, TIER[q.tier] + ' ' + (x.lv[q.tier] || '') + ' · ' + (q.ach / 100).toFixed(2) + ' %' + (q.all ? ' · ' + W('all') : ''))),
        el('div.num', null, q.score ? n(q.score) : '–', gap ? el('small.' + (gap > 0 ? 'down' : 'up'), null, (gap > 0 ? '+' : '−') + n(Math.abs(gap))) : null), grade(q.grade));
    };
    const fold = (title, rows, make) => {
      const box = el('div', null, rows.slice(0, 5).map(make)), h = head(title, String(rows.length));
      const more = rows.length > 5 ? el('div.chips', { style: 'justify-content:center' }, el('button', { onclick: () => { more.remove(); box.replaceChildren(long(rows, make)); } }, W('more'))) : null;
      return rows.length ? [h, box, more] : [];
    };
    const plays = o.plays.slice().sort((a, b) => b.score - a.score);
    show(el('div.who', null, gem(c), el('div.what', null, el('b', null, p.name), el('small', null, W('stages', n(p.stages)))),
        el('div.pts', null, o.pts ? pts(o.pts) : '–')),
      el('div.way', null, el('div.t' + c, { style: 'transform:' + scale((o.pct || 0) / 100) })),
      el('div.note', { style: 'padding-right:16px' }, !o.pts ? W('norank') : o.next ? W('topoints', pts(o.next)) : W('top')),
      won + lost ? el('div.note', { style: 'padding-top:12px' }, W('versus').replace('%a', won).replace('%b', lost)) : null,
      p.rivals.length ? [head(W('rivals')), el('div.chips', { style: 'padding-top:4px' }, p.rivals.map(r => el('button', { onclick: () => go('player', r.id, m) }, r.name)))] : null,
      fold(W('classic'), (o.rows || []).slice(0, o.hot), worth), fold(W('bms'), (o.rows || []).slice(o.hot), worth),
      fold(W('recent'), o.recent.map(song_), x => songRow(x, m, null)), fold(W('plays'), plays, play),
      plays.length ? null : empty(W('noplays')));
  };
}

/* ---- the connection ---- */

function link() {
  const at = el('input', { placeholder: W('example'), value: phone.host || '', inputMode: 'decimal', 'aria-label': W('address') });
  const say = el('div.nfc'), use = h => { phone.host = h; if (window.Phone) Phone.host(h); look(); };
  const look = async () => {
    say.textContent = W('searching');
    say.className = 'nfc';
    try {
      await hello();
      say.textContent = W('connected') + (phone.host ? '\n' + phone.host : '');
      say.className = 'nfc read';
      at.value = phone.host || '';
    } catch (e) {
      if (link.say === say) say.textContent = why();
    }
  };
  link.say = say;
  link.look = look;
  show(say, el('div.acts', null, el('button.act', { onclick: () => { use(''); if (window.Phone) Phone.find(); } }, W('again'))),
    head(W('address')), el('div.find', { style: 'margin-top:4px' }, at),
    el('div.acts', null, el('button.act.main', { onclick: () => use(at.value.trim()) }, W('connect'))), el('div.note', null, W('auto')));
  return look;
}

/* ---- the frame ---- */

const ICON = {
  card: 'M3 6h18v12H3zM3 10h18M6 15h5', live: 'M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18zM12 10.5a1.5 1.5 0 1 0 0 3 1.5 1.5 0 0 0 0-3zM12 6a6 6 0 0 1 6 6',
  songs: 'M4 6h11M4 11h11M4 16h7M18 5v11M18 16a2.5 2.5 0 1 1-5 1 2.5 2.5 0 0 1 5-1z', players: 'M8 11a3.5 3.5 0 1 0 0-7 3.5 3.5 0 0 0 0 7zM2 20c0-4 3-6 6-6s6 2 6 6M16 4.5a3.5 3.5 0 0 1 0 6.500M18 14.500c2.500.7 4 2.500 4 5.500',
};
const PAGE = { card, live, songs: list, players: people, song, player: person, link };
const UNDER = { song: 'songs', player: 'players' };

function tabs(now) {
  $('tabs').replaceChildren(...['card', 'live', 'songs', 'players'].map(k => {
    const svg = document.createElementNS('http://www.w3.org/2000/svg', 'svg'), path = document.createElementNS(svg.namespaceURI, 'path');
    svg.setAttribute('viewBox', '0 0 24 24');
    path.setAttribute('d', ICON[k]);
    svg.append(path);
    return el('button' + (k === now ? '.on' : ''), { onclick: () => go(k) }, svg, W(k));
  }));
}

/* Why there is no game: a VPN takes what is meant for the next room out to the internet. */
function why() { return W(window.Phone && Phone.vpn() ? 'vpn' : 'lost'); }

function open_() {
  const [what, ...args] = (location.hash.slice(1) || 'card').split('/').map(decodeURIComponent);
  const name = PAGE[what] ? what : 'card', top = UNDER[name] || name;
  const mine_ = ++turn;
  clearTimeout(timer);
  $('strip').replaceChildren();
  $('under').textContent = '';
  $('title').textContent = W('h_' + top);
  tabs(top);
  $('page').scrollTop = 0;
  const look = PAGE[name](...args);
  const again = async () => {
    let next = 0;
    if (document.hidden) next = 1000;
    else {
      try {
        next = await look();
      } catch (e) {
        if (mine_ !== turn) return;
        if (name !== 'card' && name !== 'link') show(el('div.empty', { id: 'lost' }, why()), el('div.acts', null, el('button.act', { onclick: () => go('link') }, W('link'))));
        if (window.Phone) Phone.find();
        if (name !== 'link') timer = setTimeout(back, 3000);
        return;
      }
    }
    if (mine_ === turn && next) timer = setTimeout(again, next);
  };
  const back = async () => {                // what is shown stays until the game answers again
    try {
      if (!document.hidden) {
        await hello();
        if (mine_ === turn) open_();
        return;
      }
    } catch (e) {
      if (window.Phone) Phone.find();
      if (mine_ === turn && $('lost')) $('lost').textContent = why();
    }
    if (mine_ === turn) timer = setTimeout(back, 3000);
  };
  again();
}

/* From the phone: the card was read, NFC went on or off, another card, the game found. */
window.onPhone = s => {
  const was = phone.who, had = phone.host;
  Object.assign(phone, s);
  if (phone.who !== was) { G.me = null; G.gem = undefined; G.modes = []; }
  const at = location.hash.slice(1) || 'card';
  if (s.host && s.host !== had) { G.songs = {}; G.modes = []; at === 'link' ? link.look() : open_(); }
  else if (at === 'card') phone.who !== was ? open_() : card.draw();
};
$('link').onclick = () => go('link');
window.onhashchange = open_;
linked(false);
open_();

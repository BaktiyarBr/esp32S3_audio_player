// The two looks. Each draws every kind of screen: kind(g, s, v).
// s = player state (s.track is the playing one: s.cur); v = the screen:
// v.rows [[label, value]], v.at eased row, v.i row, v.title, v.text, v.hint, v.p.
const fmt = t => t.bits ? t.bits : t.codec;
const progress = s => s.cur.dur ? s.pos / s.cur.dur : 0;
const left = s => s.cur.dur ? '-' + time(s.cur.dur - s.pos) : 'LIVE';
const blink = s => !s.playing && s.t % 1.2 > .8; // paused: the times blink
const center = w => Math.round(42 - w / 2);
const boldC = (g, t, y, on, s, x = 2, w = 80) => { const n = boldW(t); if (n <= w) g.bold(t, Math.round(x + (w - n) / 2), y, on); else g.run(q => g.bold(t, q, y, on), n, x, y - 3, w, 12, s.t); };
const miniC = (g, t, y, on, s, x = 2, w = 80) => { const n = miniW(t); if (n <= w) g.mini(t, Math.round(x + (w - n) / 2), y, on); else g.run(q => g.mini(t, q, y, on), n, x, y - 2, w, 8, s.t); };
const boldL = (g, t, x, y, w, on, s) => g.run(q => g.bold(t, q, y, on), boldW(t), x, y - 3, w, 12, s.t);
const miniL = (g, t, x, y, w, on, s) => g.run(q => g.mini(t, q, y, on), miniW(t), x, y - 2, w, 8, s.t);

// ---- Cassette ----
function shell(g, s, a, b, p, reel) { // the cassette with its label and both tape packs
  g.box(0, 0, 84, 48, 1); g.box(3, 2, 78, 18, 0);
  boldL(g, a, 6, 5, 72, 1, s); miniL(g, b, 6, 14, 72, 1, s);
  g.box(12, 21, 60, 17, 0); g.clip(13, 22, 58, 15);
  [[26, 1 - p], [57, p]].forEach(([cx, f], n) => { // areas add up, as on a real reel
    const r = Math.sqrt(49 + f * 240); g.disc(cx, 29, r, 1); g.disc(cx, 29, 5.3, 0);
    for (let i = 0; i < 6; i++) { const q = -reel * 9 / r + n + i * Math.PI / 3; g.line(cx + Math.cos(q) * 3.6, 29 + Math.sin(q) * 3.6, cx + Math.cos(q) * 5, 29 + Math.sin(q) * 5); }
  });
  g.noClip();
}
const tape = {
  now(g, s) {
    const c = s.cur; shell(g, s, c.title, c.artist, c.dur ? progress(s) : .5, s.reel);
    // Left of the window: battery. Right: where the sound comes from, and lock or shuffle.
    if (s.batt >= 15 || s.t % 1 < .6) { g.rect(5, 22, 3, 1, 0); g.box(3, 23, 7, 14, 0); g.rect(4, 24, 5, 12, 1); const h = Math.ceil(s.batt / 100 * 10); g.rect(5, 35 - h, 3, h, 0); }
    small(g, c.dur ? 'sd' : 'wifi', 75, 22, 0); small(g, s.locked ? 'lock' : 'bt', 75, 31, 0);
    if (!blink(s)) { g.mini(time(s.pos), 4, 41, 0); g.miniR(left(s), 81, 41, 0); }
    const f = fmt(c), w = miniW(f) + 6, x = Math.round((4 + miniW(time(s.pos)) + 81 - miniW(left(s))) / 2 - w / 2);
    transport(g, s.playing, x, 41, 0); g.mini(f, x + 6, 41, 0);
  },
  card(g, s) { // the paper card in the case: cover, facts
    const c = s.cur; g.box(0, 0, 84, 48, 1); g.box(2, 2, 80, 44, 0); cover(g, 4, 4); g.rect(37, 2, 1, 44);
    [c.title, c.artist, c.album].forEach((t, i) => miniL(g, t, 40, 6 + i * 9, 40, 1, s));
    g.mini(c.codec, 40, 32); if (c.bits) g.mini(c.bits, 40, 39); g.mini(s.batt + '%', 4, 39); battery(g, s, 21, 39, 1);
  },
  menu(g, s, v) {
    const at = v.at, n = v.rows.length; g.rect(0, 0, 84, 34);
    for (let i = -1; i < 12; i++) { const x = i * 8 - mod(Math.round(at * 40), 8); g.rect(x, 2, 4, 2, 0); g.rect(x, 30, 4, 2, 0); }
    for (let i = Math.floor(at) - 2; i <= at + 2; i++) {
      const x = Math.round(42 + (i - at) * 40), draw = ICON[MENU[mod(i, n)][2] || MENU[mod(i, n)][0]];
      if (Math.abs(i - at) < .5) { g.box(x - 16, 5, 32, 24, 0); draw(g, x - 10, 7, 1, 0); } else draw(g, x - 10, 7, 0, 1);
    }
    boldC(g, MENU[mod(v.i, n)][0], 38, 1, s);
  },
  rows(g, s, v) { // spines on a shelf; the chosen one is pulled out
    const n = v.rows.length; g.shade(0, 0, 84, 48, 5);
    for (let i = Math.floor(v.at) - 3; i <= v.at + 3; i++) {
      if (i < 0 || i >= n) continue;
      const [label, value] = v.rows[i], d = i - v.at, near = clamp(1 - Math.abs(d), 0, 1);
      const y = Math.round(19 + d * 12 + clamp(d, -1, 1) * 3 - near * 3), h = Math.round(11 + near * 6), x = Math.round(9 - near * 9), vw = value ? miniW(value) : 0;
      g.box(x, y, 90, h);
      if (near > .5) { g.box(x + 2, y + 2, 78, h - 4, 0); boldL(g, label, x + 4, y + 5, 73 - (vw ? vw + 3 : 0), 1, s); if (value) g.miniR(value, 78, y + 6); }
      else { g.clip(0, 0, v.values ? 76 - vw : 80, 48); g.mini(label, x + 4, y + 3, 0); g.noClip(); if (v.values) g.miniR(value, 79, y + 3, 0); }
    }
    g.rect(81, 0, 3, 48); g.rect(82, Math.round(v.at / Math.max(1, n - 1) * 40), 2, 8, 0); // where you are in the list
  },
  volume(g, s) { // a mixer fader
    const x = Math.round(6 + s.volAt * .72), t = String(Math.round(s.volAt)), w = t.length * 22; g.stretch(t, center(w), 2, w, 22, { max: 3 });
    for (let i = 0; i <= 10; i++) g.rect(6 + i * 7.2, 28, 1, i % 5 ? 2 : 4);
    g.rect(4, 38, 76, 2); g.shade(4, 36, Math.max(0, x - 4), 6, 8);
    g.box(x - 6, 32, 13, 15, 0); g.box(x - 5, 33, 11, 13); g.rect(x, 34, 1, 11, 0); g.rect(x - 3, 35, 1, 9, 0); g.rect(x + 3, 35, 1, 9, 0);
  },
  progress(g, s, v) { shell(g, s, v.title, v.hint, v.p, s.t); miniC(g, Math.round(v.p * 100) + '%', 41, 0, s); },
  notice(g, s, v) { g.box(0, 0, 84, 48); g.box(3, 3, 78, 42, 0); ICON[v.icon](g, 8, 7, 1, 0); g.stretch(v.title, 33, 9, 45, 17, { max: 2 }); g.rect(3, 32, 78, 1); miniC(g, v.text, 37, 1, s, 6, 72); },
  confirm(g, s, v) { g.box(0, 0, 84, 48); g.box(3, 3, 78, 28, 0); boldC(g, v.title, 8, 1, s, 5, 74); miniC(g, v.text, 21, 1, s, 5, 74);
    g.disc(8, 39, 4, 0); g.disc(8, 39, 2, 1); g.bold('Yes', 16, 36, 0); g.box(46, 35, 9, 9, 0); [37, 39, 41].forEach(y => g.rect(48, y, 5, 1)); g.bold('No', 59, 36, 0); },
  lyrics(g, s) { const i = Math.floor(s.t / 3) % LYRICS.length, at = k => LYRICS[mod(i + k, LYRICS.length)]; for (const y of [15, 33]) g.rect(0, y, 84, 1); g.rect(0, 0, 84, 15, 0);
    miniC(g, at(-1), 6, 1, s); boldC(g, at(0), 21, 1, { t: s.t % 3 }); miniC(g, at(1), 39, 1, s); },
  meter(g, s) { g.fill(1); [['L', 0, 1], ['R', 42, 4]].forEach(([n, x, b]) => { // two needle meters
    g.box(x + 1, 6, 40, 36, 0); for (let k = 0; k <= 10; k++) { const a = Math.PI * (1.2 + .06 * k), r = k > 7 ? 18 : 20; g.line(x + 21 + Math.cos(a) * r, 36 + Math.sin(a) * r, x + 21 + Math.cos(a) * 22, 36 + Math.sin(a) * 22); }
    const a = Math.PI * (1.2 + .6 * clamp((s.bands[b] + s.bands[b + 2] + s.bands[b + 5]) / 2.4, 0, 1)); for (const d of [0, 1]) g.line(x + 21 + d, 36, x + 21 + Math.cos(a) * 17 + d, 36 + Math.sin(a) * 17); g.disc(x + 21, 37, 3); g.mini(n, x + 4, 34); }); },
  search(g, s, v) { g.box(0, 0, 84, 18); g.box(3, 3, 78, 12, 0); g.bold(s.query, 6, 6); if (s.t % 1 < .6) g.rect(7 + boldW(s.query), 6, 2, 7);
    for (let k = -4; k <= 4; k++) { const c = LETTERS[mod(v.i + k, 36)]; if (k) g.bold(c, 40 + k * 11 + Math.sign(k) * 3, 30, 1); else { g.box(33, 21, 18, 25); g.stretch(c, 37, 24, 10, 19, { on: 0, max: 3 }); } } },
  splash(g, s) { shell(g, s, 'aka walkman', 'Starting', clamp(s.t / 3 % 1, 0, 1), s.t); miniC(g, 'v1.4.0', 41, 0, s); },
  toast(g, s, t) { const w = Math.min(80, boldW(t) + 12); g.box(center(w) - 1, 15, w + 2, 19, 0); g.box(center(w), 16, w, 17, 1); g.box(center(w) + 2, 18, w - 4, 13, 0); boldC(g, t, 21, 1, s, center(w) + 4, w - 8); },
};

// ---- Loud type ----
function split(title, most) { // into lines of about the same width
  const words = title.split(' '), n = title.length > 9 ? Math.min(most || (title.length > 18 ? 3 : 2), words.length) : 1; let best = [title], score = 1e9;
  const go = (from, k, acc) => {
    if (k === 1) { const l = [...acc, words.slice(from).join(' ')], m = Math.max(...l.map(boldW)); if (m < score) { score = m; best = l; } return; }
    for (let i = from + 1; i <= words.length - k + 1; i++) go(i, k - 1, [...acc, words.slice(from, i).join(' ')]);
  };
  go(0, n, []); return best;
}
// Lines that each fill the width; a word too long for that scrolls.
function poster(g, s, text, x, y, w, h, { on = 1, most, bands } = {}) {
  const lines = split(text, most), gap = 2, lh = Math.floor((h - gap * (lines.length - 1)) / lines.length); let band = 0;
  lines.forEach((l, i) => {
    const from = band, n = boldW(l), yy = y + i * (lh + gap); band += l.length;
    const o = { on, grow: bands && lines.length < 3 ? k => .5 + .5 * bands[(from + k) % bands.length] : null, anchor: lines.length === 2 && i === 0 ? 0 : 1 };
    if (n <= w) g.stretch(l, x, yy, w, lh, o); else g.run(q => g.stretch(l, q, yy, n, lh, o), n, x, yy, w, lh, s.t);
  });
}
const type = {
  now(g, s) {
    const c = s.cur, l = blink(s) ? '' : left(s).replace('-', ''), facts = s.t % 9 > 6; // the bottom line takes turns: artist, format
    poster(g, s, c.title, 1, 1, 82, 38, { bands: s.bands });
    const bx = 72 - (c.dur ? miniW(time(c.dur)) : 15); battery(g, s, bx, 42, 1); if (s.locked) small(g, 'lock', bx - 7, 41, 1);
    miniL(g, facts ? `${c.codec} ${c.bits}`.trim() : c.artist, 1, 42, bx - (s.locked ? 10 : 3), 1, { t: s.t % 9 }); g.miniR(l, 83, 42);
    if (c.dur) g.rect(0, 0, Math.round(84 * progress(s)), 48, 2); // progress turns the page black
  },
  card(g, s) { const c = s.cur; g.fill(1); cover(g, 0, 0); poster(g, s, c.codec, 35, 1, 48, c.bits ? 15 : 31, { on: 0 }); if (c.bits) poster(g, s, c.bits, 35, 18, 48, 14, { on: 0 });
    miniL(g, `${c.title} - ${c.artist} - ${c.album}`, 1, 35, 82, 0, s); battery(g, s, 1, 42, 0); g.mini(s.batt + '%', 13, 42, 0); g.miniR(time(c.dur), 83, 42, 0); },
  menu(g, s, v) { type.rows(g, s, { ...v, rows: MENU.map(m => [m[0], '']) }); },
  rows(g, s, v) { // the chosen row swells and its word fills it
    const n = v.rows.length, small_ = 8, big = 26, size = i => Math.round(small_ + (big - small_) * clamp(1 - Math.abs(i - v.at), 0, 1)), base = Math.floor(v.at);
    let y = 10 - Math.round((v.at - base) * (small_ + 2)); const first = y;
    const row = (i, top) => {
      if (i < 0 || i >= n || top > 47 || top < -big) return;
      const [label, value] = v.rows[i], h = size(i);
      if (h > (big + small_) / 2) {
        g.rect(0, top, 84, h);
        if (v.values && value) { g.mini(label, 2, top + 3, 0); poster(g, s, value, 2, top + 10, Math.min(78, Math.round(boldW(value) * 2.6)), h - 12, { on: 0, most: 1 }); }
        else poster(g, s, label, 2, top + 2, 78, h - 4, { on: 0, most: h > 20 ? 2 : 1 });
      } else { const w = value ? miniW(value) + 3 : 0; g.clip(0, 0, 80 - w, 48); g.mini(label, 2, top + 2); g.noClip(); if (value) g.miniR(value, 80, top + 2); }
    };
    for (let i = base; i < base + 5; i++) { row(i, y); y += size(i) + 1; }
    for (let i = base - 1, t = first; i > base - 4; i--) { t -= small_ + 1; row(i, t); }
    g.rect(82, Math.round(v.at / Math.max(1, n - 1) * 40), 2, 8, 2); // where you are in the list
  },
  volume(g, s) { const h = Math.round(48 * s.volAt / 100); g.stretch(String(Math.round(s.volAt)), 3, 3, 78, 42, { max: 6 }); g.rect(0, 48 - h, 84, h, 2); },
  progress(g, s, v) { g.stretch(Math.round(v.p * 100) + '%', 2, 2, 80, 36, { max: 5 }); g.mini(v.title, 1, 42); g.miniR(v.hint, 83, 42); g.rect(0, 0, Math.round(84 * v.p), 48, 2); },
  notice(g, s, v) { g.fill(1); poster(g, s, v.title, 2, 2, 80, 34, { on: 0, most: 2 }); g.rect(0, 39, 84, 9, 0); miniC(g, v.text, 41, 1, s); },
  confirm(g, s, v) { poster(g, s, v.title, 2, 2, 80, 20, { most: 1 }); miniC(g, v.text, 26, 1, s); g.rect(0, 34, 41, 14); g.bold('Yes', 11, 37, 0); g.rect(42, 34, 42, 1); g.bold('No', 57, 38); },
  lyrics(g, s) { poster(g, s, LYRICS[Math.floor(s.t / 3) % LYRICS.length], 1, 1, 82, 46); },
  meter(g, s) { s.bands.slice(0, 12).forEach((b, i) => { const h = Math.round(b * 46); g.rect(i * 7 + .5, 48 - h, 6, h); g.rect(i * 7 + .5, 45 - Math.round(s.peaks[i] * 45), 6, 2); }); },
  search(g, s, v) { const c = k => LETTERS[mod(v.i + k, 36)]; g.rect(0, 0, 84, 48); g.stretch(c(0), 27, 1, 30, 35, { on: 0, max: 6 }); g.stretch(c(-1), 7, 10, 12, 17, { on: 0, max: 2 }); g.stretch(c(1), 65, 10, 12, 17, { on: 0, max: 2 });
    g.rect(0, 38, 84, 10, 0); g.bold(s.query, 2, 40); if (s.t % 1 < .6) g.rect(3 + boldW(s.query), 40, 2, 7); },
  splash(g, s) { const p = clamp(s.t % 4 / 1.2, 0, 1); g.stretch('aka', 2, 2, 80, 36, { max: 6, grow: i => clamp(p * 2 - i * .4, .2, 1) }); g.mini('Walkman', 2, 41); g.miniR('v1.4.0', 82, 41); },
  toast(g, s, t) { g.rect(0, 11, 84, 26, 0); g.rect(0, 12, 84, 24); poster(g, s, t, 2, 15, 80, 18, { on: 0, most: 1 }); },
};
const LOOKS = { tape, type };
function drawScreen(g, look, name, s, i = 0, at = i) {
  const d = SCREENS[name], v = { ...d, i, at, rows: d.kind === 'menu' ? MENU : d.rows ? d.rows(s) : null, p: d.p ? d.p(s) : 0 };
  g.fill(0); g.noClip(); LOOKS[look][d.kind](g, s, v);
}

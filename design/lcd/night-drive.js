// Not used: the third design of the first round, kept for reference.
// ---- Night drive: the song is a trip ----
function road(g, s, top) {
  g.rect(0, top, 84, 48 - top, 1);
  g.rect(0, top, 84, 1, 0);
  for (let y = top + 1; y < 48; y++) {
    const d = (y - top) / (48 - top), half = 2 + d * 40;
    g.rect(42 - half, y, 1 + d * 2, 1, 0); g.rect(42 + half - d * 2, y, 1 + d * 2, 1, 0);
    if (mod(3 / d + s.trip * 2.2, 2) < 1) { const w = Math.max(1, Math.round(d * 4)); g.rect(42 - w / 2, y, w, 1, 0); }
  }
}
const STARS = [[5, 21], [14, 18], [23, 24], [31, 17], [47, 19], [55, 24], [66, 17], [74, 22], [80, 18]];
const drive = {
  now(g, s) {
    const [title, artist] = TRACKS[s.track], p = s.pos / s.dur;
    g.fill(1);
    STARS.forEach(([x, y], i) => (Math.floor(s.t * 1.5) + i * 5) % 11 && g.px(x, y, 0));
    const mx = 6 + 72 * p, my = 23 - 2.5 * Math.sin(Math.PI * p);
    g.disc(mx, my, 5.6, 1); g.disc(mx, my, 4.4, 0); g.px(mx - 1, my - 1, 1); g.px(mx + 1, my + 2, 1);
    for (let i = 0; i < 14; i++) { // the skyline is the spectrum
      const h = Math.round(1 + s.bands[i] * 11), x = i * 6, y = 34 - h;
      g.rect(x, y - 1, 6, h + 1, 1); g.rect(x, y, 5, h, 0);
      for (let j = y + 2; j < 33; j += 2) { if ((i * 7 + j * 3) % 5) g.px(x + 1, j, 1); if ((i * 3 + j) % 4) g.px(x + 3, j, 1); }
    }
    road(g, s, 34);
    g.run(x => g.bold(title, x, 1, 0), boldW(title), 2, 1, 80, 7, s.t);
    g.run(x => g.mini(artist, x, 10, 0), miniW(artist), 2, 10, 80, 5, s.t);
    const chip = (t, x) => { g.rect(x, 41, miniW(t) + 2, 7, 1); g.mini(t, x + 1, 42, 0); };
    if (blink(s)) return;
    chip(time(s.pos), 0); const l = time(s.dur - s.pos); chip(l, 82 - miniW(l));
  },
  menu(g, s) { // signs come up the road; the nearest one is chosen
    g.fill(1); STARS.forEach(([x, y]) => g.px(x, y - 15, 0)); road(g, { trip: s.trip + s.menuAt * 3 }, 32);
    const n = MENU[mod(s.menuI, MENU.length)], off = clamp(s.menuI - s.menuAt, -1, 1), k = 1 - Math.abs(off) * .6;
    const w = Math.round(80 * k), h = Math.round(38 * k), x = Math.round(42 - w / 2), y = Math.round(2 + (1 - k) * 25);
    g.rect(x + 8 * k, y + h, 3, 48, 0); g.rect(x + w - 8 * k - 3, y + h, 3, 48, 0);
    g.box(x - 1, y - 1, w + 2, h + 2, 1); g.box(x, y, w, h, 0);
    if (k < .85) return;
    g.box(x + 2, y + 2, w - 4, h - 4, 1); g.box(x + 3, y + 3, w - 6, h - 6, 0);
    ICON[n](g, 32, y + 4, 1, 0); g.bold(n, Math.round(42 - boldW(n) / 2), y + h - 11);
  },
  list(g, s) { // a distance board: name left, length right
    g.fill(1); g.box(1, 1, 82, 46, 0); g.box(2, 2, 80, 44, 1);
    g.clip(3, 3, 78, 42);
    for (let i = Math.floor(s.listAt) - 2; i <= s.listAt + 3; i++) {
      const tr = TRACKS[mod(i, TRACKS.length)], y = Math.round(18 + (i - s.listAt) * 14), on = i === s.listI;
      if (on) g.box(4, y - 1, 76, 13, 0);
      const ink = on ? 0 : 1; g.clip(3, 3, 78, 42);
      if (on) { g.clip(6, 3, 55, 42); const w = boldW(tr[0]), o = w > 55 ? Math.floor(Math.max(0, (s.t % (w / 14 + 2)) - 1) * 14) : 0; g.bold(tr[0], 6 - Math.min(o, Math.max(0, w - 55)), y + 2, 1); }
      else { g.clip(6, 3, 55, 42); g.mini(tr[0], 6, y + 3, 0); }
      g.clip(3, 3, 78, 42); g.miniR(time(tr[2]), 79, y + 3, 1 - ink);
    }
    g.noClip();
  },
  volume(g, s) { // speedometer
    g.fill(1);
    const a = v => Math.PI * (1.08 + 0.84 * v / 100 );
    for (let i = 0; i <= 50; i++) { const q = a(i * 2), r = i % 5 ? 39 : 35; if (i * 2 <= s.volAt || i % 5 === 0) g.line(42 + Math.cos(q) * r, 45 + Math.sin(q) * r, 42 + Math.cos(q) * 41, 45 + Math.sin(q) * 41, 0); }
    const q = a(s.volAt); for (const d of [-.02, 0, .02]) g.line(42 + Math.cos(q + d) * 24, 45 + Math.sin(q + d) * 24, 42 + Math.cos(q) * 33, 45 + Math.sin(q) * 33, 0);
    const n = String(Math.round(s.volAt)), w = n.length * 12; g.stretch(n, 42 - w / 2, 27, w, 18, { on: 0, max: 3 });
  },
};

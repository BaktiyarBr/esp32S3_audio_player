// 21 x 21 icons made of shapes. a = ink, b = paper.
const ICON = {
  Library(g, x, y, a, b) { [[0, 4, 17], [5, 4, 21], [10, 4, 19]].forEach(([i, w, h]) => { g.rect(x + i, y + 21 - h, w, h, a); g.rect(x + i + 1, y + 24 - h, w - 2, 2, b); });
    for (let j = 0; j < 19; j++) g.rect(x + 14 + Math.floor(j / 5), y + 2 + j, 4, 1, a); },
  Radio(g, x, y, a, b) { g.line(x + 3, y + 7, x + 17, y, a); g.box(x, y + 7, 21, 14, a); g.disc(x + 6, y + 14, 4, b); g.disc(x + 6, y + 14, 2, a); g.rect(x + 13, y + 10, 6, 2, b); g.rect(x + 13, y + 14, 2, 4, b); g.rect(x + 17, y + 14, 2, 4, b); },
  Bluetooth(g, x, y, a) { for (const d of [0, 1]) { g.line(x + 10 + d, y, x + 10 + d, y + 20, a); g.line(x + 10 + d, y, x + 15 + d, y + 5, a); g.line(x + 15 + d, y + 5, x + 4 + d, y + 15, a); g.line(x + 4 + d, y + 5, x + 15 + d, y + 15, a); g.line(x + 15 + d, y + 15, x + 10 + d, y + 20, a); } },
  Lyrics(g, x, y, a, b) { g.box(x, y + 1, 21, 15, a); g.rect(x + 4, y + 15, 5, 3, a); g.rect(x + 4, y + 18, 3, 2, a); g.rect(x + 4, y + 5, 13, 2, b); g.rect(x + 4, y + 9, 8, 2, b); },
  Alarm(g, x, y, a, b) { g.disc(x + 3, y + 4, 3, a); g.disc(x + 17, y + 4, 3, a); g.disc(x + 10, y + 11, 9.4, b); g.disc(x + 10, y + 11, 8.6, a); g.disc(x + 10, y + 11, 6.3, b); g.rect(x + 10, y + 7, 2, 5, a); g.rect(x + 10, y + 11, 5, 2, a); g.rect(x + 3, y + 19, 3, 2, a); g.rect(x + 15, y + 19, 3, 2, a); },
  Settings(g, x, y, a, b) { [[2, 5], [9, 12], [16, 7]].forEach(([i, k]) => { g.rect(x + i, y, 3, 21, a); g.rect(x + i - 2, y + k - 1, 7, 6, b); g.box(x + i - 2, y + k, 7, 4, a); }); },
  Queue(g, x, y, a) { for (let i = 0; i < 4; i++) g.rect(x + (i ? 0 : 7), y + 2 + i * 5, i ? 21 : 14, 3, a); for (let i = 0; i < 4; i++) g.rect(x + i, y + i, 1, 7 - 2 * i, a); },
  Sources(g, x, y, a, b) { g.box(x + 3, y, 15, 21, a); for (let j = 0; j < 4; j++) g.rect(x + 3, y + j, 4 - j, 1, b); for (let i = 0; i < 3; i++) g.rect(x + 8 + i * 3, y + 2, 2, 5, b); g.rect(x + 6, y + 11, 9, 7, b); },
  Visualizer(g, x, y, a) { [7, 14, 21, 11, 17].forEach((h, i) => g.rect(x + i * 4 + 1, y + 21 - h, 3, h, a)); },
  Sleep(g, x, y, a, b) { g.disc(x + 9, y + 11, 9.4, a); g.disc(x + 14, y + 7, 8, b); g.rect(x + 14, y + 1, 6, 1, a); g.line(x + 19, y + 1, x + 14, y + 6, a); g.rect(x + 14, y + 6, 6, 1, a); },
  Info(g, x, y, a, b) { g.disc(x + 10, y + 10, 10.3, a); g.rect(x + 9, y + 4, 3, 3, b); g.rect(x + 9, y + 9, 3, 8, b); },
  Update(g, x, y, a) { g.rect(x + 8, y, 5, 8, a); for (let i = 0; i < 7; i++) g.rect(x + 4 + i, y + 7 + i, 13 - 2 * i, 1, a); g.rect(x, y + 13, 3, 8, a); g.rect(x + 18, y + 13, 3, 8, a); g.rect(x, y + 18, 21, 3, a); },
  USB(g, x, y, a, b) { g.box(x + 5, y, 11, 9, a); g.rect(x + 7, y + 3, 2, 3, b); g.rect(x + 12, y + 3, 2, 3, b); g.box(x + 3, y + 8, 15, 8, a); g.rect(x + 9, y + 16, 3, 5, a); },
  Wifi(g, x, y, a) { for (const r of [19, 13, 7]) for (let j = 0; j < 20; j++) for (let i = -10; i <= 10; i++) { const d = Math.hypot(i, 19 - j); if (d <= r && d > r - 2.6 && Math.abs(i) <= 20 - j) g.px(x + 10 + i, y + j, a); } g.disc(x + 10, y + 19, 1.5, a); },
  Search(g, x, y, a, b) { g.disc(x + 8, y + 8, 8.3, a); g.disc(x + 8, y + 8, 5.3, b); for (let i = -1; i < 3; i++) g.line(x + 13 + i, y + 14, x + 18 + i, y + 19, a); },
  Battery(g, x, y, a, b) { g.box(x, y + 4, 18, 13, a); g.rect(x + 18, y + 8, 3, 5, a); g.rect(x + 2, y + 6, 14, 9, b); g.rect(x + 3, y + 7, 3, 7, a); },
};
function transport(g, playing, x, y, on) {
  if (playing) for (let i = 0; i < 3; i++) g.rect(x + i, y + i, 1, 5 - 2 * i, on);
  else { g.rect(x, y, 1, 5, on); g.rect(x + 2, y, 1, 5, on); }
}

// 5 x 7 status icons, for the edges of a screen.
const SMALL = { bt: '..#..|#.##.|.###.|..#..|.###.|#.##.|..#..', wifi: '.###.|#...#|..#..|.#.#.|.....|..#..|.....', sd: '.####|#.#.#|#####|#...#|#...#|#...#|#####',
  lock: '.###.|#...#|#...#|#####|##.##|##.##|#####' };
const small = (g, n, x, y, on) => g.dots(SMALL[n].split('|'), x, y, on);
// Lying battery, 9 x 5. Blinks when low.
function battery(g, s, x, y, on) {
  if (s.batt < 15 && s.t % 1 > .6) return;
  g.rect(x, y, 8, 5, on); g.rect(x + 1, y + 1, 6, 3, 1 - on); g.rect(x + 8, y + 1, 1, 3, on); g.rect(x + 1, y + 1, Math.ceil(s.batt / 100 * 6), 3, on);
}

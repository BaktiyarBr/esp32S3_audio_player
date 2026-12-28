// 84 x 48, 1-bit framebuffer plus the drawing calls. No canvas text and no
// anti-aliasing: whatever shows here can be drawn by aka_lcd on the player.
const W = 84, H = 48;

const BAYER = [0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5];

const repeat = (n, v) => Array(Math.max(0, n)).fill(v);
const clamp = (v, a, b) => Math.min(b, Math.max(a, v));

class Lcd {
  constructor() { this.fb = new Uint8Array(W * H); this.noClip(); }
  clip(x, y, w, h) { this.c = [x, y, x + w, y + h]; }
  noClip() { this.c = [0, 0, W, H]; }
  px(x, y, on = 1) { // on: 1 dark, 0 clear, 2 flip
    x = Math.round(x); y = Math.round(y);
    const c = this.c;
    if (x < Math.max(0, c[0]) || y < Math.max(0, c[1]) || x >= Math.min(W, c[2]) || y >= Math.min(H, c[3])) return;
    this.fb[y * W + x] = on === 2 ? 1 - this.fb[y * W + x] : on;
  }
  fill(on) { this.fb.fill(on); }
  rect(x, y, w, h, on = 1) { x = Math.round(x); y = Math.round(y); for (let j = 0; j < h; j++) for (let i = 0; i < w; i++) this.px(x + i, y + j, on); }
  box(x, y, w, h, on = 1) { // filled, with the corner pixels left out
    this.rect(x + 1, y, w - 2, h, on); this.rect(x, y + 1, 1, h - 2, on); this.rect(x + w - 1, y + 1, 1, h - 2, on);
  }
  shade(x, y, w, h, level, on = 1) { // level 0..16, ordered dither
    for (let j = y; j < y + h; j++) for (let i = x; i < x + w; i++) if (BAYER[(j & 3) * 4 + (i & 3)] < level) this.px(i, j, on);
  }
  line(x0, y0, x1, y1, on = 1) {
    const n = Math.max(1, Math.ceil(Math.max(Math.abs(x1 - x0), Math.abs(y1 - y0))));
    for (let i = 0; i <= n; i++) this.px(x0 + (x1 - x0) * i / n, y0 + (y1 - y0) * i / n, on);
  }
  disc(cx, cy, r, on = 1) {
    for (let y = Math.floor(cy - r); y <= cy + r + 1; y++) for (let x = Math.floor(cx - r); x <= cx + r + 1; x++)
      if ((x - cx) ** 2 + (y - cy) ** 2 <= r * r) this.px(x, y, on);
  }
  mini(s, x, y, on = 1) {
    for (const { rows, up, down } of glyphs(s, MINI)) {
      this.dots(rows, x, y, on);
      const mid = m => x + Math.floor((rows[0].length - m[0].length) / 2);
      if (up) this.dots(up, mid(up), y - 2, on);
      if (down) this.dots(down, mid(down), y + 5, on);
      x += rows[0].length + 1;
    }
  }
  dots(rows, x, y, on) { rows.forEach((row, j) => [...row].forEach((c, i) => c === '#' && this.px(x + i, y + j, on))); }
  miniR(s, right, y, on = 1) { this.mini(s, right - miniW(s), y, on); }
  // Text in a box; scrolls round when it does not fit.
  run(draw, width, x, y, w, h, t) {
    const old = this.c; this.clip(x, y, w, h);
    if (width <= w) draw(x); else {
      const span = width + 14, off = Math.floor(Math.max(0, (t % (span / 14 + 1.5)) - 1.5) * 14);
      draw(x - off); draw(x - off + span);
    }
    this.c = old;
  }
  // Stretch type: sets `s` exactly w wide and h high, as heavy as fits.
  // grow(i, n) may shrink single letters; anchor 0 = top, 1 = bottom.
  stretch(s, x, y, w, h, { on = 1, grow, anchor = 1, max = 4 } = {}) {
    const chars = glyphs(s, BOLD);
    const cols = c => c.rows[0].length, st = c => STRETCH[c.key] || [2];
    const slots = chars.reduce((n, c) => n + st(c).length, 0);
    const need = (k, g) => chars.reduce((n, c) => n + (cols(c) - st(c).length) * k + st(c).length, 0) + (chars.length - 1) * g;
    let k = max; while (k > 1 && (need(k, Math.min(k, 2)) > w || h < 7 * k)) k--;
    const gap = need(k, Math.min(k, 2)) <= w && w > 30 ? Math.min(k, 2) : 1;
    const extra = Math.max(0, w - need(k, gap));
    let used = 0, cx = Math.round(x);
    chars.forEach((c, n) => {
      const rows = c.rows, map = [];
      for (let i = 0; i < cols(c); i++) {
        if (!st(c).includes(i)) { map.push(...repeat(k, i)); continue; }
        const more = Math.floor(extra * (used + 1) / slots) - Math.floor(extra * used / slots); used++;
        map.push(...repeat(1 + more, i));
      }
      let gh = Math.max(7, Math.round(h * (grow ? grow(n, chars.length) : 1)));
      const top = Math.round(y + (h - gh) * anchor), roomy = c.up && gh >= 14; // a big letter makes room for its mark
      if (roomy) gh -= 2 * (k > 1 ? 2 : 1) + 1;
      const kv = Math.max(1, Math.min(k, Math.floor(gh / 7))), mid = kv === 1 && gh > 11 ? 2 : kv;
      const left = Math.max(0, gh - 4 * kv - mid), a = Math.ceil(left / 2);
      const vm = [...repeat(kv, 0), ...repeat(kv, 1), ...repeat(a, 2), ...repeat(mid, 3), ...repeat(left - a, 4), ...repeat(kv, 5), ...repeat(kv, 6)];
      const m = roomy && k > 1 ? 2 : 1, y0 = roomy ? top + 2 * m + 1 : top;
      vm.forEach((r, j) => map.forEach((q, i) => rows[r][q] === '#' && this.px(cx + i, y0 + j, on)));
      const mark = (d, yy) => d.forEach((row, j) => [...row].forEach((q, i) => q === '#' && this.rect(cx + Math.floor((map.length - row.length * m) / 2) + i * m, yy + j * m, m, m, on)));
      if (c.up) mark(c.up, y0 - 2 * m - 1); if (c.down) mark(c.down, y0 + gh);
      cx += map.length + gap;
    });
  }
  bold(s, x, y, on = 1, h = 7) { this.stretch(s, x, y, 0, h, { on, max: 1 }); }
}

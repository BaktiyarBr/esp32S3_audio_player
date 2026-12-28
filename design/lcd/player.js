// The mock-up's behaviour: keys, navigation, the simulated panel, the page.
{
const $ = id => document.getElementById(id);
const INFO = {
  tape: ['Cassette', 'The screen is the tape. Reels turn while music plays and tape moves from the left reel to the right, so the packs show how far along you are. Lists are spines on a shelf.'],
  type: ['Loud type', 'The title fills the screen and each letter is a level bar. The screen turns black from left to right as the song plays. The bottom line takes turns between artist and format.'],
};
const HOLD_MS = 700, calm = matchMedia('(prefers-reduced-motion: reduce)').matches;
const s = { look: 'tape', stack: ['now'], playing: !calm, track: 0, cur: TRACKS[0], pos: 121, vol: 42, volAt: 42, t: 0, reel: 0, batt: 76, locked: false, query: 'JO',
  bands: Array(14).fill(.4), peaks: Array(14).fill(.4), set: SETTINGS.map(x => x[2]), sel: {}, at: {}, volUntil: 0, toast: '', toastUntil: 0 };
const top = () => s.stack[s.stack.length - 1];
const open = n => { if (top() !== n) s.stack = [...s.stack, n]; s.t = 0; s.volUntil = 0; };
const toast = t => { s.toast = t; s.toastUntil = performance.now() + 1400; };
const play = (cur, i = s.track) => { s.cur = cur; s.track = i; s.pos = 0; s.t = 0; s.playing = true; };
const setTrack = i => play(TRACKS[mod(i, TRACKS.length)], mod(i, TRACKS.length));
const back = () => { if (top() === 'now') open('menu'); else { s.stack = s.stack.length > 1 ? s.stack.slice(0, -1) : ['now']; s.t = 0; } };
const free = f => () => s.locked ? toast('Locked') : f();
function setLook(l) {
  s.look = l; s.set = s.set.map((v, i) => i ? v : LOOK_IDS.indexOf(l)); [$('name').textContent, $('about').textContent] = INFO[l];
  document.querySelectorAll('#tabs button').forEach(b => b.setAttribute('aria-pressed', b.dataset.d === l));
}
const turn = d => free(() => {
  const n = top(), d_ = SCREENS[n], i = s.sel[n] || 0;
  if (n === 'menu' || n === 'search') s.sel[n] = i + d; // these go round
  else if (d_.rows) s.sel[n] = clamp(i + d, 0, d_.rows(s).length - 1);
  else { s.vol = clamp(s.vol + d * 2, 0, 100); if (n !== 'volume') s.volUntil = performance.now() + 1300; }
  if (d_.rows) s.t = 0;
  angle += d * 15; $('knob').firstChild.style.transform = `rotate(${angle}deg)`;
})();
const push = free(() => {
  const n = top(), i = s.sel[n] || 0;
  if (n === 'now' || n === 'volume') s.playing = !s.playing;
  else if (n === 'menu') open(MENU[mod(i, MENU.length)][1]);
  else if (n === 'library' || n === 'queue') { setTrack(i); s.stack = ['now']; }
  else if (n === 'radio') { play({ title: STATIONS[i], artist: 'Internet radio', dur: 0, album: 'Live stream', codec: 'AAC', bits: '' }); s.stack = ['now']; }
  else if (n === 'settings') { s.set = s.set.map((v, k) => k === i ? mod(v + 1, SETTINGS[k][1].length) : v); if (i === 0) { setLook(LOOK_IDS[s.set[0]]); toast(LOOK_NAMES[s.set[0]]); } }
  else if (n === 'search') s.query = s.query.length > 7 ? '' : s.query + LETTERS[mod(i, 36)];
  else if (n === 'confirm') { back(); toast('Deleted'); }
  else if (!SCREENS[n].rows) back();
});
const hold = { knob: free(() => { if (top() === 'queue') open('confirm'); else if (top() === 'card') back(); else open('card'); }),
  k4: () => { s.locked = !s.locked; toast(s.locked ? 'Locked' : 'Unlocked'); } };
const click = { k1: free(() => { s.playing = !s.playing; }), k2: free(() => setTrack(s.track - 1)), k3: free(() => setTrack(s.track + 1)), k4: free(back), knob: push };
let angle = 0, wheel = 0, drag = null, used = false, timer = 0;
for (const id in click) {
  const b = $(id);
  b.addEventListener('pointerdown', () => { used = false; if (hold[id]) timer = setTimeout(() => { used = true; hold[id](); }, HOLD_MS); });
  for (const e of ['pointerup', 'pointerleave', 'pointercancel']) b.addEventListener(e, () => clearTimeout(timer));
  b.addEventListener('contextmenu', e => e.preventDefault());
  b.addEventListener('click', () => { if (!used) click[id](); used = false; });
}
const knob = $('knob');
knob.addEventListener('wheel', e => { e.preventDefault(); wheel += e.deltaY; if (Math.abs(wheel) >= 40) { turn(Math.sign(wheel)); wheel = 0; } }, { passive: false });
knob.addEventListener('pointerdown', e => { drag = e.clientX - e.clientY; knob.setPointerCapture(e.pointerId); });
knob.addEventListener('pointermove', e => { if (drag === null) return; const d = e.clientX - e.clientY - drag; if (Math.abs(d) > 14) { clearTimeout(timer); turn(Math.sign(d)); drag += Math.sign(d) * 14; used = true; } });
for (const e of ['pointerup', 'pointercancel']) knob.addEventListener(e, () => { drag = null; });
addEventListener('click', e => { if (e.detail && document.activeElement) document.activeElement.blur(); }); // keep the keyboard on the player
addEventListener('keydown', e => {
  if (e.ctrlKey || e.metaKey || e.altKey) return;
  const k = e.key.length === 1 ? e.key.toLowerCase() : e.key, on = e.target.closest && e.target.closest('button');
  if (on && (k === 'Enter' || k === ' ')) return;
  const f = { ArrowRight: () => turn(1), ArrowLeft: () => turn(-1), Enter: push, ' ': click.k1, p: click.k2, n: click.k3, m: click.k4, i: hold.knob, l: hold.k4 }[k];
  if (f) { e.preventDefault(); f(); }
});
for (const id of ['light', 'ghost']) $(id).onclick = () => $(id).setAttribute('aria-pressed', $(id).getAttribute('aria-pressed') !== 'true');
const on = id => $(id).getAttribute('aria-pressed') === 'true';
$('tabs').innerHTML = LOOK_IDS.map(d => `<button data-d="${d}">${INFO[d][0]}</button>`).join('');
$('tabs').onclick = e => { const b = e.target.closest('button'); if (b) setLook(b.dataset.d); };
$('rows').innerHTML = Object.keys(SCREENS).map(n => `<div class="pair"><h3>${SCREENS[n].name}</h3>` + LOOK_IDS.map(l =>
  `<button data-d="${l}" data-v="${n}" aria-label="${SCREENS[n].name}, ${INFO[l][0]}"><canvas width="84" height="48"></canvas></button>`).join('') + '</div>').join('');
$('rows').onclick = e => { const b = e.target.closest('button'); if (!b) return; setLook(b.dataset.d); s.stack = b.dataset.v === 'now' ? ['now'] : ['now', b.dataset.v]; s.t = 0; scrollTo({ top: 0, behavior: calm ? 'auto' : 'smooth' }); };
const seen = new Set(), watch = new IntersectionObserver(l => l.forEach(x => x.isIntersecting ? seen.add(x.target) : seen.delete(x.target)));
document.querySelectorAll('.pair button').forEach(b => watch.observe(b));

const g = new Lcd(), level = new Float32Array(W * H);
const PANEL = { dim: [[176, 186, 158], [31, 36, 30]], lit: [[150, 205, 236], [16, 34, 66]] };
const mix = ([a, b], v) => a.map((c, i) => Math.round(c + (b[i] - c) * v));
function blit(canvas, src, look) {
  const c = canvas.getContext('2d'), im = c.createImageData(W, H);
  for (let i = 0; i < W * H; i++) { im.data.set(mix(look, src[i]), i * 4); im.data[i * 4 + 3] = 255; }
  c.putImageData(im, 0, 0);
}
function drawBig(look) {
  const c = $('lcd').getContext('2d'); c.fillStyle = `rgb(${look[0]})`; c.fillRect(0, 0, 672, 384);
  for (let i = 0; i < W * H; i++) if (level[i] > .02) { c.fillStyle = `rgb(${mix(look, level[i])})`; c.fillRect(i % W * 8, Math.floor(i / W) * 8, 7.4, 7.4); }
}
function step(dt, now) {
  s.t += dt;
  if (s.playing) { s.pos += dt; s.reel += dt; if (s.cur.dur && s.pos >= s.cur.dur) setTrack(s.track + 1); }
  const beat = Math.exp(-4 * (now / 1000 * 1.6 % 1));
  s.bands = s.bands.map((b, i) => {
    const v = s.playing ? clamp((.75 - i * .025) * (.35 + .65 * Math.abs(Math.sin(now / 1000 * (1.3 + i * .37) + i * 2))) + beat * (i < 5 ? .4 : .12), 0, 1) : .1;
    return b + (v - b) * (v > b ? .6 : .14);
  });
  s.peaks = s.peaks.map((p, i) => Math.max(s.bands[i], p - dt * .35));
  const ease = (a, b) => Math.abs(b - a) < .01 ? b : a + (b - a) * (calm ? 1 : .35);
  s.volAt = ease(s.volAt, s.vol); for (const n in s.sel) s.at[n] = ease(s.at[n] || 0, s.sel[n]);
}
const SHOW = { library: 2, menu: 0, radio: 1, search: 6, info: 1, alarm: 0 }; // the row that a card shows
let last = 0, lastCards = 0;
function frame(now) {
  requestAnimationFrame(frame);
  if (now - last < 32) return;
  const dt = Math.min(.1, (now - last) / 1000); last = now; step(dt, now);
  const look = PANEL[on('light') ? 'lit' : 'dim'], n = now < s.volUntil ? 'volume' : top();
  drawScreen(g, s.look, n, s, s.sel[n] || 0, s.at[n] || 0);
  if (now < s.toastUntil) { g.noClip(); LOOKS[s.look].toast(g, s, s.toast); }
  for (let i = 0; i < level.length; i++) level[i] += (g.fb[i] - level[i]) * (on('ghost') ? .4 : 1);
  drawBig(look); blit($('tiny'), level, look);
  if (now - lastCards < 95) return; lastCards = now;
  const demo = { ...s, t: now / 1000, set: SETTINGS.map(x => x[2]), query: 'JO' };
  seen.forEach(b => { const v = b.dataset.v; demo.set[0] = LOOK_IDS.indexOf(b.dataset.d); drawScreen(g, b.dataset.d, v, demo, SHOW[v] || 0); blit(b.firstChild, g.fb, look); });
}
setLook('tape'); requestAnimationFrame(frame);
}

// Prints one mock-up screen in the format of the firmware's `lcd dump`: 48 rows
// of 84 characters, "#" dark, "." clear. The reference pictures for host tests:
//   node design/lcd/render.js <tape|type> <screen> [row] [state as JSON]
//   node design/lcd/render.js tape now 0 '{"track":3,"pos":60,"locked":true}'
// Screens are the keys of SCREENS in data.js, or "toast" with {"toast":"Locked"}.
const fs = require('fs'), path = require('path');
const src = ['fonts', 'lcd', 'icons', 'data', 'looks'].map(f => fs.readFileSync(path.join(__dirname, f + '.js'), 'utf8')).join('\n');
const m = new Function(src + '\nreturn { Lcd, drawScreen, SCREENS, TRACKS, SETTINGS, LOOKS };')();
const [look, name, row = '0', json = '{}'] = process.argv.slice(2);
if (!m.LOOKS[look] || (name !== 'toast' && !m.SCREENS[name])) { console.error('usage: render.js <tape|type> <' + Object.keys(m.SCREENS).join('|') + '|toast> [row] [json]'); process.exit(2); }
const s = { playing: true, pos: 0, vol: 42, volAt: 42, t: 0, reel: 0, batt: 76, locked: false, query: 'JO', track: 0, toast: '',
  bands: Array(14).fill(1), peaks: Array(14).fill(1), set: m.SETTINGS.map(x => x[2]), ...JSON.parse(json) };
s.volAt = s.vol; s.cur = s.cur || m.TRACKS[s.track]; s.set[0] = look === 'tape' ? 0 : 1;
const g = new m.Lcd();
if (name === 'toast') m.LOOKS[look].toast(g, s, s.toast); else m.drawScreen(g, look, name, s, Number(row));
for (let y = 0; y < 48; y++) console.log([...g.fb.slice(y * 84, y * 84 + 84)].map(v => v ? '#' : '.').join(''));

// Sample content, and which screens there are. Every firmware screen is one of
// a few kinds, so a look only has to draw the kinds.
const TRACKS = [
  ['Teardrop', 'Massive Attack', 330, 'Mezzanine', 'FLAC', '24/96'], ['So What', 'Miles Davis', 562, 'Kind of Blue', 'DSD64', ''],
  ['Paranoid Android', 'Radiohead', 387, 'OK Computer', 'FLAC', '16/44'], ['Группа крови', 'Кино', 285, 'Группа крови', 'MP3', ''],
  ['Jóga', 'Björk', 305, 'Homogenic', 'ALAC', '16/44'], ['Shine On You Crazy Diamond', 'Pink Floyd', 811, 'Wish You Were Here', 'FLAC', '24/192'],
  ['Hoppípolla', 'Sigur Rós', 268, 'Takk...', 'OPUS', ''], ['Aja', 'Steely Dan', 480, 'Aja', 'WAV', '16/44'],
].map(([title, artist, dur, album, codec, bits]) => ({ title, artist, dur, album, codec, bits }));
const STATIONS = ['FIP', 'KEXP', 'NTS 1', 'SomaFM Drone Zone', 'Radio Paradise'];
const LYRICS = ['First sample line', 'The line being sung', 'Next line goes here', 'And one more line'];
const LOOK_NAMES = ['Cassette', 'Loud type'];
const LOOK_IDS = ['tape', 'type'];
const time = s => { const h = Math.floor(s / 3600), m = Math.floor(s / 60) % 60, x = String(Math.floor(s % 60)).padStart(2, '0'); return h ? `${h}:${String(m).padStart(2, '0')}:${x}` : `${m}:${x}`; };
const mod = (a, n) => ((a % n) + n) % n;
// A settings row: [label, choices, index chosen].
const SETTINGS = [['Look', LOOK_NAMES, 0], ['EQ', ['Flat', 'Warm', 'Bright', 'Bass'], 1], ['Gain', ['Low', 'High'], 1], ['ReplayGain', ['Off', 'Track', 'Album'], 0],
  ['Backlight', ['Off', '30%', '70%', '100%'], 2], ['Contrast', ['50', '60', '70'], 1], ['Auto-off', ['Never', '15 min', '30 min'], 0], ['Resume', ['Off', 'On'], 1], ['Gapless', ['Off', 'On'], 1]];
const MENU = [['Library', 'library'], ['Queue', 'queue'], ['Radio', 'radio'], ['Sources', 'sources'], ['Bluetooth', 'bluetooth'], ['Lyrics', 'lyrics'], ['Visualizer', 'meter'],
  ['Alarm', 'alarm'], ['Sleep', 'sleep'], ['Wi-Fi', 'wifi', 'Wifi'], ['USB', 'usb'], ['Search', 'search'], ['Settings', 'settings'], ['Update', 'update'], ['System info', 'info', 'Info']];
const SCREENS = {
  now: { name: 'Now playing', kind: 'now' }, card: { name: 'Track card (hold knob)', kind: 'card' },
  volume: { name: 'Volume', kind: 'volume' }, menu: { name: 'Menu', kind: 'menu' },
  library: { name: 'Library', kind: 'rows', rows: () => TRACKS.map(t => [t.title, time(t.dur)]) },
  queue: { name: 'Queue', kind: 'rows', rows: s => TRACKS.map((t, i) => [t.title, i === s.track ? 'NOW' : String(i + 1)]) },
  radio: { name: 'Radio', kind: 'rows', rows: () => STATIONS.map(n => [n, 'LIVE']) },
  settings: { name: 'Settings', kind: 'rows', values: true, rows: s => SETTINGS.map(([l, c], i) => [l, c[s.set[i]]]) },
  sources: { name: 'Sources', kind: 'rows', values: true, rows: () => [['SD card', 'On'], ['AirPlay', 'Off'], ['USB audio', 'Off'], ['Snapcast', 'Off'], ['Spotify', 'N/A']] },
  bluetooth: { name: 'Bluetooth', kind: 'rows', values: true, rows: () => [['Bluetooth', 'On'], ['iPhone', 'Paired'], ['Pair new', 'PIN'], ['Forget all', '']] },
  alarm: { name: 'Alarm', kind: 'rows', values: true, rows: () => [['Alarm', '7:30'], ['Days', 'Mon-Fri'], ['Sound', 'Radio'], ['Volume', '35']] },
  wifi: { name: 'Wi-Fi', kind: 'rows', values: true, rows: () => [['Network', 'Home'], ['Signal', '-61'], ['Address', '.1.42']] },
  info: { name: 'System info', kind: 'rows', values: true, rows: () => [['Firmware', '1.4.0'], ['Battery', '76%'], ['Card free', '41 GB'], ['Tracks', '5210']] },
  search: { name: 'Search', kind: 'search' }, lyrics: { name: 'Lyrics', kind: 'lyrics' }, meter: { name: 'Visualizer', kind: 'meter' },
  update: { name: 'Update', kind: 'progress', title: 'Updating', hint: 'Keep it on', p: s => (s.t / 12) % 1 },
  charge: { name: 'Charging', kind: 'progress', title: 'Charging', hint: 'Full in 0:50', p: s => .62 + .03 * Math.sin(s.t * 2) },
  sleep: { name: 'Sleep timer', kind: 'progress', title: 'Sleep', hint: '18 min left', p: () => .4 },
  confirm: { name: 'Question', kind: 'confirm', title: 'Delete it?', text: 'Road trip.m3u8' },
  nocard: { name: 'Error', kind: 'notice', icon: 'Sources', title: 'No card', text: 'E01 Put an SD card in' },
  low: { name: 'Battery empty', kind: 'notice', icon: 'Battery', title: 'Battery', text: '3% Plug in now' },
  usb: { name: 'USB disk', kind: 'notice', icon: 'USB', title: 'USB disk', text: 'Eject before unplugging' },
  idle: { name: 'Nothing playing', kind: 'notice', icon: 'Library', title: 'No track', text: 'Menu to pick music' },
  splash: { name: 'Start-up', kind: 'splash' },
};
const LETTERS = 'ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789';
// A stand-in cover, 32 x 32: a drop over water, dithered.
function cover(g, x, y) {
  for (let j = 0; j < 32; j++) for (let i = 0; i < 32; i++) {
    const inDrop = Math.hypot(i - 16, (j - 15) * .9) < 7 || (j < 13 && j > 3 && Math.abs(i - 16) < (j - 3) * .62);
    const v = inDrop ? (i < 14 ? 1 : 5 + (i - 14) * .8) : j > 23 ? 8 + 6 * Math.sin(j * 1.9 + Math.hypot(i - 16, 0) * .35) : 15 - j * .28;
    g.px(x + i, y + j, BAYER[(j & 3) * 4 + (i & 3)] < v ? 1 : 0);
  }
}

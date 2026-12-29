// The source picker as the mock-up draws rows with values, with the firmware's
// sources: `node render_rows.js <tape|type> [row]` prints it, with that row
// chosen, in the format of `lcd dump`. AirPlay plays, Spotify is not in the
// build.
const fs = require('fs');
const path = require('path');

const design = path.join(__dirname, '../../../../../design/lcd');
const source = ['fonts', 'lcd', 'icons', 'data', 'looks']
  .map(name => fs.readFileSync(path.join(design, name + '.js'), 'utf8')).join('\n');
const { Lcd, LOOKS } = new Function(source + '\nreturn { Lcd, LOOKS };')();

const rows = [['SD card', 'Off'], ['AirPlay', 'On'], ['USB audio', 'Off'],
  ['Lyrion', 'Off'], ['Snapcast', 'Off'], ['Spotify', 'N/A']];
const chosen = Number(process.argv[3] || 0);
const g = new Lcd();
LOOKS[process.argv[2]].rows(g, { t: 0 }, { rows, at: chosen, i: chosen, values: true });
for (let y = 0; y < 48; y++) {
  console.log([...g.fb.slice(y * 84, y * 84 + 84)].map(v => (v ? '#' : '.')).join(''));
}

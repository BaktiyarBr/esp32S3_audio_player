// The reference pictures of the type for test_look.c, drawn with the mock-up's
// code: `node render_type.js <text>` prints mini, bold and stretched type of the
// text in the format of `lcd dump`.
const fs = require('fs');
const path = require('path');

const design = path.join(__dirname, '../../../../../design/lcd');
const source = ['fonts', 'lcd']
  .map(name => fs.readFileSync(path.join(design, name + '.js'), 'utf8')).join('\n');
const { Lcd } = new Function(source + '\nreturn { Lcd };')();

const text = process.argv[2];
const g = new Lcd();
g.mini(text, 2, 3);
g.bold(text, 2, 13);
g.stretch(text, 2, 25, 80, 21);
for (let y = 0; y < 48; y++) {
  console.log([...g.fb.slice(y * 84, y * 84 + 84)].map(v => (v ? '#' : '.')).join(''));
}

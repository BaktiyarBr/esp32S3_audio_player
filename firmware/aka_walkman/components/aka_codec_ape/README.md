# aka_codec_ape

Monkey's Audio (`.ape`), file versions 3.97 to 3.99, all compression levels, 8,
16 and 24 bits, mono and stereo. Every frame's checksum is compared, so a
damaged file ends in an error. Older versions and more than two channels are
unsupported. `CONFIG_AKA_CODEC_APE` drops it from the image.

The higher levels filter up to 1280 taps a sample. Only `normal` and `high`
are meant to play in real time.

## demac/

libdemac from [Rockbox](https://github.com/Rockbox/rockbox)
(`lib/rbcodec/codecs/demac/libdemac`, commit 176f2d2), GPL 2 or later
(`demac/COPYING`). Changes:

- No static state: the filters and the range decoder live in the caller's
  context, and the filter and history buffers are passed in.
- Only the portable C vector math; the ARM and ColdFire code is gone.
- No output scaling: samples keep the file's bit depth.
- A corrupt stream cannot run past the end of the symbol model, or divide by
  zero through an oversized bit count (before 3.99).

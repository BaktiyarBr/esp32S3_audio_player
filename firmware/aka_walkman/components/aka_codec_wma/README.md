# aka_codec_wma

WMA versions 1 and 2 in ASF (`.wma`), mono and stereo. WMA Pro, Lossless, Voice
and DRM-protected files are unsupported. `CONFIG_AKA_CODEC_WMA` drops it from
the image.

`aka_asf.c` reads the container; `aka_wma.c` drops the transform's priming
frame, adds the last frame's tail, and seeks by packet time.

## rockbox/

The fixed point WMA decoder of [Rockbox](https://github.com/Rockbox/rockbox)
(`lib/rbcodec/codecs/libwma`, with the MDCT, FFT and bitstream code from
`codecs/lib`, commit 176f2d2), derived from FFmpeg. LGPL 2.1 or later
(`rockbox/COPYING.LGPL`); `mdct_lookup.c` and `wmafixed.c` GPL 2 or later
(`rockbox/COPYING.GPL`). Changes:

- All state is in the decoder context, not in static arrays.
- Values read from the stream or the header are range checked, and the read
  position after every frame.
- A frame longer than a superframe is put together as FFmpeg does (low bit
  rates have them).
- An integer overflow in the high band setup is fixed.
- The portable C paths only, with `aka_rb_compat.h` and `aka_wfx.h` in place of
  Rockbox's headers; the VLC builder is the only part of `ffmpeg_bitstream.c`.

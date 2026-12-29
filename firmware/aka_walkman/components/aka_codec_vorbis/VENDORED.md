# Third-party code in aka_codec_vorbis

All of it is under the BSD 3-clause licence (compatible with GPL-3.0); each
folder has its `COPYING`. Only the files that decoding needs are here.

## tremor/

Tremor, the integer-only Vorbis decoder (https://gitlab.xiph.org/xiph/tremor,
commit `820fb32`): the synthesis files, without `vorbisfile`.

Edit, marked `aka_walkman change` in the source:

- `sharedbook.c`, `vorbis_book_init_decode`: two arrays with one entry per code
  word come from the heap instead of the stack.

## libogg/

libogg 1.3.6 (https://github.com/xiph/ogg, tag `v1.3.6`): `bitwise.c` (Tremor
reads packets with it) and the headers `ogg.h` and `os_types.h`. The page
framing is `aka_vbs_ogg.c` instead.

Edits:

- `include/ogg/os_types.h`: `_ogg_malloc` and friends go to `aka_vbs_arena.c`
  (marked `aka_walkman change`).
- `include/ogg/config_types.h`: written by hand; upstream generates it.

## opus/

libopus 1.5.2 (https://github.com/xiph/opus, tag `v1.5.2`): the decoder files of
`src/`, `celt/` and `silk/`. It is built in fixed point; the definitions are in
`CMakeLists.txt`.

Edit, marked `aka_walkman change` in the source:

- `src/opus_multistream_decoder.c`: the buffer of up to 23 KB that
  `opus_multistream_decode` kept on the stack is part of the decoder state.

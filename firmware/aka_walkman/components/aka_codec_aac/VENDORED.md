# Third-party code in aka_codec_aac

## faad2/

FAAD2 2.11.4 (https://github.com/knik0/faad2, tag `2.11.4`): `libfaad/` and
`include/neaacdec.h`. GPL-2.0-or-later, see `faad2/COPYING`. "Code from FAAD2 is
copyright (c) Nero AG, www.nero.com". No file is edited; `CMakeLists.txt` renames
`faad_malloc`/`faad_free` in `common.c` so that `aka_faad_mem.c` provides them.

## alac/

Apple Lossless (https://github.com/macosforge/alac, commit `c38887c`): the files
of `codec/` that decoding needs. Apache-2.0, see `alac/LICENSE`.

Edits, marked `aka_walkman change` in the source:

- `ag_dec.c`: count leading zeros with the CPU instruction; measure the input
  limit of `dyn_decomp` from the current position.
- `dp_dec.c`: no shift by -1 when the shift count of a damaged stream is 0.

`aka_alac.c` replaces `ALACDecoder.cpp`: the same frame parser in C, with bounds
checks on everything read from the stream.

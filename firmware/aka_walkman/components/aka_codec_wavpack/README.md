# aka_codec_wavpack

WavPack (`.wv`) through the codec registry: lossless, and hybrid files without
their correction file. Up to 32 bits and float; mono plays on both channels;
of more than two channels the first pair plays. DSD and WavPack 3 files are
unsupported. `CONFIG_AKA_CODEC_WAVPACK` drops it from the image.

## libwavpack/

The decoding part of [WavPack](https://github.com/dbry/WavPack) 5.8.1 (commit
4827b98), BSD 3-clause (`libwavpack/license.txt`). One change: the block buffer
of the first stream is reserved at open and kept from block to block instead of
allocated for each (`aka_wv_reserve()` and `aka_wv_block()` in `common_utils.c`,
used by `open_utils.c`, `unpack_utils.c` and `unpack_seek.c`), so that decoding
does not allocate.

// Shared inside aka_codec.
#pragma once

#include "aka_codec.h"

#define AKA_CODEC_TAG "codec"

// The registered decoder to use for a stream that starts with `head`, or NULL.
const aka_decoder_t *aka_codec_pick(const char *hint, const uint8_t *head, size_t len);

// A source that replays `head`, already read from `inner`, before the rest of
// it: what probing a source that cannot seek leaves to the decoder. Takes over
// `inner`. NULL without memory, and `inner` is left open.
aka_src_t *aka_src_replay(aka_src_t *inner, const uint8_t *head, size_t len);

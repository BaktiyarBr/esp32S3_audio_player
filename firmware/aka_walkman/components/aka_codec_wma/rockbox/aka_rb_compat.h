// What the vendored Rockbox files expect from Rockbox's own platform headers
// (platform.h, codecs.h, codeclib.h, types.h), for this build. Little-endian.
#pragma once

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define ROCKBOX_LITTLE_ENDIAN

// Rockbox places code and data in on-chip memory with these; here the caller
// decides where the decoder's context goes.
#define ICODE_ATTR
#define ICONST_ATTR
#define IBSS_ATTR
#define MEM_ALIGN_ATTR __attribute__((aligned(16)))

#define DEBUGF(...) do { } while (0)
#define LIKELY(x) __builtin_expect(!!(x), 1)
#define UNLIKELY(x) __builtin_expect(!!(x), 0)

#define swap16(x) __builtin_bswap16(x)
#define swap32(x) __builtin_bswap32(x)

// floor(log2(v)), and 0 for 0.
#define av_log2(v) (31u - (unsigned)__builtin_clz((unsigned)(v) | 1u))

#include "fft.h"
#include "mdct.h"

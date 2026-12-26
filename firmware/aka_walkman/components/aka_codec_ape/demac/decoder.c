/*

libdemac - A Monkey's Audio decoder


Copyright (C) Dave Chapman 2007

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110, USA

*/

// Changed from Rockbox's: the filters are those of the context, chosen by one
// table, and a silent pseudo-stereo frame silences both channels.
#include <inttypes.h>
#include <string.h>

#include "decoder.h"
#include "entropy.h"
#include "filter.h"
#include "predictor.h"

typedef struct {
    int order;
    void (*init)(struct filter_t filter[2], filter_int* buf);
    void (*apply)(struct filter_t* filter, int fileversion, int32_t* data, int count);
} stage_t;

/* The filters of each compression level (1000, 2000, ...), in the order in
   which they are applied. */
static const stage_t levels[][APE_FILTER_STAGES] = {
    {{0, NULL, NULL}},
    {{16, init_filter_16_11, apply_filter_16_11}},
    {{64, init_filter_64_11, apply_filter_64_11}},
    {{32, init_filter_32_10, apply_filter_32_10},
     {256, init_filter_256_13, apply_filter_256_13}},
    {{16, init_filter_16_11, apply_filter_16_11},
     {256, init_filter_256_13, apply_filter_256_13},
     {1280, init_filter_1280_15, apply_filter_1280_15}},
};

#define APE_LEVELS (sizeof(levels) / sizeof(levels[0]))

static const stage_t* stages_of(uint16_t compressiontype)
{
    const unsigned level = compressiontype / 1000u - 1u;
    return levels[level < APE_LEVELS ? level : 0];
}

size_t ape_filter_entries(uint16_t compressiontype, int stage)
{
    const int order = stages_of(compressiontype)[stage].order;
    return order == 0 ? 0 : (size_t)(order * 3 + FILTER_HISTORY_SIZE) * 2;
}

void init_frame_decoder(struct ape_ctx_t* ape_ctx,
                        unsigned char* inbuffer, int* firstbyte,
                        int* bytesconsumed)
{
    const stage_t* stages = stages_of(ape_ctx->compressiontype);

    init_entropy_decoder(ape_ctx, inbuffer, firstbyte, bytesconsumed);
    init_predictor_decoder(&ape_ctx->predictor);

    for (int i = 0; i < APE_FILTER_STAGES && stages[i].order != 0; i++)
        stages[i].init(ape_ctx->filters[i], ape_ctx->filter_buffers[i]);
}

static void apply_filters(struct ape_ctx_t* ape_ctx, int channel,
                          int32_t* data, int count)
{
    const stage_t* stages = stages_of(ape_ctx->compressiontype);

    for (int i = 0; i < APE_FILTER_STAGES && stages[i].order != 0; i++)
        stages[i].apply(&ape_ctx->filters[i][channel], ape_ctx->fileversion,
                        data, count);
}

void decode_chunk(struct ape_ctx_t* ape_ctx,
                  unsigned char* inbuffer, int* firstbyte,
                  int* bytesconsumed,
                  int32_t* decoded0, int32_t* decoded1,
                  int count)
{
    int32_t left, right;

    if ((ape_ctx->channels==1) || ((ape_ctx->frameflags
        & (APE_FRAMECODE_PSEUDO_STEREO|APE_FRAMECODE_STEREO_SILENCE))
        == APE_FRAMECODE_PSEUDO_STEREO)) {

        entropy_decode(ape_ctx, inbuffer, firstbyte, bytesconsumed,
                       decoded0, NULL, count);

        if (ape_ctx->frameflags & APE_FRAMECODE_MONO_SILENCE) {
            /* We are pure silence, so we're done. */
            if (ape_ctx->channels==2)
                memset(decoded1, 0, (size_t)count * sizeof(int32_t));
            return;
        }

        apply_filters(ape_ctx, 0, decoded0, count);

        /* Now apply the predictor decoding */
        predictor_decode_mono(&ape_ctx->predictor,decoded0,count);

        if (ape_ctx->channels==2) {
            /* Pseudo-stereo - copy left channel to right channel */
            memcpy(decoded1, decoded0, (size_t)count * sizeof(int32_t));
        }
    } else { /* Stereo */
        entropy_decode(ape_ctx, inbuffer, firstbyte, bytesconsumed,
                       decoded0, decoded1, count);

        if ((ape_ctx->frameflags & APE_FRAMECODE_STEREO_SILENCE)
            == APE_FRAMECODE_STEREO_SILENCE) {
            /* We are pure silence, so we're done. */
            return;
        }

        /* Apply filters - compression type 1000 doesn't have any */
        apply_filters(ape_ctx, 0, decoded0, count);
        apply_filters(ape_ctx, 1, decoded1, count);

        /* Now apply the predictor decoding */
        predictor_decode_stereo(&ape_ctx->predictor,decoded0,decoded1,count);

        /* Decorrelate */
        while (count--)
        {
            left = *decoded1 - (*decoded0 / 2);
            right = left + *decoded0;

            *(decoded0++) = left;
            *(decoded1++) = right;
        }
    }
}

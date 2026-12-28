// A cover's JPEG as the display's picture, with the decoder in the chip's ROM
// (TJpgDec, baseline pictures only). Covers come from Spotify's image server
// over TLS; their size is bounded here all the same.
#include <stdlib.h>
#include <string.h>

#include "aka_sp_jpeg.h"
#include "aka_sp_mem.h"
#include "rom/tjpgd.h"

#define POOL_BYTES 4096
#define SIDE_MAX 80 // after scaling
#define SCALE_MAX 3

typedef struct {
    const uint8_t *data;
    size_t len;
    size_t at;
    uint8_t *gray;
    unsigned width;
    unsigned height;
} decode_t;

static UINT feed(JDEC *decoder, BYTE *out, UINT wanted)
{
    decode_t *d = decoder->device;
    const size_t left = d->len - d->at;
    const UINT n = wanted < left ? wanted : (UINT)left;
    if (out != NULL) {
        memcpy(out, d->data + d->at, n);
    }
    d->at += n;
    return n;
}

static UINT take(JDEC *decoder, void *bitmap, JRECT *rect)
{
    decode_t *d = decoder->device;
    const uint8_t *rgb = bitmap;
    for (unsigned y = rect->top; y <= rect->bottom; y++) {
        for (unsigned x = rect->left; x <= rect->right; x++, rgb += 3) {
            if (x < d->width && y < d->height) {
                d->gray[y * d->width + x] = (uint8_t)((rgb[0] * 77u + rgb[1] * 150u + rgb[2] * 29u)
                                                      >> 8);
            }
        }
    }
    return 1;
}

bool aka_sp_jpeg_cover(const uint8_t *jpeg, size_t len, uint8_t bits[AKA_SP_COVER_BYTES])
{
    uint8_t *pool = aka_sp_malloc(POOL_BYTES);
    uint8_t *gray = aka_sp_malloc(SIDE_MAX * SIDE_MAX);
    decode_t d = {.data = jpeg, .len = len, .gray = gray};
    JDEC decoder;
    bool ok = pool != NULL && gray != NULL
              && jd_prepare(&decoder, feed, pool, POOL_BYTES, &d) == JDR_OK;
    BYTE scale = 0;
    if (ok) {
        while (scale < SCALE_MAX
               && ((decoder.width >> scale) > SIDE_MAX || (decoder.height >> scale) > SIDE_MAX)) {
            scale++;
        }
        d.width = decoder.width >> scale;
        d.height = decoder.height >> scale;
        ok = d.width > 0 && d.height > 0 && d.width <= SIDE_MAX && d.height <= SIDE_MAX;
    }
    if (ok) {
        memset(gray, 0, SIDE_MAX * SIDE_MAX);
        ok = jd_decomp(&decoder, take, scale) == JDR_OK;
    }
    if (ok) {
        aka_sp_cover_bits(gray, (int)d.width, (int)d.height, bits);
    }
    free(pool);
    free(gray);
    return ok;
}

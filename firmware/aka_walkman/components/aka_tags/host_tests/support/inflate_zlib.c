// aka_inflate.h with zlib, in place of the inflater in the device's ROM.
#include <stdlib.h>
#include <zlib.h>

#include "aka_inflate.h"

#define INPUT_BYTES 1024

struct aka_inflate {
    z_stream stream;
    aka_inflate_input_t input;
    void *context;
    uint8_t in[INPUT_BYTES];
};

aka_inflate_t *aka_inflate_new(aka_inflate_input_t input, void *context)
{
    aka_inflate_t *inflate = calloc(1, sizeof(*inflate));
    if (inflate != NULL && inflateInit(&inflate->stream) != Z_OK) {
        free(inflate);
        return NULL;
    }
    if (inflate != NULL) {
        inflate->input = input;
        inflate->context = context;
    }
    return inflate;
}

bool aka_inflate_read(aka_inflate_t *inflater, uint8_t *out, size_t len)
{
    z_stream *stream = &inflater->stream;
    stream->next_out = out;
    stream->avail_out = (uInt)len;
    while (stream->avail_out > 0) {
        if (stream->avail_in == 0) {
            stream->next_in = inflater->in;
            stream->avail_in = (uInt)inflater->input(inflater->context, inflater->in,
                                                     sizeof(inflater->in));
        }
        const int result = inflate(stream, Z_NO_FLUSH);
        if (result == Z_STREAM_END) {
            return stream->avail_out == 0;
        }
        if (result != Z_OK) {
            return false;
        }
    }
    return true;
}

void aka_inflate_free(aka_inflate_t *inflate)
{
    if (inflate != NULL) {
        inflateEnd(&inflate->stream);
        free(inflate);
    }
}

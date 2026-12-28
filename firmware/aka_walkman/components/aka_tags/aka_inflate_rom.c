// aka_inflate.h with the tinfl inflater of the ROM.
#include <string.h>

#include "aka_inflate.h"
#include "esp_heap_caps.h"
#include "miniz.h"

#define INPUT_BYTES 1024

struct aka_inflate {
    tinfl_decompressor state;
    tinfl_status status;
    aka_inflate_input_t input;
    void *context;
    bool input_ended;
    size_t in_at;
    size_t in_len;
    size_t next;   // where the inflater writes, in the window
    size_t out_at; // of the bytes not yet read
    size_t ready;  // how many of them
    uint8_t in[INPUT_BYTES];
    uint8_t window[TINFL_LZ_DICT_SIZE];
};

aka_inflate_t *aka_inflate_new(aka_inflate_input_t input, void *context)
{
    aka_inflate_t *inflate = heap_caps_malloc(sizeof(*inflate), MALLOC_CAP_SPIRAM);
    if (inflate == NULL) {
        return NULL;
    }
    memset(inflate, 0, sizeof(*inflate));
    tinfl_init(&inflate->state);
    inflate->status = TINFL_STATUS_NEEDS_MORE_INPUT;
    inflate->input = input;
    inflate->context = context;
    return inflate;
}

// Fills the window with more output. False once no more can come.
static bool produce(aka_inflate_t *inflate)
{
    if (inflate->status <= TINFL_STATUS_DONE) {
        return false;
    }
    if (inflate->in_at == inflate->in_len && !inflate->input_ended) {
        inflate->in_len = inflate->input(inflate->context, inflate->in, sizeof(inflate->in));
        inflate->in_at = 0;
        inflate->input_ended = inflate->in_len == 0;
    }
    size_t in_bytes = inflate->in_len - inflate->in_at;
    size_t out_bytes = TINFL_LZ_DICT_SIZE - inflate->next;
    const uint32_t flags = TINFL_FLAG_PARSE_ZLIB_HEADER
                           | (inflate->input_ended ? 0 : TINFL_FLAG_HAS_MORE_INPUT);
    inflate->status = tinfl_decompress(&inflate->state, inflate->in + inflate->in_at, &in_bytes,
                                       inflate->window, inflate->window + inflate->next, &out_bytes,
                                       flags);
    inflate->in_at += in_bytes;
    inflate->out_at = inflate->next;
    inflate->ready = out_bytes;
    inflate->next = (inflate->next + out_bytes) % TINFL_LZ_DICT_SIZE;
    const bool stuck = in_bytes == 0 && out_bytes == 0 && inflate->input_ended;
    return inflate->status >= TINFL_STATUS_DONE && !stuck;
}

bool aka_inflate_read(aka_inflate_t *inflate, uint8_t *out, size_t len)
{
    while (len > 0) {
        if (inflate->ready == 0) {
            if (!produce(inflate) && inflate->ready == 0) {
                return false;
            }
            continue;
        }
        const size_t count = len < inflate->ready ? len : inflate->ready;
        memcpy(out, inflate->window + inflate->out_at, count);
        inflate->out_at += count;
        inflate->ready -= count;
        out += count;
        len -= count;
    }
    return true;
}

void aka_inflate_free(aka_inflate_t *inflate)
{
    heap_caps_free(inflate);
}

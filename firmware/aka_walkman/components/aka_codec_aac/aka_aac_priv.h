// Shared inside aka_codec_aac: a container gives packets (aka_packets_t), a
// codec turns one packet into stereo frames, and aka_aac_decoder.c joins them
// behind the aka_codec interface.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "aka_src.h"
#include "esp_err.h"
#include "esp_heap_caps.h"

#define AKA_AAC_TAG "codec"
// Zeroed bytes after every packet: the codecs' bit readers may look this far
// past the end of damaged data before they notice.
#define AKA_PACKET_PADDING 256
// The decoder reads this much of a stream to tell the container, and hands it to
// the packet reader, which a source that cannot seek does not give twice.
#define AKA_HEAD_BYTES 8

// The packets of one audio track, in file order.
typedef struct aka_packets aka_packets_t;

struct aka_packets {
    // The next packet, followed by AKA_PACKET_PADDING zero bytes, valid until
    // the next call. ESP_OK with *len == 0 is the end of the track,
    // ESP_ERR_INVALID_SIZE a stream that stops early, ESP_FAIL damage.
    esp_err_t (*next)(aka_packets_t *packets, uint8_t **data, size_t *len);
    // Makes packet `index` the next one, or the end if there are not that many;
    // *got is the index reached.
    esp_err_t (*seek)(aka_packets_t *packets, uint64_t index, uint64_t *got);
    void (*close)(aka_packets_t *packets);
};

// Buffers go to PSRAM; internal memory only if there is none.
static inline void *aka_aac_alloc(size_t size)
{
    void *memory = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return memory != NULL ? memory : heap_caps_malloc(size, MALLOC_CAP_DEFAULT);
}

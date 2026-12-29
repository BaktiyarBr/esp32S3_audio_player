// Raw AAC in ADTS frames (".aac"). There is no index: a seek counts frame
// headers from the start. Plain C, tested on the host.
#include <string.h>

#include "aka_streams.h"

#define HEADER_BYTES 7
#define CRC_BYTES 2
#define FRAME_BYTES_MAX 8191 // the header's 13-bit length
#define SAMPLE_RATES 13

typedef struct {
    aka_packets_t base;
    aka_src_t *src;
    uint64_t start; // offset of the first frame
    uint64_t index; // of the next frame
    size_t held;    // bytes of it that are already in `packet`
    uint8_t packet[FRAME_BYTES_MAX + AKA_PACKET_PADDING];
} adts_packets_t;

// The length of the frame whose header this is, or 0 if it is none: sync word,
// layer 0, a known sample rate and a length that holds the header.
static size_t frame_bytes(const uint8_t *header)
{
    if (header[0] != 0xff || (header[1] & 0xf6) != 0xf0
        || ((header[2] >> 2) & 0xf) >= SAMPLE_RATES) {
        return 0;
    }
    const size_t length = (size_t)(header[3] & 3) << 11 | (size_t)header[4] << 3 | header[5] >> 5;
    const size_t header_bytes = HEADER_BYTES + ((header[1] & 1) ? 0 : CRC_BYTES);
    return length > header_bytes ? length : 0;
}

bool aka_adts_probe(const uint8_t *head, size_t len)
{
    return len >= HEADER_BYTES && frame_bytes(head) != 0;
}

// Tags that players append to a stream.
static bool is_tag(const uint8_t *bytes, size_t len)
{
    return (len >= 3 && (memcmp(bytes, "TAG", 3) == 0 || memcmp(bytes, "ID3", 3) == 0))
           || (len >= 4 && memcmp(bytes, "APET", 4) == 0);
}

// Reads the next header into the packet and gives the frame's length, 0 at the
// end of the stream, and in *have the bytes of the frame that are there.
static esp_err_t read_header(adts_packets_t *adts, size_t *length, size_t *have)
{
    *length = 0;
    size_t got = adts->held;
    adts->held = 0;
    if (got == 0) {
        esp_err_t err = aka_src_read_full(adts->src, adts->packet, HEADER_BYTES, &got);
        if (err != ESP_OK) {
            return err;
        }
    }
    *have = got;
    if (got == 0 || is_tag(adts->packet, got)) {
        return ESP_OK;
    }
    if (got < HEADER_BYTES) {
        return adts->packet[0] == 0xff ? ESP_ERR_INVALID_SIZE : ESP_FAIL;
    }
    *length = frame_bytes(adts->packet);
    return *length != 0 ? ESP_OK : ESP_FAIL;
}

static esp_err_t adts_next(aka_packets_t *packets, uint8_t **data, size_t *len)
{
    adts_packets_t *adts = (adts_packets_t *)packets;
    *len = 0;
    *data = adts->packet;
    size_t length = 0;
    size_t have = 0;
    esp_err_t err = read_header(adts, &length, &have);
    if (err != ESP_OK || length == 0) {
        return err;
    }
    size_t got = 0;
    const size_t rest = length - have; // a frame is longer than what is held
    err = aka_src_read_full(adts->src, adts->packet + have, rest, &got);
    if (err != ESP_OK || got < rest) {
        return err != ESP_OK ? err : ESP_ERR_INVALID_SIZE;
    }
    memset(adts->packet + length, 0, AKA_PACKET_PADDING);
    adts->index++;
    *len = length;
    return ESP_OK;
}

static esp_err_t adts_seek(aka_packets_t *packets, uint64_t index, uint64_t *got)
{
    adts_packets_t *adts = (adts_packets_t *)packets;
    if (!adts->src->seekable) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (index < adts->index) {
        esp_err_t err = adts->src->seek(adts->src, adts->start);
        if (err != ESP_OK) {
            return err;
        }
        adts->index = 0;
        adts->held = 0;
    }
    while (adts->index < index) {
        const uint64_t at = adts->src->tell(adts->src) - adts->held;
        const int64_t size = adts->src->size(adts->src);
        size_t length = 0;
        size_t have = 0;
        esp_err_t err = read_header(adts, &length, &have);
        // A frame that is cut off is not counted; reading it reports it.
        const bool cut = length != 0 && size != AKA_SRC_SIZE_UNKNOWN
                         && at + length > (uint64_t)size;
        if (err != ESP_OK && err != ESP_ERR_INVALID_SIZE) {
            return err;
        }
        if (err != ESP_OK || length == 0 || cut) {
            *got = adts->index;
            return adts->src->seek(adts->src, at);
        }
        err = aka_src_seek_to(adts->src, at + length);
        if (err != ESP_OK) {
            return err;
        }
        adts->index++;
    }
    *got = adts->index;
    return ESP_OK;
}

static void adts_close(aka_packets_t *packets)
{
    heap_caps_free(packets);
}

esp_err_t aka_adts_packets_open(aka_src_t *src, const uint8_t *head, aka_packets_t **out)
{
    *out = NULL;
    adts_packets_t *adts = aka_aac_alloc(sizeof(*adts));
    if (adts == NULL) {
        return ESP_ERR_NO_MEM;
    }
    adts->base = (aka_packets_t){.next = adts_next, .seek = adts_seek, .close = adts_close};
    adts->src = src;
    adts->start = src->tell(src) - AKA_HEAD_BYTES;
    adts->index = 0;
    adts->held = AKA_HEAD_BYTES;
    memcpy(adts->packet, head, AKA_HEAD_BYTES);
    *out = &adts->base;
    return ESP_OK;
}

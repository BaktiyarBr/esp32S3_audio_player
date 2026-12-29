// The parts of an ASF file that a WMA decoder needs: the header objects, and
// the payloads of the fixed size data packets. Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_src.h"
#include "esp_err.h"

#define AKA_ASF_GUID_BYTES 16
#define AKA_ASF_EXTRA_MAX 46
#define AKA_ASF_PACKET_MAX (64 * 1024)

// The first object of every ASF file.
extern const uint8_t aka_asf_header_guid[AKA_ASF_GUID_BYTES];

typedef struct {
    // The WAVEFORMATEX of the audio stream.
    uint16_t codec_id;
    uint16_t channels;
    uint32_t rate;
    uint32_t byte_rate;
    uint16_t block_align;
    uint16_t bits;
    uint16_t extra_len; // at most AKA_ASF_EXTRA_MAX
    uint8_t extra[AKA_ASF_EXTRA_MAX];
    uint8_t stream;       // its stream number
    uint32_t packet_size; // of every data packet
    uint64_t packets;     // 0 if unknown
    uint64_t data_offset; // of the first packet
    uint64_t duration_ms; // 0 if unknown
    uint64_t preroll_ms;  // added to every presentation time
} aka_asf_t;

// Reads from the start of the file up to the first data packet.
// ESP_ERR_INVALID_SIZE if the file ends first, ESP_ERR_NOT_SUPPORTED if it is
// not ASF, is encrypted or has no audio stream.
esp_err_t aka_asf_read_header(aka_src_t *src, aka_asf_t *asf);

// One piece of a media object (for WMA, of a superframe).
typedef struct {
    const uint8_t *data; // points into the packet
    size_t len;
    uint8_t stream;
    uint32_t object;      // number of the media object
    uint32_t offset;      // of this piece in it
    uint32_t object_size; // 0 if the packet does not say
    uint32_t time_ms;     // presentation time of the object, with the preroll
} aka_asf_payload_t;

// A walk through the payloads of one packet.
typedef struct {
    const uint8_t *data;
    size_t at;
    size_t end; // where the padding starts
    bool multiple;
    bool compressed; // inside a run of whole objects
    uint8_t length_type;
    uint8_t property;
    unsigned left; // payloads still to read
    size_t sub_end;
    uint32_t sub_time_ms;
    uint32_t sub_delta_ms;
    aka_asf_payload_t sub;
} aka_asf_packet_t;

// Starts the walk. ESP_FAIL if the packet is damaged.
esp_err_t aka_asf_packet_open(aka_asf_packet_t *walk, const uint8_t *data, size_t size);

// The next payload, or *done. ESP_FAIL if the packet is damaged.
esp_err_t aka_asf_packet_next(aka_asf_packet_t *walk, aka_asf_payload_t *payload, bool *done);

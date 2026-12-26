// ASF, as written by Windows Media and ffmpeg. Every length comes from the file
// and is checked before it is used. Plain C, tested on the host.
#include <string.h>

#include "aka_asf.h"

#define OBJECT_HEAD_BYTES 24 // GUID and size
#define HEADER_HEAD_BYTES 30 // the header object before its children
#define DATA_HEAD_BYTES 50   // the data object before its packets
#define FILE_PROPERTIES_BYTES 80
#define STREAM_HEAD_BYTES 54 // stream properties before the type specific data
#define WFX_BYTES 18
#define HEADER_OBJECTS_MAX 256
#define HNS_PER_MS 10000
#define FLAG_BROADCAST 1u
#define STREAM_ENCRYPTED 0x8000u
#define ERROR_CORRECTION_PRESENT 0x80u
#define MULTIPLE_PAYLOADS 0x01u
#define REPLICATED_COMPRESSED 1
#define REPLICATED_MIN 8

const uint8_t aka_asf_header_guid[AKA_ASF_GUID_BYTES] = {
    0x30, 0x26, 0xb2, 0x75, 0x8e, 0x66, 0xcf, 0x11, 0xa6, 0xd9, 0x00, 0xaa, 0x00, 0x62, 0xce, 0x6c};
static const uint8_t data_guid[AKA_ASF_GUID_BYTES] = {
    0x36, 0x26, 0xb2, 0x75, 0x8e, 0x66, 0xcf, 0x11, 0xa6, 0xd9, 0x00, 0xaa, 0x00, 0x62, 0xce, 0x6c};
static const uint8_t file_properties_guid[AKA_ASF_GUID_BYTES] = {
    0xa1, 0xdc, 0xab, 0x8c, 0x47, 0xa9, 0xcf, 0x11, 0x8e, 0xe4, 0x00, 0xc0, 0x0c, 0x20, 0x53, 0x65};
static const uint8_t stream_properties_guid[AKA_ASF_GUID_BYTES] = {
    0x91, 0x07, 0xdc, 0xb7, 0xb7, 0xa9, 0xcf, 0x11, 0x8e, 0xe6, 0x00, 0xc0, 0x0c, 0x20, 0x53, 0x65};
static const uint8_t audio_media_guid[AKA_ASF_GUID_BYTES] = {
    0x40, 0x9e, 0x69, 0xf8, 0x4d, 0x5b, 0xcf, 0x11, 0xa8, 0xfd, 0x00, 0x80, 0x5f, 0x5c, 0x44, 0x2b};
static const uint8_t encryption_guid[AKA_ASF_GUID_BYTES] = {
    0xfb, 0xb3, 0x11, 0x22, 0x23, 0xbd, 0xd2, 0x11, 0xb4, 0xb7, 0x00, 0xa0, 0xc9, 0x55, 0xfc, 0x6e};
static const uint8_t extended_encryption_guid[AKA_ASF_GUID_BYTES] = {
    0x14, 0xe6, 0x8a, 0x29, 0x22, 0x26, 0x17, 0x4c, 0xb9, 0x35, 0xda, 0xe0, 0x7e, 0xe9, 0x28, 0x9c};

static uint16_t le16(const uint8_t *bytes)
{
    return (uint16_t)(bytes[0] | bytes[1] << 8);
}

static uint32_t le32(const uint8_t *bytes)
{
    return (uint32_t)le16(bytes) | (uint32_t)le16(bytes + 2) << 16;
}

static uint64_t le64(const uint8_t *bytes)
{
    return (uint64_t)le32(bytes) | (uint64_t)le32(bytes + 4) << 32;
}

static esp_err_t read_exact(aka_src_t *src, void *buffer, size_t len)
{
    size_t got = 0;
    esp_err_t err = aka_src_read_full(src, buffer, len, &got);
    if (err != ESP_OK) {
        return err;
    }
    return got == len ? ESP_OK : ESP_ERR_INVALID_SIZE;
}

static esp_err_t read_file_properties(aka_src_t *src, uint64_t body, aka_asf_t *asf)
{
    uint8_t bytes[FILE_PROPERTIES_BYTES];
    if (body < sizeof(bytes)) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    esp_err_t err = read_exact(src, bytes, sizeof(bytes));
    if (err != ESP_OK) {
        return err;
    }
    const bool broadcast = (le32(bytes + 64) & FLAG_BROADCAST) != 0;
    const uint32_t min_size = le32(bytes + 68);
    asf->packet_size = le32(bytes + 72);
    // Packets of one size are what makes them findable.
    if (min_size != asf->packet_size) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    asf->preroll_ms = le64(bytes + 56);
    const uint64_t play_ms = le64(bytes + 40) / HNS_PER_MS;
    asf->packets = broadcast ? 0 : le64(bytes + 32);
    asf->duration_ms = broadcast || play_ms < asf->preroll_ms ? 0 : play_ms - asf->preroll_ms;
    return ESP_OK;
}

// Takes the first audio stream; other streams are skipped.
static esp_err_t read_stream_properties(aka_src_t *src, uint64_t body, aka_asf_t *asf)
{
    uint8_t bytes[STREAM_HEAD_BYTES + WFX_BYTES];
    if (body < sizeof(bytes) || asf->rate != 0) {
        return ESP_OK;
    }
    esp_err_t err = read_exact(src, bytes, sizeof(bytes));
    if (err != ESP_OK) {
        return err;
    }
    if (memcmp(bytes, audio_media_guid, AKA_ASF_GUID_BYTES) != 0) {
        return ESP_OK;
    }
    const uint16_t flags = le16(bytes + 48);
    if ((flags & STREAM_ENCRYPTED) != 0) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    const uint8_t *wfx = bytes + STREAM_HEAD_BYTES;
    asf->stream = (uint8_t)(flags & 0x7f);
    asf->codec_id = le16(wfx);
    asf->channels = le16(wfx + 2);
    asf->rate = le32(wfx + 4);
    asf->byte_rate = le32(wfx + 8);
    asf->block_align = le16(wfx + 12);
    asf->bits = le16(wfx + 14);
    const uint16_t extra = le16(wfx + 16);
    asf->extra_len = extra < AKA_ASF_EXTRA_MAX ? extra : AKA_ASF_EXTRA_MAX;
    if (sizeof(bytes) + asf->extra_len > body) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    return read_exact(src, asf->extra, asf->extra_len);
}

static esp_err_t read_object(aka_src_t *src, const uint8_t *guid, uint64_t body, aka_asf_t *asf)
{
    if (memcmp(guid, encryption_guid, AKA_ASF_GUID_BYTES) == 0
        || memcmp(guid, extended_encryption_guid, AKA_ASF_GUID_BYTES) == 0) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (memcmp(guid, file_properties_guid, AKA_ASF_GUID_BYTES) == 0) {
        return read_file_properties(src, body, asf);
    }
    if (memcmp(guid, stream_properties_guid, AKA_ASF_GUID_BYTES) == 0) {
        return read_stream_properties(src, body, asf);
    }
    return ESP_OK;
}

// The children of the header object, which ends at `end`.
static esp_err_t read_children(aka_src_t *src, uint64_t end, uint32_t count, aka_asf_t *asf)
{
    for (uint32_t i = 0; i < count && i < HEADER_OBJECTS_MAX; i++) {
        uint8_t head[OBJECT_HEAD_BYTES];
        const uint64_t at = src->tell(src);
        if (end - at < sizeof(head)) {
            break;
        }
        esp_err_t err = read_exact(src, head, sizeof(head));
        if (err != ESP_OK) {
            return err;
        }
        const uint64_t size = le64(head + AKA_ASF_GUID_BYTES);
        if (size < sizeof(head) || size > end - at) {
            return ESP_ERR_NOT_SUPPORTED;
        }
        err = read_object(src, head, size - sizeof(head), asf);
        if (err == ESP_OK) {
            err = aka_src_seek_to(src, at + size);
        }
        if (err != ESP_OK) {
            return err;
        }
    }
    return aka_src_seek_to(src, end);
}

esp_err_t aka_asf_read_header(aka_src_t *src, aka_asf_t *asf)
{
    memset(asf, 0, sizeof(*asf));
    uint8_t head[DATA_HEAD_BYTES];
    const uint64_t start = src->tell(src);
    esp_err_t err = read_exact(src, head, HEADER_HEAD_BYTES);
    if (err != ESP_OK) {
        return err;
    }
    const uint64_t size = le64(head + AKA_ASF_GUID_BYTES);
    if (memcmp(head, aka_asf_header_guid, AKA_ASF_GUID_BYTES) != 0 || size < HEADER_HEAD_BYTES
        || size > UINT32_MAX) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    err = read_children(src, start + size, le32(head + OBJECT_HEAD_BYTES), asf);
    if (err == ESP_OK) {
        err = read_exact(src, head, sizeof(head));
    }
    if (err != ESP_OK) {
        return err;
    }
    if (memcmp(head, data_guid, AKA_ASF_GUID_BYTES) != 0 || asf->rate == 0
        || asf->packet_size == 0 || asf->packet_size > AKA_ASF_PACKET_MAX) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    asf->data_offset = src->tell(src);
    return ESP_OK;
}

// A field whose width is in 2 bits: none, a byte, two or four.
static bool take(aka_asf_packet_t *walk, unsigned type, uint32_t *value)
{
    const size_t width = type == 3 ? 4 : type;
    *value = 0;
    if (walk->end - walk->at < width) {
        return false;
    }
    for (size_t i = 0; i < width; i++) {
        *value |= (uint32_t)walk->data[walk->at + i] << (8 * i);
    }
    walk->at += width;
    return true;
}

static esp_err_t skip_error_correction(aka_asf_packet_t *walk)
{
    if (walk->end == 0 || (walk->data[0] & ERROR_CORRECTION_PRESENT) == 0) {
        return ESP_OK;
    }
    // Only the plain form is defined: a length in the low bits, nothing else.
    const size_t len = walk->data[0] & 0x0f;
    if ((walk->data[0] & 0x70) != 0 || walk->end < 1 + len) {
        return ESP_FAIL;
    }
    walk->at = 1 + len;
    return ESP_OK;
}

// The payload parsing information, up to the first payload.
static esp_err_t read_packet_head(aka_asf_packet_t *walk, size_t size)
{
    uint32_t flags = 0, property = 0, length = 0, sequence = 0, padding = 0, unused = 0;
    if (!take(walk, 1, &flags) || !take(walk, 1, &property)
        || !take(walk, (flags >> 5) & 3, &length) || !take(walk, (flags >> 1) & 3, &sequence)
        || !take(walk, (flags >> 3) & 3, &padding) || !take(walk, 3, &unused) // send time
        || !take(walk, 2, &unused)) {                                         // duration
        return ESP_FAIL;
    }
    if (((flags >> 5) & 3) != 0) {
        if (length > size) {
            return ESP_FAIL;
        }
        padding += (uint32_t)(size - length);
    }
    if (padding > size - walk->at) {
        return ESP_FAIL;
    }
    walk->end = size - padding;
    walk->property = (uint8_t)property;
    walk->multiple = (flags & MULTIPLE_PAYLOADS) != 0;
    walk->left = 1;
    if (walk->multiple) {
        uint32_t payloads = 0;
        if (!take(walk, 1, &payloads)) {
            return ESP_FAIL;
        }
        walk->left = payloads & 0x3f;
        walk->length_type = (uint8_t)(payloads >> 6);
    }
    return ESP_OK;
}

esp_err_t aka_asf_packet_open(aka_asf_packet_t *walk, const uint8_t *data, size_t size)
{
    *walk = (aka_asf_packet_t){.data = data, .end = size};
    esp_err_t err = skip_error_correction(walk);
    if (err == ESP_OK) {
        err = read_packet_head(walk, size);
    }
    if (err != ESP_OK) {
        walk->left = 0;
    }
    return err;
}

// The next of the whole objects packed into a compressed payload.
static esp_err_t next_compressed(aka_asf_packet_t *walk, aka_asf_payload_t *payload)
{
    const size_t len = walk->data[walk->at];
    walk->at++;
    if (len > walk->sub_end - walk->at) {
        return ESP_FAIL;
    }
    *payload = walk->sub;
    payload->data = walk->data + walk->at;
    payload->len = len;
    payload->object_size = (uint32_t)len;
    payload->time_ms = walk->sub_time_ms;
    walk->at += len;
    walk->sub.object++;
    walk->sub_time_ms += walk->sub_delta_ms;
    walk->compressed = walk->at < walk->sub_end;
    return ESP_OK;
}

// The data length of a payload, and the end of it.
static esp_err_t payload_length(aka_asf_packet_t *walk, uint32_t *len)
{
    if (!walk->multiple) {
        *len = (uint32_t)(walk->end - walk->at);
        return ESP_OK;
    }
    if (!take(walk, walk->length_type, len) || *len > walk->end - walk->at) {
        return ESP_FAIL;
    }
    return ESP_OK;
}

static esp_err_t next_payload(aka_asf_packet_t *walk, aka_asf_payload_t *payload)
{
    const uint8_t property = walk->property;
    uint32_t stream = 0, object = 0, offset = 0, replicated = 0;
    if (!take(walk, 1, &stream) || !take(walk, (property >> 4) & 3, &object)
        || !take(walk, (property >> 2) & 3, &offset) || !take(walk, property & 3, &replicated)
        || replicated > walk->end - walk->at) {
        return ESP_FAIL;
    }
    walk->left--;
    *payload = (aka_asf_payload_t){.stream = (uint8_t)(stream & 0x7f), .object = object,
                                   .offset = offset};
    uint32_t delta = 0;
    if (replicated == REPLICATED_COMPRESSED) {
        take(walk, 1, &delta);
    } else {
        if (replicated >= REPLICATED_MIN) {
            payload->object_size = le32(walk->data + walk->at);
            payload->time_ms = le32(walk->data + walk->at + 4);
        }
        walk->at += replicated;
    }
    uint32_t len = 0;
    if (payload_length(walk, &len) != ESP_OK) {
        return ESP_FAIL;
    }
    if (replicated != REPLICATED_COMPRESSED) {
        payload->data = walk->data + walk->at;
        payload->len = len;
        walk->at += len;
        return ESP_OK;
    }
    // The offset field holds the presentation time of the first object.
    walk->sub = *payload;
    walk->sub.offset = 0;
    walk->sub_time_ms = offset;
    walk->sub_delta_ms = delta;
    walk->sub_end = walk->at + len;
    walk->compressed = len > 0;
    payload->len = 0;
    return walk->compressed ? next_compressed(walk, payload) : ESP_OK;
}

esp_err_t aka_asf_packet_next(aka_asf_packet_t *walk, aka_asf_payload_t *payload, bool *done)
{
    *done = !walk->compressed && walk->left == 0;
    if (*done) {
        return ESP_OK;
    }
    esp_err_t err = walk->compressed ? next_compressed(walk, payload) : next_payload(walk, payload);
    if (err != ESP_OK) {
        walk->left = 0;
        walk->compressed = false;
    }
    return err;
}

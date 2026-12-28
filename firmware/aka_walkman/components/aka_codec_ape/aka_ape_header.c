// Both layouts of a Monkey's Audio header: from version 3.98 a descriptor with
// the lengths of the parts, before it one fixed header. Every field is checked,
// because the decoder sizes its buffers from them. Plain C, tested on the host.
#include <string.h>

#include "aka_ape_header.h"
#include "demac/parser.h"

#define MAGIC_BYTES 4
#define VERSION_BYTES 6 // magic and version
#define DESCRIPTOR_BYTES 52
#define HEADER_BYTES 24     // of the new layout
#define OLD_HEADER_BYTES 32 // magic included
#define FIRST_DESCRIPTOR_VERSION 3980
#define LEVEL_STEP 1000
#define LEVEL_MAX 5000
#define SAMPLE_RATE_MAX 384000

#define FORMAT_8_BIT 1
#define FORMAT_HAS_PEAK_LEVEL 4
#define FORMAT_24_BIT 8
#define FORMAT_HAS_SEEK_ELEMENTS 16
#define FORMAT_NO_WAV_HEADER 32 // recreated on decompression, not stored

static uint16_t le16(const uint8_t *bytes)
{
    return (uint16_t)(bytes[0] | bytes[1] << 8);
}

static uint32_t le32(const uint8_t *bytes)
{
    return (uint32_t)le16(bytes) | (uint32_t)le16(bytes + 2) << 16;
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

static esp_err_t read_new_header(aka_src_t *src, aka_ape_header_t *out, uint64_t *table_bytes)
{
    uint8_t descriptor[DESCRIPTOR_BYTES - VERSION_BYTES];
    esp_err_t err = read_exact(src, descriptor, sizeof(descriptor));
    if (err != ESP_OK) {
        return err;
    }
    const uint32_t descriptor_len = le32(descriptor + 2);
    const uint32_t header_len = le32(descriptor + 6);
    *table_bytes = le32(descriptor + 10);
    const uint32_t wav_header_len = le32(descriptor + 14);
    if (descriptor_len < DESCRIPTOR_BYTES || header_len < HEADER_BYTES) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    uint8_t header[HEADER_BYTES];
    err = aka_src_seek_to(src, descriptor_len);
    if (err == ESP_OK) {
        err = read_exact(src, header, sizeof(header));
    }
    if (err != ESP_OK) {
        return err;
    }
    out->compression = le16(header);
    out->blocks_per_frame = le32(header + 4);
    out->final_frame_blocks = le32(header + 8);
    out->frames = le32(header + 12);
    out->bits = le16(header + 16);
    out->channels = le16(header + 18);
    out->sample_rate = le32(header + 20);
    out->seek_table_offset = (uint64_t)descriptor_len + header_len;
    out->first_frame_offset = out->seek_table_offset + *table_bytes + wav_header_len;
    return ESP_OK;
}

// The rest of an old header: the optional fields, and where the parts are.
static esp_err_t place_old_parts(aka_src_t *src, uint16_t flags, uint32_t wav_header_len,
                                 aka_ape_header_t *out, uint64_t *table_bytes)
{
    uint64_t at = OLD_HEADER_BYTES;
    if ((flags & FORMAT_HAS_PEAK_LEVEL) != 0) {
        at += sizeof(uint32_t);
    }
    *table_bytes = (uint64_t)out->frames * sizeof(uint32_t);
    if ((flags & FORMAT_HAS_SEEK_ELEMENTS) != 0) {
        uint8_t elements[sizeof(uint32_t)];
        esp_err_t err = aka_src_seek_to(src, at);
        if (err == ESP_OK) {
            err = read_exact(src, elements, sizeof(elements));
        }
        if (err != ESP_OK) {
            return err;
        }
        *table_bytes = (uint64_t)le32(elements) * sizeof(uint32_t);
        at += sizeof(elements);
    }
    if ((flags & FORMAT_NO_WAV_HEADER) == 0) {
        at += wav_header_len;
    }
    out->seek_table_offset = at;
    out->first_frame_offset = at + *table_bytes;
    return ESP_OK;
}

static esp_err_t read_old_header(aka_src_t *src, aka_ape_header_t *out, uint64_t *table_bytes)
{
    uint8_t header[OLD_HEADER_BYTES - VERSION_BYTES];
    esp_err_t err = read_exact(src, header, sizeof(header));
    if (err != ESP_OK) {
        return err;
    }
    out->compression = le16(header);
    const uint16_t flags = le16(header + 2);
    out->channels = le16(header + 4);
    out->sample_rate = le32(header + 6);
    const uint32_t wav_header_len = le32(header + 10);
    out->frames = le32(header + 18);
    out->final_frame_blocks = le32(header + 22);
    out->bits = (flags & FORMAT_8_BIT) != 0 ? 8 : (flags & FORMAT_24_BIT) != 0 ? 24 : 16;
    out->blocks_per_frame = 73728 * 4; // from version 3.95
    return place_old_parts(src, flags, wav_header_len, out, table_bytes);
}

static esp_err_t check_header(const aka_ape_header_t *header, uint64_t table_bytes, int64_t size)
{
    const bool level = header->compression >= LEVEL_STEP && header->compression <= LEVEL_MAX
                       && header->compression % LEVEL_STEP == 0;
    const bool sound = (header->bits == 8 || header->bits == 16 || header->bits == 24)
                       && header->channels >= 1 && header->channels <= 2 && header->sample_rate > 0
                       && header->sample_rate <= SAMPLE_RATE_MAX;
    const bool framed = header->frames > 0 && header->frames <= AKA_APE_FRAMES_MAX
                        && header->blocks_per_frame > 0
                        && header->blocks_per_frame <= AKA_APE_BLOCKS_PER_FRAME_MAX
                        && header->final_frame_blocks > 0
                        && header->final_frame_blocks <= header->blocks_per_frame
                        && table_bytes >= (uint64_t)header->frames * sizeof(uint32_t);
    if (!level || !sound || !framed) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    const bool cut = size >= 0 && header->first_frame_offset > (uint64_t)size;
    return cut ? ESP_ERR_INVALID_SIZE : ESP_OK;
}

esp_err_t aka_ape_read_header(aka_src_t *src, aka_ape_header_t *header)
{
    memset(header, 0, sizeof(*header));
    uint8_t start[VERSION_BYTES];
    esp_err_t err = read_exact(src, start, sizeof(start));
    if (err != ESP_OK) {
        return err;
    }
    header->version = le16(start + MAGIC_BYTES);
    if (memcmp(start, "MAC ", MAGIC_BYTES) != 0 || header->version < APE_MIN_VERSION
        || header->version > APE_MAX_VERSION) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    uint64_t table_bytes = 0;
    err = header->version >= FIRST_DESCRIPTOR_VERSION ? read_new_header(src, header, &table_bytes)
                                                      : read_old_header(src, header, &table_bytes);
    if (err != ESP_OK) {
        return err;
    }
    return check_header(header, table_bytes, src->size(src));
}

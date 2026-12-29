// DSF (Sony, little-endian) and DSDIFF/DFF (Philips, big-endian) headers. Plain
// C, tested on the host.
#include <string.h>

#include "aka_dsd.h"

#define ID_BYTES 4
#define DSF_DSD_CHUNK_BYTES 28
#define DSF_FMT_CHUNK_BYTES 52
#define DSF_CHUNK_HEADER_BYTES 12 // id, 64-bit size that counts the header
#define DSF_FORMAT_VERSION 1
#define DSF_FORMAT_RAW 0
#define DSF_LSB_FIRST 1
#define DSF_BLOCK_BYTES 4096
#define DFF_FORM_BYTES 16 // "FRM8", size, "DSD "
#define DFF_CHUNK_HEADER_BYTES 12
// A larger chunk size than this is damage; it keeps offsets from overflowing.
#define CHUNK_BYTES_MAX (UINT64_C(1) << 48)

static const char *const WHY_RATE = "unsupported rate";
static const char *const WHY_DST = "DST unsupported";
static const char *const WHY_CHANNELS = "unsupported channels";

static uint32_t le32(const uint8_t *b)
{
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}

static uint64_t le64(const uint8_t *b)
{
    return (uint64_t)le32(b) | (uint64_t)le32(b + 4) << 32;
}

static uint32_t be32(const uint8_t *b)
{
    return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | (uint32_t)b[3];
}

static uint64_t be64(const uint8_t *b)
{
    return (uint64_t)be32(b) << 32 | (uint64_t)be32(b + 4);
}

static bool is_id(const uint8_t *bytes, const char *id)
{
    return memcmp(bytes, id, ID_BYTES) == 0;
}

static esp_err_t read_exact(aka_src_t *src, uint8_t *buffer, size_t len)
{
    size_t got = 0;
    esp_err_t err = aka_src_read_full(src, buffer, len, &got);
    if (err != ESP_OK) {
        return err;
    }
    return got == len ? ESP_OK : ESP_ERR_INVALID_SIZE;
}

static esp_err_t refuse(const char **why, const char *reason)
{
    *why = reason;
    return ESP_ERR_NOT_SUPPORTED;
}

static esp_err_t check_stream(uint32_t rate, uint32_t channels, const char **why)
{
    if (channels != AKA_DSD_CHANNELS) {
        return refuse(why, WHY_CHANNELS);
    }
    if (rate != AKA_DSD_RATE_64 && rate != AKA_DSD_RATE_128) {
        return refuse(why, WHY_RATE);
    }
    return ESP_OK;
}

// Bytes of sound data that the file really holds, at most `declared`.
static uint64_t present_bytes(aka_src_t *src, uint64_t offset, uint64_t declared)
{
    const int64_t size = src->size(src);
    if (size < 0) {
        return declared;
    }
    const uint64_t there = (uint64_t)size > offset ? (uint64_t)size - offset : 0;
    return there < declared ? there : declared;
}

// ---------------- DSF ----------------

// Bytes per channel in `bytes` of blocks that alternate between the channels:
// the last pair counts as far as the second channel reaches.
static uint64_t dsf_channel_bytes(uint64_t bytes)
{
    const uint64_t pair = (uint64_t)DSF_BLOCK_BYTES * AKA_DSD_CHANNELS;
    const uint64_t rest = bytes % pair;
    return bytes / pair * DSF_BLOCK_BYTES + (rest > DSF_BLOCK_BYTES ? rest - DSF_BLOCK_BYTES : 0);
}

static esp_err_t dsf_data(aka_src_t *src, uint64_t samples, aka_dsd_info_t *info)
{
    uint8_t header[DSF_CHUNK_HEADER_BYTES];
    esp_err_t err = read_exact(src, header, sizeof(header));
    if (err != ESP_OK) {
        return err;
    }
    const uint64_t size = le64(header + ID_BYTES);
    if (!is_id(header, "data") || size < DSF_CHUNK_HEADER_BYTES || size > CHUNK_BYTES_MAX) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    info->data_offset = src->tell(src);
    const uint64_t declared = size - DSF_CHUNK_HEADER_BYTES;
    const uint64_t there = dsf_channel_bytes(present_bytes(src, info->data_offset, declared));
    const bool complete = samples / 8 + (samples % 8 != 0) <= there;
    info->sample_frames = complete ? samples : there * 8;
    info->truncated = !complete;
    return ESP_OK;
}

static esp_err_t dsf_format(const uint8_t *fmt, aka_dsd_info_t *info, const char **why)
{
    const uint32_t version = le32(fmt + 12);
    const uint32_t format_id = le32(fmt + 16);
    const uint32_t channels = le32(fmt + 24);
    const uint32_t rate = le32(fmt + 28);
    const uint32_t bits = le32(fmt + 32);
    const uint32_t block = le32(fmt + 44);
    if (version != DSF_FORMAT_VERSION || format_id != DSF_FORMAT_RAW) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    esp_err_t err = check_stream(rate, channels, why);
    if (err != ESP_OK) {
        return err;
    }
    if (bits != DSF_LSB_FIRST || block != DSF_BLOCK_BYTES) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    info->dsd_rate = rate;
    info->channels = (uint8_t)channels;
    return ESP_OK;
}

// The source is just after the magic of a file that begins at `start`.
static esp_err_t parse_dsf(aka_src_t *src, uint64_t start, aka_dsd_info_t *info, const char **why)
{
    uint8_t head[DSF_DSD_CHUNK_BYTES + DSF_FMT_CHUNK_BYTES];
    esp_err_t err = read_exact(src, head + ID_BYTES, sizeof(head) - ID_BYTES);
    if (err != ESP_OK) {
        return err;
    }
    const uint8_t *fmt = head + DSF_DSD_CHUNK_BYTES;
    const uint64_t fmt_bytes = le64(fmt + ID_BYTES);
    if (le64(head + ID_BYTES) != DSF_DSD_CHUNK_BYTES || !is_id(fmt, "fmt ")
        || fmt_bytes < DSF_FMT_CHUNK_BYTES || fmt_bytes > CHUNK_BYTES_MAX) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    info->format = AKA_DSD_DSF;
    err = dsf_format(fmt, info, why);
    if (err == ESP_OK) {
        err = aka_src_seek_to(src, start + DSF_DSD_CHUNK_BYTES + fmt_bytes);
    }
    return err == ESP_OK ? dsf_data(src, le64(fmt + 36), info) : err;
}

// ---------------- DFF ----------------

typedef struct {
    uint32_t rate;
    uint32_t channels;
    bool has_compression;
    bool dst;
} dff_prop_t;

typedef struct {
    uint8_t id[ID_BYTES];
    uint64_t size;
    uint64_t next; // offset of the chunk that follows
} dff_chunk_t;

static esp_err_t dff_chunk(aka_src_t *src, dff_chunk_t *chunk)
{
    uint8_t header[DFF_CHUNK_HEADER_BYTES];
    esp_err_t err = read_exact(src, header, sizeof(header));
    if (err != ESP_OK) {
        return err;
    }
    memcpy(chunk->id, header, ID_BYTES);
    chunk->size = be64(header + ID_BYTES);
    if (chunk->size > CHUNK_BYTES_MAX) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    // A chunk of odd size is followed by a pad byte.
    chunk->next = src->tell(src) + chunk->size + (chunk->size & 1);
    return ESP_OK;
}

// One chunk inside PROP; those this file does not need are passed over.
static esp_err_t dff_property(aka_src_t *src, const dff_chunk_t *chunk, dff_prop_t *prop)
{
    uint8_t value[ID_BYTES] = {0};
    const bool rate = is_id(chunk->id, "FS  ");
    const bool channels = is_id(chunk->id, "CHNL");
    const bool compression = is_id(chunk->id, "CMPR");
    if (!rate && !channels && !compression) {
        return ESP_OK;
    }
    const size_t want = channels ? 2 : ID_BYTES;
    if (chunk->size < want) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    esp_err_t err = read_exact(src, value, want);
    if (err != ESP_OK) {
        return err;
    }
    if (rate) {
        prop->rate = be32(value);
    } else if (channels) {
        prop->channels = (uint32_t)value[0] << 8 | value[1];
    } else if (is_id(value, "DSD ") || is_id(value, "DST ")) {
        prop->has_compression = true;
        prop->dst = is_id(value, "DST ");
    } else {
        return ESP_ERR_NOT_SUPPORTED;
    }
    return ESP_OK;
}

// The source is at the body of the PROP chunk, which ends at `end`.
static esp_err_t dff_properties(aka_src_t *src, uint64_t end, aka_dsd_info_t *info,
                                const char **why)
{
    uint8_t form[ID_BYTES];
    esp_err_t err = read_exact(src, form, sizeof(form));
    if (err != ESP_OK || !is_id(form, "SND ")) {
        return err != ESP_OK ? err : ESP_ERR_NOT_SUPPORTED;
    }
    dff_prop_t prop = {0};
    while (err == ESP_OK && src->tell(src) + DFF_CHUNK_HEADER_BYTES <= end) {
        dff_chunk_t chunk;
        err = dff_chunk(src, &chunk);
        if (err == ESP_OK) {
            err = dff_property(src, &chunk, &prop);
        }
        if (err == ESP_OK) {
            err = aka_src_seek_to(src, chunk.next);
        }
    }
    if (err != ESP_OK) {
        return err;
    }
    if (prop.dst) {
        return refuse(why, WHY_DST);
    }
    if (prop.rate == 0 || prop.channels == 0 || !prop.has_compression) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    err = check_stream(prop.rate, prop.channels, why);
    if (err == ESP_OK) {
        info->dsd_rate = prop.rate;
        info->channels = (uint8_t)prop.channels;
    }
    return err;
}

static esp_err_t dff_data(aka_src_t *src, uint64_t declared, aka_dsd_info_t *info)
{
    if (info->channels == 0) {
        return ESP_ERR_NOT_SUPPORTED; // sound data before its description
    }
    info->data_offset = src->tell(src);
    const uint64_t there = present_bytes(src, info->data_offset, declared);
    info->sample_frames = there / info->channels * 8;
    info->truncated = there < declared;
    return ESP_OK;
}

// The source is just after the magic.
static esp_err_t parse_dff(aka_src_t *src, aka_dsd_info_t *info, const char **why)
{
    uint8_t form[DFF_FORM_BYTES];
    esp_err_t err = read_exact(src, form + ID_BYTES, sizeof(form) - ID_BYTES);
    if (err != ESP_OK) {
        return err;
    }
    if (!is_id(form + DFF_CHUNK_HEADER_BYTES, "DSD ")) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    info->format = AKA_DSD_DFF;
    for (;;) {
        dff_chunk_t chunk;
        err = dff_chunk(src, &chunk);
        if (err != ESP_OK) {
            return err;
        }
        if (is_id(chunk.id, "DSD ")) {
            return dff_data(src, chunk.size, info);
        }
        if (is_id(chunk.id, "DST ")) {
            return refuse(why, WHY_DST);
        }
        if (is_id(chunk.id, "PROP")) {
            err = dff_properties(src, src->tell(src) + chunk.size, info, why);
        }
        if (err == ESP_OK) {
            err = aka_src_seek_to(src, chunk.next);
        }
        if (err != ESP_OK) {
            return err;
        }
    }
}

esp_err_t aka_dsd_parse(aka_src_t *src, aka_dsd_info_t *info, const char **why)
{
    *info = (aka_dsd_info_t){0};
    *why = NULL;
    const uint64_t start = src->tell(src);
    uint8_t magic[ID_BYTES];
    esp_err_t err = read_exact(src, magic, sizeof(magic));
    if (err != ESP_OK) {
        return err;
    }
    if (is_id(magic, "DSD ")) {
        return parse_dsf(src, start, info, why);
    }
    return is_id(magic, "FRM8") ? parse_dff(src, info, why) : ESP_ERR_NOT_SUPPORTED;
}

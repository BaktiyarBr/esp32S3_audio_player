// AIFF and AIFC: PCM 8/16/24/32-bit, big-endian, or little-endian as "sowt".
// Plain C, tested on the host.
#include <string.h>

#include "aka_pcm.h"

#define COMM_BYTES 18
#define COMM_AIFC_BYTES 22
#define SSND_HEADER_BYTES 8
#define EXTENDED_BIAS 16383

// The sample rate is an 80-bit float. 0 for anything that is not a usable rate.
static uint32_t extended_to_rate(const uint8_t *bytes)
{
    const int exponent = (aka_pcm_be16(bytes) & 0x7fff) - EXTENDED_BIAS;
    const uint64_t mantissa = (uint64_t)aka_pcm_be32(bytes + 2) << 32 | aka_pcm_be32(bytes + 6);
    if ((bytes[0] & 0x80) != 0 || exponent < 0 || exponent > 31) {
        return 0;
    }
    return (uint32_t)(mantissa >> (63 - exponent));
}

static esp_err_t sample_format(uint16_t bits, bool little_endian, aka_pcm_format_t *format)
{
    switch (bits) {
    case 8: *format = AKA_PCM_S8; return ESP_OK;
    case 16: *format = little_endian ? AKA_PCM_S16LE : AKA_PCM_S16BE; return ESP_OK;
    case 24: *format = little_endian ? AKA_PCM_S24LE : AKA_PCM_S24BE; return ESP_OK;
    case 32: *format = little_endian ? AKA_PCM_S32LE : AKA_PCM_S32BE; return ESP_OK;
    default: return ESP_ERR_NOT_SUPPORTED;
    }
}

static esp_err_t read_comm(aka_src_t *src, uint32_t size, size_t want, aka_pcm_t *pcm)
{
    uint8_t bytes[COMM_AIFC_BYTES] = {0};
    if (size < want) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    size_t got = 0;
    esp_err_t err = aka_src_read_full(src, bytes, want, &got);
    if (err != ESP_OK || got < want) {
        return err != ESP_OK ? err : ESP_ERR_INVALID_SIZE;
    }
    bool little_endian = false;
    if (want == COMM_AIFC_BYTES) {
        little_endian = memcmp(bytes + COMM_BYTES, "sowt", 4) == 0;
        if (!little_endian && memcmp(bytes + COMM_BYTES, "NONE", 4) != 0) {
            return ESP_ERR_NOT_SUPPORTED;
        }
    }
    const uint16_t channels = aka_pcm_be16(bytes);
    const uint16_t bits = aka_pcm_be16(bytes + 6);
    pcm->sample_rate = extended_to_rate(bytes + 8);
    if (channels == 0 || channels > AKA_PCM_FILE_CHANNELS_MAX || pcm->sample_rate == 0) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    pcm->file_channels = channels;
    pcm->bit_depth = (uint8_t)bits;
    pcm->frames_declared = aka_pcm_be32(bytes + 2);
    return sample_format(bits, little_endian, &pcm->format);
}

static esp_err_t parse_comm(aka_src_t *src, uint32_t size, aka_pcm_t *pcm)
{
    return read_comm(src, size, COMM_BYTES, pcm);
}

static esp_err_t parse_comm_aifc(aka_src_t *src, uint32_t size, aka_pcm_t *pcm)
{
    return read_comm(src, size, COMM_AIFC_BYTES, pcm);
}

static esp_err_t parse_ssnd(aka_src_t *src, uint32_t size, aka_pcm_t *pcm)
{
    uint8_t bytes[SSND_HEADER_BYTES];
    size_t got = 0;
    esp_err_t err = aka_src_read_full(src, bytes, sizeof(bytes), &got);
    if (err != ESP_OK || got < sizeof(bytes)) {
        return err != ESP_OK ? err : ESP_ERR_INVALID_SIZE;
    }
    const uint32_t offset = aka_pcm_be32(bytes); // of the first sample, after these 8 bytes
    if ((uint64_t)offset + SSND_HEADER_BYTES > size) {
        return ESP_FAIL;
    }
    pcm->data_offset = src->tell(src) + offset;
    pcm->data_bytes = size - SSND_HEADER_BYTES - offset;
    return ESP_OK;
}

static bool aiff_probe(const uint8_t *head, size_t len)
{
    return aka_pcm_probe(head, len, "FORM", "AIFF") || aka_pcm_probe(head, len, "FORM", "AIFC");
}

static esp_err_t aiff_open(aka_src_t *src, void **state)
{
    static const aka_pcm_container_t aiff = {
        .big_endian = true,
        .must_be_complete = true,
        .format_id = "COMM",
        .data_id = "SSND",
        .parse_format = parse_comm,
        .parse_data = parse_ssnd,
    };
    static const aka_pcm_container_t aifc = {
        .big_endian = true,
        .must_be_complete = true,
        .format_id = "COMM",
        .data_id = "SSND",
        .parse_format = parse_comm_aifc,
        .parse_data = parse_ssnd,
    };
    uint8_t header[AKA_PCM_HEADER_BYTES];
    esp_err_t err = aka_pcm_read_header(src, header);
    if (err != ESP_OK) {
        return err;
    }
    if (memcmp(header, "FORM", 4) != 0) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (memcmp(header + 8, "AIFF", 4) == 0) {
        return aka_pcm_open_chunks(src, &aiff, state);
    }
    if (memcmp(header + 8, "AIFC", 4) == 0) {
        return aka_pcm_open_chunks(src, &aifc, state);
    }
    return ESP_ERR_NOT_SUPPORTED;
}

static const struct aka_decoder_ops aiff_ops = {.open = aiff_open,
                                                .info = aka_pcm_info,
                                                .read = aka_pcm_read,
                                                .seek = aka_pcm_seek,
                                                .close = aka_pcm_close};

AKA_DECODER(aiff, "aiff aif aifc", "audio/aiff audio/x-aiff", aiff_probe, &aiff_ops);

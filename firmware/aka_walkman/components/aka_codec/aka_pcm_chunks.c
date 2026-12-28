// The header part: walking the chunks of a RIFF or IFF file. Plain C, tested on
// the host.
#include <stdlib.h>
#include <string.h>

#include "aka_codec_priv.h"
#include "aka_pcm.h"
#include "esp_log.h"

#define CHUNK_HEADER_BYTES 8
#define ID_BYTES 4
#define FORM_OFFSET 8

// Reads exactly len bytes of a header.
static esp_err_t read_exact(aka_src_t *src, uint8_t *buffer, size_t len)
{
    size_t got = 0;
    esp_err_t err = aka_src_read_full(src, buffer, len, &got);
    if (err != ESP_OK) {
        return err;
    }
    return got == len ? ESP_OK : ESP_ERR_INVALID_SIZE;
}

esp_err_t aka_pcm_read_header(aka_src_t *src, uint8_t header[AKA_PCM_HEADER_BYTES])
{
    return read_exact(src, header, AKA_PCM_HEADER_BYTES);
}

// How much of the `id` at `offset` the head holds matches.
static bool matches_at(const uint8_t *head, size_t len, size_t offset, const char *id)
{
    if (len <= offset) {
        return true;
    }
    const size_t left = len - offset;
    return memcmp(head + offset, id, left < ID_BYTES ? left : ID_BYTES) == 0;
}

bool aka_pcm_probe(const uint8_t *head, size_t len, const char *magic, const char *form)
{
    return len > 0 && matches_at(head, len, 0, magic) && matches_at(head, len, FORM_OFFSET, form);
}

typedef struct {
    bool format;
    bool data;
} seen_t;

// One chunk. Leaves the source at the next one, unless both have been seen.
static esp_err_t visit(aka_src_t *src, const aka_pcm_container_t *container, aka_pcm_t *pcm,
                       seen_t *seen)
{
    uint8_t header[CHUNK_HEADER_BYTES];
    esp_err_t err = read_exact(src, header, sizeof(header));
    if (err != ESP_OK) {
        return err;
    }
    const uint32_t size = container->big_endian ? aka_pcm_be32(header + ID_BYTES)
                                                : aka_pcm_le32(header + ID_BYTES);
    const uint64_t body = src->tell(src);
    if (memcmp(header, container->format_id, ID_BYTES) == 0) {
        err = container->parse_format(src, size, pcm);
        seen->format = true;
    } else if (memcmp(header, container->data_id, ID_BYTES) == 0) {
        err = container->parse_data(src, size, pcm);
        seen->data = true;
        // Samples before their format: only a seekable source can come back.
        if (err == ESP_OK && !seen->format && !src->seekable) {
            err = ESP_ERR_NOT_SUPPORTED;
        }
    }
    if (err != ESP_OK || (seen->format && seen->data)) {
        return err;
    }
    // A chunk of odd size is followed by a pad byte.
    return aka_src_seek_to(src, body + size + (size & 1));
}

// Settles how many bytes of samples there are to read.
static void limit_data(aka_pcm_t *pcm, size_t block_bytes)
{
    if (pcm->frames_declared != AKA_PCM_UNBOUNDED
        && pcm->frames_declared * block_bytes < pcm->data_bytes) {
        pcm->data_bytes = pcm->frames_declared * block_bytes;
    }
    const int64_t size = pcm->src->size(pcm->src);
    if (size < 0) {
        return;
    }
    const uint64_t there = (uint64_t)size > pcm->data_offset ? (uint64_t)size - pcm->data_offset
                                                             : 0;
    if (pcm->data_bytes > there) {
        pcm->cut_short = pcm->must_be_complete;
        pcm->data_bytes = there;
    }
}

static esp_err_t parse(aka_src_t *src, const aka_pcm_container_t *container, aka_pcm_t *pcm)
{
    seen_t seen = {false, false};
    while (!seen.format || !seen.data) {
        esp_err_t err = visit(src, container, pcm, &seen);
        if (err != ESP_OK) {
            return err;
        }
    }
    limit_data(pcm, pcm->file_channels * aka_pcm_sample_bytes(pcm->format));
    if (pcm->file_channels > AKA_CODEC_CHANNELS_MAX) {
        ESP_LOGW(AKA_CODEC_TAG, "warn downmix channels=%u", (unsigned)pcm->file_channels);
    }
    return aka_src_seek_to(src, pcm->data_offset);
}

esp_err_t aka_pcm_open_chunks(aka_src_t *src, const aka_pcm_container_t *container, void **state)
{
    aka_pcm_t *pcm = calloc(1, sizeof(*pcm));
    if (pcm == NULL) {
        return ESP_ERR_NO_MEM;
    }
    pcm->src = src;
    pcm->must_be_complete = container->must_be_complete;
    pcm->frames_declared = AKA_PCM_UNBOUNDED;
    esp_err_t err = parse(src, container, pcm);
    if (err != ESP_OK) {
        free(pcm);
        return err;
    }
    *state = pcm;
    return ESP_OK;
}

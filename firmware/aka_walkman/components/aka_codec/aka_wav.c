// RIFF/WAVE: PCM 8/16/24/32-bit and 32-bit float, plain or extensible. Plain C,
// tested on the host.
#include <string.h>

#include "aka_pcm.h"

#define FORMAT_PCM 1
#define FORMAT_FLOAT 3
#define FORMAT_EXTENSIBLE 0xfffe
#define FMT_BYTES 16
#define FMT_EXTENSIBLE_BYTES 40
#define STREAM_DATA_SIZE UINT32_MAX // as written by a program that cannot seek

typedef struct {
    uint16_t tag;
    uint16_t channels;
    uint32_t rate;
    uint16_t block_align;
    uint16_t bits;       // of the sample's container
    uint16_t valid_bits; // of those, how many carry sound
} fmt_t;

static esp_err_t read_fmt(aka_src_t *src, uint32_t size, fmt_t *fmt)
{
    uint8_t bytes[FMT_EXTENSIBLE_BYTES] = {0};
    if (size < FMT_BYTES) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    const size_t want = size < sizeof(bytes) ? size : sizeof(bytes);
    size_t got = 0;
    esp_err_t err = aka_src_read_full(src, bytes, want, &got);
    if (err != ESP_OK || got < want) {
        return err != ESP_OK ? err : ESP_ERR_INVALID_SIZE;
    }
    *fmt = (fmt_t){
        .tag = aka_pcm_le16(bytes),
        .channels = aka_pcm_le16(bytes + 2),
        .rate = aka_pcm_le32(bytes + 4),
        .block_align = aka_pcm_le16(bytes + 12),
        .bits = aka_pcm_le16(bytes + 14),
        .valid_bits = aka_pcm_le16(bytes + 14),
    };
    if (fmt->tag == FORMAT_EXTENSIBLE) {
        if (want < FMT_EXTENSIBLE_BYTES) {
            return ESP_ERR_NOT_SUPPORTED;
        }
        fmt->valid_bits = aka_pcm_le16(bytes + 18);
        fmt->tag = aka_pcm_le16(bytes + 24); // the start of the sub-format GUID
    }
    return ESP_OK;
}

static esp_err_t sample_format(const fmt_t *fmt, aka_pcm_format_t *format)
{
    if (fmt->tag == FORMAT_FLOAT && fmt->bits == 32) {
        *format = AKA_PCM_F32LE;
        return ESP_OK;
    }
    if (fmt->tag != FORMAT_PCM) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    switch (fmt->bits) {
    case 8: *format = AKA_PCM_U8; return ESP_OK;
    case 16: *format = AKA_PCM_S16LE; return ESP_OK;
    case 24: *format = AKA_PCM_S24LE; return ESP_OK;
    case 32: *format = AKA_PCM_S32LE; return ESP_OK;
    default: return ESP_ERR_NOT_SUPPORTED;
    }
}

static esp_err_t parse_fmt(aka_src_t *src, uint32_t size, aka_pcm_t *pcm)
{
    fmt_t fmt = {0};
    esp_err_t err = read_fmt(src, size, &fmt);
    if (err == ESP_OK) {
        err = sample_format(&fmt, &pcm->format);
    }
    if (err != ESP_OK) {
        return err;
    }
    if (fmt.channels == 0 || fmt.channels > AKA_PCM_FILE_CHANNELS_MAX || fmt.rate == 0
        || fmt.block_align != fmt.channels * aka_pcm_sample_bytes(pcm->format)) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    pcm->file_channels = fmt.channels;
    pcm->sample_rate = fmt.rate;
    const bool plausible = fmt.valid_bits > 0 && fmt.valid_bits <= fmt.bits;
    pcm->bit_depth = (uint8_t)(plausible ? fmt.valid_bits : fmt.bits);
    return ESP_OK;
}

// A size of 0 is also a stream's: the samples go up to the end of the file.
static esp_err_t parse_data(aka_src_t *src, uint32_t size, aka_pcm_t *pcm)
{
    pcm->data_offset = src->tell(src);
    pcm->data_bytes = size == 0 || size == STREAM_DATA_SIZE ? AKA_PCM_UNBOUNDED : size;
    return ESP_OK;
}

static bool wav_probe(const uint8_t *head, size_t len)
{
    return aka_pcm_probe(head, len, "RIFF", "WAVE");
}

static esp_err_t wav_open(aka_src_t *src, void **state)
{
    static const aka_pcm_container_t riff = {
        .format_id = "fmt ",
        .data_id = "data",
        .parse_format = parse_fmt,
        .parse_data = parse_data,
    };
    uint8_t header[AKA_PCM_HEADER_BYTES];
    esp_err_t err = aka_pcm_read_header(src, header);
    if (err != ESP_OK) {
        return err;
    }
    if (memcmp(header, "RIFF", 4) != 0 || memcmp(header + 8, "WAVE", 4) != 0) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    return aka_pcm_open_chunks(src, &riff, state);
}

static const struct aka_decoder_ops wav_ops = {.open = wav_open,
                                               .info = aka_pcm_info,
                                               .read = aka_pcm_read,
                                               .seek = aka_pcm_seek,
                                               .close = aka_pcm_close};

AKA_DECODER(wav, "wav wave", "audio/wav audio/x-wav audio/wave audio/vnd.wave", wav_probe,
            &wav_ops);

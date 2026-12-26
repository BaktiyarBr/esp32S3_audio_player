// DSF and DFF as a decoder of aka_codec. The frames are DoP words, see
// aka_dsd.h.
#include <string.h>

#include "aka_codec.h"
#include "aka_dsd_priv.h"

#define ID_BYTES 4
#define DFF_FORM_OFFSET 12

static bool dsd_probe(const uint8_t *head, size_t len)
{
    if (len < ID_BYTES) {
        return false;
    }
    if (memcmp(head, "DSD ", ID_BYTES) == 0) {
        return true;
    }
    if (memcmp(head, "FRM8", ID_BYTES) != 0) {
        return false;
    }
    // A file cut inside its header is recognised, and then called truncated.
    return len < DFF_FORM_OFFSET + ID_BYTES
           || memcmp(head + DFF_FORM_OFFSET, "DSD ", ID_BYTES) == 0;
}

static esp_err_t dsd_open(aka_src_t *src, void **state)
{
    aka_dsd_stream_t *stream = NULL;
    const char *why = NULL;
    esp_err_t err = aka_dsd_stream_open(src, &stream, &why);
    *state = stream;
    return err;
}

static esp_err_t dsd_info(void *state, aka_codec_info_t *info)
{
    const aka_dsd_info_t *dsd = aka_dsd_stream_info(state);
    *info = (aka_codec_info_t){
        .sample_rate = aka_dsd_carrier_rate(dsd),
        .bit_depth = AKA_DSD_SOURCE_BITS,
        .channels = AKA_DSD_CHANNELS,
        .total_frames = aka_dsd_total_frames(dsd),
    };
    return ESP_OK;
}

static esp_err_t dsd_read(void *state, int32_t *frames, size_t max_frames, size_t *got)
{
    return aka_dsd_stream_read(state, frames, max_frames, got);
}

static esp_err_t dsd_seek(void *state, uint64_t frame, uint64_t *got)
{
    return aka_dsd_stream_seek(state, frame, got);
}

static void dsd_close(void *state)
{
    aka_dsd_stream_close(state);
}

static const struct aka_decoder_ops dsd_ops = {
    .open = dsd_open, .info = dsd_info, .read = dsd_read,
    .seek = dsd_seek, .close = dsd_close};

AKA_DECODER(dsd, "dsf dff", "audio/dsf audio/x-dsf audio/dff audio/x-dff audio/x-dsd",
            dsd_probe, &dsd_ops);

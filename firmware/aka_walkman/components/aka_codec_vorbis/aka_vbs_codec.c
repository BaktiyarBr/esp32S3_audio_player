#include "aka_vbs_codec.h"

esp_err_t aka_vbs_codec_open(const aka_vbs_setup_t *setup, aka_vbs_codec_t **out)
{
    *out = NULL;
    switch (setup->format) {
    case AKA_VBS_VORBIS:
        return aka_vbs_vorbis_open(setup, out);
    case AKA_VBS_OPUS:
        return aka_vbs_opus_open(setup, out);
    case AKA_VBS_FLAC:
        return aka_vbs_flac_open(setup, out);
    }
    return ESP_ERR_NOT_SUPPORTED;
}

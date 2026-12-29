// Picks the tag formats a file can carry and reads them, the preferred one
// first. Plain C, tested on the host.
#include <string.h>

#include "aka_codec.h"
#include "aka_tags_priv.h"

#define MAGIC_BYTES 8
#define MS_PER_S 1000u

static void parse(aka_file_t *file, aka_tags_t *tags)
{
    const uint64_t id3 = aka_id3v2_size(file, 0);
    uint8_t magic[MAGIC_BYTES] = {0};
    aka_file_read(file, id3, magic, sizeof(magic));
    if (memcmp(magic, "fLaC", 4) == 0) {
        aka_flac_parse(file, id3, tags);
        aka_id3v2_parse(file, 0, tags);
    } else if (memcmp(magic, "OggS", 4) == 0 && id3 == 0) {
        aka_ogg_parse(file, tags);
    } else if (memcmp(magic, "RIFF", 4) == 0 || memcmp(magic, "FORM", 4) == 0) {
        aka_id3v2_parse(file, 0, tags);
    } else if (memcmp(magic + 4, "ftyp", 4) == 0 && id3 == 0) {
        aka_mp4_parse(file, tags);
    } else { // MP3, WavPack, Monkey's Audio
        aka_id3v2_parse(file, 0, tags);
        aka_ape_parse(file, tags);
        aka_id3v1_parse(file, tags);
    }
}

// 0 for a format without a decoder, or a stream it cannot measure.
static uint32_t duration_of(const char *path)
{
    aka_codec_t *codec = NULL;
    if (aka_codec_open(path, &codec) != ESP_OK) {
        return 0;
    }
    const aka_codec_info_t *info = aka_codec_info(codec);
    const uint64_t ms = info->total_frames * MS_PER_S / info->sample_rate;
    aka_codec_close(codec);
    return ms > UINT32_MAX ? UINT32_MAX : (uint32_t)ms;
}

esp_err_t aka_tags_read(const char *path, aka_tags_t *out)
{
    if (path == NULL || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *out = (aka_tags_t){0};
    aka_file_t file;
    esp_err_t err = aka_file_open(path, &file);
    if (err != ESP_OK) {
        return err;
    }
    parse(&file, out);
    const bool failed = file.failed;
    aka_file_close(&file);
    if (failed) {
        *out = (aka_tags_t){0};
        return ESP_FAIL;
    }
    out->duration_ms = duration_of(path);
    return ESP_OK;
}

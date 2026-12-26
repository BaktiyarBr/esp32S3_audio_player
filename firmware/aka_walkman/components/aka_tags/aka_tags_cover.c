// Which picture is the cover, and its thumbnail. Plain C, tested on the host.
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "aka_image.h"
#include "aka_tags_priv.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_crc.h"

#define FILE_LIMIT (8u * 1024 * 1024)
#define PATH_BYTES 512

static aka_image_result_t decode_region(aka_file_t *file, uint64_t offset, uint64_t length,
                                        bool unsync, aka_thumb_t *thumb)
{
    aka_region_t region;
    uint8_t magic[2] = {0};
    aka_region_init(&region, file, offset, offset + length, unsync);
    aka_stream_read(&region.base, magic, sizeof(magic));
    aka_region_init(&region, file, offset, offset + length, unsync);
    if (magic[0] == 0xff && magic[1] == 0xd8) {
        return aka_jpeg_decode(&region.base, thumb);
    }
    if (magic[0] == 0x89 && magic[1] == 'P') {
        return aka_png_decode(&region.base, thumb);
    }
    return AKA_IMAGE_BAD;
}

// Puts the thumbnail of one picture into *out, or notes why not.
static void try_picture(const char *path, const aka_tags_picture_t *picture,
                        aka_tags_cover_source_t source, aka_thumb_t *thumb,
                        aka_tags_cover_t *out)
{
    if (picture->length > FILE_LIMIT) {
        out->too_large = true;
        return;
    }
    aka_file_t file;
    if (aka_file_open(path, &file) != ESP_OK) {
        return;
    }
    aka_image_result_t result =
        decode_region(&file, picture->offset, picture->length, picture->unsync, thumb);
    if (file.failed) {
        result = AKA_IMAGE_BAD;
    }
    aka_file_close(&file);
    if (result == AKA_IMAGE_OK) {
        aka_thumb_finish(thumb, out->bits);
        out->crc32 = esp_rom_crc32_le(0, out->bits, sizeof(out->bits));
        out->source = source;
    } else if (result == AKA_IMAGE_TOO_LARGE) {
        out->too_large = true;
    } else {
        ESP_LOGW("cover", "cannot decode the %s picture",
                 source == AKA_TAGS_COVER_EMBEDDED ? "embedded" : "folder");
    }
}

static void try_folder(const char *path, aka_thumb_t *thumb, aka_tags_cover_t *out)
{
    static const char *const names[] = {"cover.jpg", "cover.png", "folder.jpg",
                                        "folder.png", "front.jpg", "front.png"};
    const char *slash = strrchr(path, '/');
    const int folder = slash == NULL ? 0 : (int)(slash - path) + 1;
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        char candidate[PATH_BYTES];
        const int length = snprintf(candidate, sizeof(candidate), "%.*s%s", folder, path,
                                    names[i]);
        struct stat info;
        if (length >= (int)sizeof(candidate) || stat(candidate, &info) != 0
            || !S_ISREG(info.st_mode) || info.st_size <= 0) {
            continue;
        }
        const aka_tags_picture_t picture = {
            .length = info.st_size > (long)FILE_LIMIT ? FILE_LIMIT + 1u : (uint32_t)info.st_size,
        };
        try_picture(candidate, &picture, AKA_TAGS_COVER_FOLDER, thumb, out);
        if (out->source != AKA_TAGS_COVER_NONE) {
            return;
        }
    }
}

esp_err_t aka_tags_cover(const char *path, const aka_tags_t *tags, aka_tags_cover_t *out)
{
    if (path == NULL || tags == NULL || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *out = (aka_tags_cover_t){0};
    aka_thumb_t *thumb = heap_caps_malloc(sizeof(*thumb), MALLOC_CAP_SPIRAM);
    if (thumb == NULL) {
        return ESP_ERR_NO_MEM;
    }
    if (tags->picture.length > 0) {
        try_picture(path, &tags->picture, AKA_TAGS_COVER_EMBEDDED, thumb, out);
    }
    if (out->source == AKA_TAGS_COVER_NONE) {
        try_folder(path, thumb, out);
    }
    heap_caps_free(thumb);
    return ESP_OK;
}

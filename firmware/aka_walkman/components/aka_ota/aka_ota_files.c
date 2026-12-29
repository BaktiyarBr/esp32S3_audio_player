// Reading the update from the card.
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "aka_ota_files.h"
#include "esp_log.h"

#define PATH_BYTES 256

static const char *TAG = "ota";

static bool join(char *out, const char *dir, const char *name, const char *suffix)
{
    const int len = snprintf(out, PATH_BYTES, "%s/%s%s", dir, name, suffix);
    return len > 0 && len < PATH_BYTES;
}

bool aka_ota_files_present(const char *dir)
{
    char path[PATH_BYTES];
    struct stat info;
    return join(path, dir, AKA_OTA_IMAGE_NAME, "") && stat(path, &info) == 0;
}

typedef struct {
    FILE *file;
    uint32_t position;
} image_t;

static esp_err_t read_image(void *ctx, uint32_t offset, void *data, size_t len)
{
    image_t *image = ctx;
    if (offset != image->position && fseek(image->file, (long)offset, SEEK_SET) != 0) {
        return ESP_FAIL;
    }
    const size_t got = fread(data, 1, len, image->file);
    image->position = offset + (uint32_t)got;
    return got == len ? ESP_OK : ESP_FAIL;
}

static aka_ota_result_t read_sig(const char *dir, uint8_t *sig, size_t capacity, size_t *len)
{
    char path[PATH_BYTES];
    if (!join(path, dir, AKA_OTA_SIG_NAME, "")) {
        return AKA_OTA_READ_ERROR;
    }
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return errno == ENOENT ? AKA_OTA_SIG_MISSING : AKA_OTA_READ_ERROR;
    }
    *len = fread(sig, 1, capacity, file);
    const bool failed = ferror(file) != 0;
    (void)fclose(file);
    return failed ? AKA_OTA_READ_ERROR : AKA_OTA_OK;
}

static aka_ota_result_t open_image(const char *dir, image_t *image, uint32_t *bytes)
{
    char path[PATH_BYTES];
    if (!join(path, dir, AKA_OTA_IMAGE_NAME, "")) {
        return AKA_OTA_READ_ERROR;
    }
    image->file = fopen(path, "rb");
    if (image->file == NULL) {
        return errno == ENOENT ? AKA_OTA_NO_FILE : AKA_OTA_READ_ERROR;
    }
    // Large reads go straight into the caller's buffer.
    (void)setvbuf(image->file, NULL, _IONBF, 0);
    long end = -1;
    if (fseek(image->file, 0, SEEK_END) == 0) {
        end = ftell(image->file);
    }
    if (end < 0 || fseek(image->file, 0, SEEK_SET) != 0) {
        (void)fclose(image->file);
        return AKA_OTA_READ_ERROR;
    }
    *bytes = (uint32_t)end;
    return AKA_OTA_OK;
}

// An installed file keeps its content under another name, so that it is not
// installed again. An older one with that name is replaced.
static void mark_done(const char *dir, const char *name)
{
    char from[PATH_BYTES];
    char to[PATH_BYTES];
    if (!join(from, dir, name, "") || !join(to, dir, name, AKA_OTA_DONE_SUFFIX)) {
        return;
    }
    if (remove(to) != 0 && errno != ENOENT) {
        ESP_LOGW(TAG, "cannot replace %s errno=%d", to, errno);
    }
    if (rename(from, to) != 0) {
        ESP_LOGW(TAG, "cannot rename %s errno=%d", from, errno);
    }
}

aka_ota_result_t aka_ota_files_install(const char *dir, const aka_ota_install_t *job,
                                       aka_ota_sig_t *info)
{
    image_t image = {0};
    uint32_t bytes = 0;
    aka_ota_result_t result = open_image(dir, &image, &bytes);
    if (result != AKA_OTA_OK) {
        return result;
    }
    // One byte more than a .sig, to notice one that is too long.
    uint8_t sig[AKA_OTA_SIG_BYTES + 1];
    size_t sig_len = 0;
    result = read_sig(dir, sig, sizeof(sig), &sig_len);
    if (result == AKA_OTA_OK) {
        const aka_ota_source_t source = {.ctx = &image, .bytes = bytes, .read = read_image};
        aka_ota_install_t from_file = *job;
        from_file.source = &source;
        result = aka_ota_install(&from_file, sig, sig_len, info);
    }
    (void)fclose(image.file);
    if (result == AKA_OTA_OK) {
        mark_done(dir, AKA_OTA_IMAGE_NAME);
        mark_done(dir, AKA_OTA_SIG_NAME);
    }
    return result;
}

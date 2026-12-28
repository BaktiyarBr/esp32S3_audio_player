// TEST BUILDS ONLY: see aka_ota_put.h.
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "aka_ota_files.h"
#include "aka_ota_put.h"

#define PATH_BYTES 256
#define FOLDER_MODE 0775

const char *aka_ota_put_result_text(aka_ota_put_result_t result)
{
    switch (result) {
    case AKA_OTA_PUT_OK: return "ok";
    case AKA_OTA_PUT_BAD_NAME: return "no such file name";
    case AKA_OTA_PUT_BAD_SIZE: return "size out of range";
    case AKA_OTA_PUT_NOT_OURS: return "file exists and is not the one named";
    case AKA_OTA_PUT_ABSENT: return "no such file";
    case AKA_OTA_PUT_CARD: return "card error";
    case AKA_OTA_PUT_TIMEOUT: return "data stopped";
    case AKA_OTA_PUT_CHECKSUM: return "checksum mismatch";
    }
    return "unknown error";
}

uint32_t aka_ota_put_crc(uint32_t crc, const void *data, size_t len)
{
    // Four bits at a time, reflected polynomial 0xEDB88320.
    static const uint32_t table[16] = {0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC,
                                       0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
                                       0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C,
                                       0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C};
    const uint8_t *bytes = data;
    crc = ~crc;
    for (size_t i = 0; i < len; i++) {
        crc = table[(crc ^ bytes[i]) & 0x0F] ^ (crc >> 4);
        crc = table[(crc ^ (bytes[i] >> 4)) & 0x0F] ^ (crc >> 4);
    }
    return ~crc;
}

typedef struct {
    const char *name;
    const char *file;
    const char *suffix;
    uint32_t max_bytes;
} slot_name_t;

static const slot_name_t NAMES[] = {
    {"bin", AKA_OTA_IMAGE_NAME, "", AKA_OTA_PUT_MAX_IMAGE},
    {"sig", AKA_OTA_SIG_NAME, "", AKA_OTA_PUT_MAX_SIG},
    {"bin.done", AKA_OTA_IMAGE_NAME, AKA_OTA_DONE_SUFFIX, AKA_OTA_PUT_MAX_IMAGE},
    {"sig.done", AKA_OTA_SIG_NAME, AKA_OTA_DONE_SUFFIX, AKA_OTA_PUT_MAX_SIG},
};

// The entry for `name`, with its path, or NULL.
static const slot_name_t *find(const char *dir, const char *name, char *path)
{
    for (size_t i = 0; i < sizeof(NAMES) / sizeof(NAMES[0]); i++) {
        if (strcmp(NAMES[i].name, name) != 0) {
            continue;
        }
        const int len = snprintf(path, PATH_BYTES, "%s/%s%s", dir, NAMES[i].file, NAMES[i].suffix);
        return len > 0 && len < PATH_BYTES ? &NAMES[i] : NULL;
    }
    return NULL;
}

static aka_ota_put_result_t file_crc(const char *path, uint8_t *buffer, uint32_t *bytes,
                                     uint32_t *crc)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return errno == ENOENT ? AKA_OTA_PUT_ABSENT : AKA_OTA_PUT_CARD;
    }
    uint32_t total = 0;
    uint32_t sum = 0;
    size_t got = 0;
    while ((got = fread(buffer, 1, AKA_OTA_PUT_PIECE, file)) > 0) {
        sum = aka_ota_put_crc(sum, buffer, got);
        total += (uint32_t)got;
    }
    const bool failed = ferror(file) != 0;
    (void)fclose(file);
    *bytes = total;
    *crc = sum;
    return failed ? AKA_OTA_PUT_CARD : AKA_OTA_PUT_OK;
}

aka_ota_put_result_t aka_ota_put_stat(const char *dir, const char *name, uint8_t *buffer,
                                      uint32_t *bytes, uint32_t *crc)
{
    char path[PATH_BYTES];
    return find(dir, name, path) == NULL ? AKA_OTA_PUT_BAD_NAME
                                         : file_crc(path, buffer, bytes, crc);
}

aka_ota_put_result_t aka_ota_put_remove(const char *dir, const char *name, uint32_t crc,
                                        uint8_t *buffer)
{
    char path[PATH_BYTES];
    if (find(dir, name, path) == NULL) {
        return AKA_OTA_PUT_BAD_NAME;
    }
    uint32_t bytes = 0;
    uint32_t found = 0;
    const aka_ota_put_result_t result = file_crc(path, buffer, &bytes, &found);
    if (result != AKA_OTA_PUT_OK) {
        return result;
    }
    if (found != crc) {
        return AKA_OTA_PUT_NOT_OURS;
    }
    return remove(path) == 0 ? AKA_OTA_PUT_OK : AKA_OTA_PUT_CARD;
}

// The pieces from the link into the open file.
static aka_ota_put_result_t take(FILE *file, const aka_ota_put_request_t *request,
                                 const aka_ota_put_link_t *link)
{
    for (uint32_t done = 0; done < request->bytes;) {
        const uint32_t left = request->bytes - done;
        const uint32_t piece = left < AKA_OTA_PUT_PIECE ? left : AKA_OTA_PUT_PIECE;
        link->ready(link->ctx, done);
        for (uint32_t got = 0; got < piece;) {
            const int read = link->read(link->ctx, request->buffer + got, piece - got);
            if (read <= 0) {
                return AKA_OTA_PUT_TIMEOUT;
            }
            got += (uint32_t)read;
        }
        if (fwrite(request->buffer, 1, piece, file) != piece) {
            return AKA_OTA_PUT_CARD;
        }
        done += piece;
    }
    return AKA_OTA_PUT_OK;
}

// Whether the file may be written: it is absent, or it is the one named.
static aka_ota_put_result_t may_write(const char *path, const aka_ota_put_request_t *request)
{
    uint32_t bytes = 0;
    uint32_t crc = 0;
    const aka_ota_put_result_t result = file_crc(path, request->buffer, &bytes, &crc);
    if (result == AKA_OTA_PUT_ABSENT) {
        return AKA_OTA_PUT_OK;
    }
    if (result != AKA_OTA_PUT_OK) {
        return result;
    }
    return request->has_old_crc && request->old_crc == crc ? AKA_OTA_PUT_OK : AKA_OTA_PUT_NOT_OURS;
}

aka_ota_put_result_t aka_ota_put_receive(const char *dir, const aka_ota_put_request_t *request,
                                         const aka_ota_put_link_t *link)
{
    char path[PATH_BYTES];
    const slot_name_t *slot = find(dir, request->name, path);
    if (slot == NULL || slot->suffix[0] != '\0') {
        return AKA_OTA_PUT_BAD_NAME;
    }
    if (request->bytes == 0 || request->bytes > slot->max_bytes) {
        return AKA_OTA_PUT_BAD_SIZE;
    }
    const aka_ota_put_result_t allowed = may_write(path, request);
    if (allowed != AKA_OTA_PUT_OK) {
        return allowed;
    }
    if (mkdir(dir, FOLDER_MODE) != 0 && errno != EEXIST) {
        return AKA_OTA_PUT_CARD;
    }
    FILE *file = fopen(path, "wb");
    if (file == NULL) {
        return AKA_OTA_PUT_CARD;
    }
    aka_ota_put_result_t result = take(file, request, link);
    if (fclose(file) != 0 && result == AKA_OTA_PUT_OK) {
        result = AKA_OTA_PUT_CARD;
    }
    if (result == AKA_OTA_PUT_OK) {
        uint32_t bytes = 0;
        uint32_t crc = 0;
        result = file_crc(path, request->buffer, &bytes, &crc);
        if (result == AKA_OTA_PUT_OK && (bytes != request->bytes || crc != request->crc)) {
            result = AKA_OTA_PUT_CHECKSUM;
        }
    }
    if (result != AKA_OTA_PUT_OK) {
        (void)remove(path); // ours, and not what was meant
        link->drain(link->ctx);
    }
    return result;
}

// POSIX file calls, so the host tests run it unchanged.
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "aka_tags_io.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

#define YIELD_PERIOD_US 500000

esp_err_t aka_file_open(const char *path, aka_file_t *file)
{
    *file = (aka_file_t){.fd = -1};
    const int fd = open(path, O_RDONLY);
    if (fd < 0) {
        const int error = errno;
        ESP_LOGE("tags", "open errno=%d", error);
        return error == ENOENT ? ESP_ERR_NOT_FOUND : ESP_FAIL;
    }
    struct stat info;
    if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode)) {
        close(fd);
        return ESP_FAIL;
    }
    // DMA-capable memory is what reaches the card's full speed.
    uint8_t *block = heap_caps_malloc(AKA_FILE_BLOCK_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (block == NULL) {
        block = heap_caps_malloc(AKA_FILE_BLOCK_BYTES, MALLOC_CAP_DEFAULT);
    }
    if (block == NULL) {
        close(fd);
        return ESP_ERR_NO_MEM;
    }
    *file = (aka_file_t){.fd = fd,
                         .size = (uint64_t)info.st_size,
                         .block = block,
                         .paused_at = esp_timer_get_time()};
    return ESP_OK;
}

void aka_file_close(aka_file_t *file)
{
    if (file->fd >= 0 && close(file->fd) != 0) {
        ESP_LOGW("tags", "close errno=%d", errno);
    }
    heap_caps_free(file->block);
    *file = (aka_file_t){.fd = -1};
}

static bool load_block(aka_file_t *file, uint64_t offset)
{
    if (esp_timer_get_time() - file->paused_at > YIELD_PERIOD_US) {
        aka_tags_yield();
        file->paused_at = esp_timer_get_time();
    }
    const uint64_t start = offset - offset % AKA_FILE_BLOCK_BYTES;
    file->block_len = 0;
    if (lseek(file->fd, (off_t)start, SEEK_SET) < 0) {
        ESP_LOGE("tags", "seek errno=%d", errno);
        file->failed = true;
        return false;
    }
    size_t total = 0;
    while (total < AKA_FILE_BLOCK_BYTES) {
        const ssize_t count = read(file->fd, file->block + total, AKA_FILE_BLOCK_BYTES - total);
        if (count < 0) {
            ESP_LOGE("tags", "read errno=%d", errno);
            file->failed = true;
            return false;
        }
        if (count == 0) {
            break;
        }
        total += (size_t)count;
    }
    file->block_pos = start;
    file->block_len = total;
    return true;
}

size_t aka_file_read(aka_file_t *file, uint64_t offset, void *buffer, size_t len)
{
    size_t done = 0;
    while (done < len && offset < file->size) {
        if (offset < file->block_pos || offset >= file->block_pos + file->block_len) {
            if (!load_block(file, offset) || offset >= file->block_pos + file->block_len) {
                break;
            }
        }
        const size_t at = (size_t)(offset - file->block_pos);
        const size_t left = file->block_len - at;
        const size_t count = len - done < left ? len - done : left;
        memcpy((uint8_t *)buffer + done, file->block + at, count);
        done += count;
        offset += count;
    }
    return done;
}

static size_t region_plain(aka_region_t *region, void *buffer, size_t len)
{
    const uint64_t left = region->pos < region->end ? region->end - region->pos : 0;
    size_t count = len < left ? len : (size_t)left;
    if (buffer != NULL) {
        count = aka_file_read(region->file, region->pos, buffer, count);
    }
    region->pos += count;
    return count;
}

static size_t region_unsynced(aka_region_t *region, void *buffer, size_t len)
{
    size_t done = 0;
    while (done < len && region->pos < region->end) {
        uint8_t byte = 0;
        if (aka_file_read(region->file, region->pos, &byte, 1) != 1) {
            break;
        }
        region->pos++;
        const bool drop = region->after_ff && byte == 0x00;
        region->after_ff = byte == 0xff;
        if (drop) {
            continue;
        }
        if (buffer != NULL) {
            ((uint8_t *)buffer)[done] = byte;
        }
        done++;
    }
    return done;
}

static size_t region_read(aka_stream_t *stream, void *buffer, size_t len)
{
    aka_region_t *region = (aka_region_t *)stream;
    return region->unsync ? region_unsynced(region, buffer, len)
                          : region_plain(region, buffer, len);
}

void aka_region_init(aka_region_t *region, aka_file_t *file, uint64_t offset, uint64_t end,
                     bool unsync)
{
    *region = (aka_region_t){
        .base = {.read = region_read},
        .file = file,
        .pos = offset,
        .end = end < file->size ? end : file->size,
        .unsync = unsync,
    };
}

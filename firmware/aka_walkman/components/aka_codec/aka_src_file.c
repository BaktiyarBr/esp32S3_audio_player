// The file source. It reads the card in large aligned pieces into DMA-capable
// memory, which is what reaches the card's full speed, whatever sizes the
// decoder asks for. POSIX file calls, so the host tests run it unchanged.
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "aka_codec_priv.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

// One per open file, two around a gapless join, in internal RAM.
#define CHUNK_BYTES (16 * 1024)

typedef struct {
    aka_src_t base;
    int fd;
    uint64_t size;
    uint64_t pos;         // of the next byte to hand out
    uint64_t chunk_start; // file offset of chunk[0]
    size_t chunk_len;     // 0: nothing buffered
    uint64_t fd_pos;
    uint8_t *chunk;
} file_src_t;

// Fills the chunk that holds `pos`. -1 on an error.
static int load_chunk(file_src_t *file)
{
    const uint64_t start = file->pos - file->pos % CHUNK_BYTES;
    file->chunk_len = 0;
    if (file->fd_pos != start && lseek(file->fd, (off_t)start, SEEK_SET) < 0) {
        ESP_LOGE(AKA_CODEC_TAG, "seek errno=%d", errno);
        file->fd_pos = UINT64_MAX; // unknown
        return -1;
    }
    size_t total = 0;
    while (total < CHUNK_BYTES) {
        const ssize_t count = read(file->fd, file->chunk + total, CHUNK_BYTES - total);
        if (count < 0) {
            ESP_LOGE(AKA_CODEC_TAG, "read errno=%d", errno);
            file->fd_pos = UINT64_MAX;
            return -1;
        }
        if (count == 0) {
            break;
        }
        total += (size_t)count;
    }
    file->chunk_start = start;
    file->chunk_len = total;
    file->fd_pos = start + total;
    return 0;
}

static int file_read(aka_src_t *src, void *buffer, size_t len)
{
    file_src_t *file = (file_src_t *)src;
    if (file->pos < file->chunk_start || file->pos >= file->chunk_start + file->chunk_len) {
        if (load_chunk(file) != 0) {
            return -1;
        }
    }
    if (file->pos >= file->chunk_start + file->chunk_len) {
        return 0;
    }
    const size_t offset = (size_t)(file->pos - file->chunk_start);
    const size_t left = file->chunk_len - offset;
    const size_t count = len < left ? len : left;
    memcpy(buffer, file->chunk + offset, count);
    file->pos += count;
    return (int)count;
}

static esp_err_t file_seek(aka_src_t *src, uint64_t offset)
{
    ((file_src_t *)src)->pos = offset;
    return ESP_OK;
}

static uint64_t file_tell(aka_src_t *src)
{
    return ((const file_src_t *)src)->pos;
}

static int64_t file_size(aka_src_t *src)
{
    return (int64_t)((const file_src_t *)src)->size;
}

static void file_close(aka_src_t *src)
{
    file_src_t *file = (file_src_t *)src;
    if (close(file->fd) != 0) {
        ESP_LOGW(AKA_CODEC_TAG, "close errno=%d", errno);
    }
    heap_caps_free(file->chunk);
    free(file);
}

// Takes over `fd`.
static esp_err_t wrap(int fd, uint64_t size, aka_src_t **out)
{
    file_src_t *file = calloc(1, sizeof(*file));
    uint8_t *chunk = heap_caps_malloc(CHUNK_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (chunk == NULL) { // slower, but it works
        chunk = heap_caps_malloc(CHUNK_BYTES, MALLOC_CAP_DEFAULT);
    }
    if (file == NULL || chunk == NULL) {
        free(file);
        heap_caps_free(chunk);
        close(fd);
        return ESP_ERR_NO_MEM;
    }
    *file = (file_src_t){
        .base = {.read = file_read, .seek = file_seek, .tell = file_tell, .size = file_size,
                 .close = file_close, .seekable = true},
        .fd = fd,
        .size = size,
        .chunk = chunk,
    };
    *out = &file->base;
    return ESP_OK;
}

esp_err_t aka_src_file_open(const char *path, aka_src_t **out)
{
    if (path == NULL || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *out = NULL;
    const int fd = open(path, O_RDONLY);
    if (fd < 0) {
        const int error = errno;
        ESP_LOGE(AKA_CODEC_TAG, "open errno=%d", error);
        return error == ENOENT ? ESP_ERR_NOT_FOUND : ESP_FAIL;
    }
    struct stat info;
    if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode)) {
        close(fd);
        return ESP_ERR_NOT_SUPPORTED;
    }
    return wrap(fd, (uint64_t)info.st_size, out);
}

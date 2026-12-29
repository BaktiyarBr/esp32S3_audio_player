// The file source. It reads the card in large aligned pieces, whatever sizes the
// decoder asks for. The card's DMA writes into one small buffer, set aside at
// build time, so that nothing started later can take it from playback: every
// open file reads through it into a chunk of its own in PSRAM. POSIX file and
// thread calls, so the host tests run it unchanged.
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "aka_codec_priv.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

#define CHUNK_BYTES (32 * 1024)
// A quarter of a chunk, so four card reads fill one: every KB here is one that the
// output and the radios lack.
#define DMA_PIECE_BYTES (8 * 1024)

// Static, so in internal RAM and there for certain. The card cannot reach PSRAM:
// read() straight into it goes one sector at a time, too slow for DSD128.
static _Alignas(4) uint8_t dma_piece[DMA_PIECE_BYTES];
static pthread_mutex_t dma_piece_lock = PTHREAD_MUTEX_INITIALIZER;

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

// Reads on into `chunk` through the DMA piece, until it is full or the file
// ends. -1 on an error.
static ssize_t fill_chunk(int fd, uint8_t *chunk)
{
    const int locked = pthread_mutex_lock(&dma_piece_lock);
    if (locked != 0) {
        errno = locked;
        return -1;
    }
    size_t total = 0;
    ssize_t count = 1;
    while (total < CHUNK_BYTES && count > 0) {
        const size_t left = CHUNK_BYTES - total;
        count = read(fd, dma_piece, left < sizeof(dma_piece) ? left : sizeof(dma_piece));
        if (count > 0) {
            memcpy(chunk + total, dma_piece, (size_t)count);
            total += (size_t)count;
        }
    }
    const int failed = count < 0 ? errno : 0;
    (void)pthread_mutex_unlock(&dma_piece_lock); // held by this thread: cannot fail
    errno = failed;
    return failed != 0 ? -1 : (ssize_t)total;
}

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
    const ssize_t total = fill_chunk(file->fd, file->chunk);
    if (total < 0) {
        ESP_LOGE(AKA_CODEC_TAG, "read errno=%d", errno);
        file->fd_pos = UINT64_MAX;
        return -1;
    }
    file->chunk_start = start;
    file->chunk_len = (size_t)total;
    file->fd_pos = start + (size_t)total;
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
    uint8_t *chunk = heap_caps_malloc(CHUNK_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (chunk == NULL) {
        chunk = heap_caps_malloc(CHUNK_BYTES, MALLOC_CAP_DEFAULT);
    }
    if (file == NULL || chunk == NULL) {
        free(file);
        heap_caps_free(chunk);
        close(fd);
        return ESP_ERR_NO_MEM;
    }
    *file = (file_src_t){
        .base = {.read = file_read,
                 .seek = file_seek,
                 .tell = file_tell,
                 .size = file_size,
                 .close = file_close,
                 .seekable = true},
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

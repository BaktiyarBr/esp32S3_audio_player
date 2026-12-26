// Sequential read speed of the card through the file system.
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <unistd.h>

#include "aka_sd.h"
#include "aka_sd_priv.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

#define BENCH_FILE AKA_SD_MOUNT_POINT "/test/wav_192000_24.wav"
#define BENCH_BYTES (4 * 1024 * 1024)
#define CHUNK_BYTES (32 * 1024)

// Returns how many of BENCH_BYTES could be read.
static size_t read_file(int fd, void *buffer)
{
    size_t total = 0;
    while (total < BENCH_BYTES) {
        const size_t left = BENCH_BYTES - total;
        const ssize_t count = read(fd, buffer, left < CHUNK_BYTES ? left : CHUNK_BYTES);
        if (count <= 0) {
            if (count < 0) {
                ESP_LOGE(AKA_SD_TAG, "bench read errno=%d", errno);
            }
            break;
        }
        total += (size_t)count;
    }
    return total;
}

esp_err_t aka_sd_bench(void)
{
    const int fd = open(BENCH_FILE, O_RDONLY);
    if (fd < 0) {
        ESP_LOGE(AKA_SD_TAG, "bench cannot open %s errno=%d", BENCH_FILE, errno);
        return ESP_ERR_NOT_FOUND;
    }
    // In DMA-capable memory the sectors go straight into the buffer.
    void *buffer = heap_caps_malloc(CHUNK_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    esp_err_t err = ESP_ERR_NO_MEM;
    if (buffer != NULL) {
        const int64_t start = esp_timer_get_time();
        const size_t total = read_file(fd, buffer);
        const int64_t micros = esp_timer_get_time() - start;
        if (total == BENCH_BYTES && micros > 0) {
            // Bytes per millisecond are kilobytes per second.
            ESP_LOGI(AKA_SD_TAG, "read_kBps=%" PRIu32, (uint32_t)((int64_t)total * 1000 / micros));
            err = ESP_OK;
        } else {
            ESP_LOGE(AKA_SD_TAG, "bench stopped after %u bytes", (unsigned)total);
            err = ESP_FAIL;
        }
        heap_caps_free(buffer);
    } else {
        ESP_LOGE(AKA_SD_TAG, "bench: no memory");
    }
    close(fd);
    return err;
}

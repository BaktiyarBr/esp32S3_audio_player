#include "aka_web_transfer.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "aka_web_http.h"
#include "aka_web_server.h"
#include "aka_wifi.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TAG AKA_WEB_TAG
#define WIFI_REASON "web"
#define US_PER_MS 1000
#define HEAD_BYTES 320
// Internal memory that stays free beside the bigger chunk: Bluetooth does not
// turn on with less (CONFIG_AKA_BLE_MIN_FREE_KB).
#define LEFT_FREE_BYTES (64 * 1024)
#define PLENTY_BYTES (LEFT_FREE_BYTES + AKA_WEB_CHUNK_BIG_BYTES)

// While a file moves: Wi-Fi stays on and awake, and the CPU clock at the most
// that aka_pm allows just now, which is at least 160 MHz for a transfer.
static void busy(bool on)
{
    aka_web_server_set_transferring(on); // tells aka_pm
    static esp_pm_lock_handle_t speed;
    if (speed == NULL
        && esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "web", &speed) != ESP_OK) {
        speed = NULL; // the transfer is only slower
    }
    const esp_err_t held = on ? aka_wifi_acquire(WIFI_REASON) : aka_wifi_release(WIFI_REASON);
    if (held != ESP_OK) {
        ESP_LOGW(TAG, "wifi hold rc=%s", esp_err_to_name(held));
    }
    aka_wifi_streaming(on);
    if (speed != NULL) {
        const esp_err_t err = on ? esp_pm_lock_acquire(speed) : esp_pm_lock_release(speed);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "pm lock rc=%s", esp_err_to_name(err));
        }
    }
}

// Internal memory that the card can take straight, so that nothing is copied a
// sector at a time; PSRAM serves when there is none.
static char *chunk_alloc(size_t *size)
{
    *size = AKA_WEB_CHUNK_BYTES;
    if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) >= PLENTY_BYTES) {
        char *big = heap_caps_malloc(AKA_WEB_CHUNK_BIG_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
        if (big != NULL) {
            *size = AKA_WEB_CHUNK_BIG_BYTES;
            return big;
        }
    }
    char *chunk = heap_caps_malloc(AKA_WEB_CHUNK_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    return chunk != NULL ? chunk
                         : heap_caps_malloc(AKA_WEB_CHUNK_BYTES, MALLOC_CAP_SPIRAM);
}

static void report(const char *what, uint32_t bytes, int64_t began)
{
    ESP_LOGI(TAG, "%s bytes=%" PRIu32 " ms=%u heap_int=%u largest=%u stack_free=%u", what,
             bytes, (unsigned)((esp_timer_get_time() - began) / US_PER_MS),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)uxTaskGetStackHighWaterMark(NULL));
}

static bool fits(uint32_t bytes)
{
    uint64_t total = 0;
    uint64_t unused = 0;
    return esp_vfs_fat_info(AKA_WEB_ROOT, &total, &unused) != ESP_OK || bytes <= unused;
}

// The body into the upload, one full chunk at a time.
static aka_web_fs_t stream_in(httpd_req_t *req, aka_web_upload_t *upload, char *chunk,
                              size_t size, uint32_t bytes, bool *cut_off)
{
    uint32_t left = bytes;
    while (left > 0) {
        const size_t want = left < size ? left : size;
        size_t have = 0;
        while (have < want) {
            const int got = aka_web_recv(req, chunk + have, want - have);
            if (got <= 0) {
                *cut_off = true;
                return AKA_WEB_FS_ERROR;
            }
            have += (size_t)got;
        }
        const aka_web_fs_t written = aka_web_upload_write(upload, chunk, have);
        if (written != AKA_WEB_FS_OK) {
            return written;
        }
        left -= (uint32_t)have;
    }
    return AKA_WEB_FS_OK;
}

bool aka_web_receive(httpd_req_t *req, const char *path, bool *created, esp_err_t *result)
{
    static aka_web_upload_t upload;
    uint32_t bytes = 0;
    if (!aka_web_length(req, &bytes)) {
        *result = aka_web_error(req, "411 Length Required", "length needed, below 4 GB");
        return false;
    }
    if (aka_web_playing(path)) {
        *result = aka_web_error(req, "409 Conflict", "that file is playing");
        return false;
    }
    if (!fits(bytes)) {
        *result = aka_web_fs_error(req, AKA_WEB_FS_FULL);
        return false;
    }
    size_t size = 0;
    char *chunk = chunk_alloc(&size);
    if (chunk == NULL) {
        *result = aka_web_error(req, "503 Service Unavailable", "no memory");
        return false;
    }
    aka_web_fs_t done = aka_web_upload_begin(&upload, path);
    bool cut_off = false;
    if (done == AKA_WEB_FS_OK) {
        const int64_t began = esp_timer_get_time();
        busy(true);
        aka_web_server_long_body();
        aka_web_continue(req);
        done = stream_in(req, &upload, chunk, size, bytes, &cut_off);
        if (done == AKA_WEB_FS_OK) {
            done = aka_web_upload_finish(&upload, created);
        }
        aka_web_upload_abort(&upload); // nothing to do after a finish
        busy(false);
        report(done == AKA_WEB_FS_OK ? "upload ok" : "upload failed", bytes, began);
    }
    heap_caps_free(chunk);
    if (done == AKA_WEB_FS_OK) {
        aka_web_server_files_changed();
        return true;
    }
    if (cut_off) {
        // Nobody to answer, as a rule. The connection is closed.
        (void)aka_web_reply(req, "400 Bad Request", NULL, NULL);
        *result = ESP_FAIL;
        return false;
    }
    *result = aka_web_fs_error(req, done);
    return false;
}

aka_web_fs_t aka_web_copy(const char *from, const char *to, bool overwrite, bool shallow,
                          bool *created)
{
    size_t size = 0;
    char *chunk = chunk_alloc(&size);
    if (chunk == NULL) {
        return AKA_WEB_FS_ERROR;
    }
    busy(true);
    const aka_web_fs_t done = aka_web_fs_copy(from, to, overwrite, shallow, created, chunk, size);
    busy(false);
    heap_caps_free(chunk);
    return done;
}

static bool send_head(httpd_req_t *req, long size)
{
    static char head[HEAD_BYTES];
    // Never shown in the browser: a page somebody copied to the card must not
    // run with the player's own address.
    const int len = snprintf(head, sizeof(head),
                             "HTTP/1.1 200 OK\r\n"
                             "Content-Type: application/octet-stream\r\n"
                             "Content-Disposition: attachment\r\n"
                             "X-Content-Type-Options: nosniff\r\n"
                             "Cache-Control: no-store\r\n"
                             "Content-Length: %ld\r\n\r\n",
                             size);
    return aka_web_send_raw(req, head, (size_t)len);
}

esp_err_t aka_web_send_file(httpd_req_t *req, const char *path, bool head)
{
    struct stat info;
    if (stat(path, &info) != 0 || S_ISDIR(info.st_mode)) {
        return aka_web_fs_error(req, AKA_WEB_FS_NOT_FOUND);
    }
    if (head) {
        return send_head(req, (long)info.st_size) ? ESP_OK : ESP_FAIL;
    }
    const int file = open(path, O_RDONLY);
    size_t size = 0;
    char *chunk = file >= 0 ? chunk_alloc(&size) : NULL;
    if (chunk == NULL) {
        if (file >= 0) {
            (void)close(file);
        }
        return aka_web_fs_error(req, AKA_WEB_FS_ERROR);
    }
    busy(true);
    long left = (long)info.st_size;
    bool good = send_head(req, left);
    while (good && left > 0) {
        const ssize_t got = read(file, chunk, size);
        good = got > 0 && got <= left && aka_web_send_raw(req, chunk, (size_t)got);
        left -= good ? got : 0;
    }
    busy(false);
    heap_caps_free(chunk);
    (void)close(file);
    // The length is already out: a short file can only end the connection.
    return good ? ESP_OK : ESP_FAIL;
}

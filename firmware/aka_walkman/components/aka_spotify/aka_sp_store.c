#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_settings.h"
#include "aka_sp_crypto.h"
#include "aka_sp_store.h"
#include "aka_sp_text.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define TAG "spotify"
#define WRITER_STACK_BYTES 4096
#define WRITER_PRIORITY 2
#define ID_BYTES (AKA_SP_DEVICE_ID_CHARS / 2)
#define ID_MAX 64
// The login's kind and bytes, as base64 over two settings.
#define PACKED_MAX (1 + AKA_SP_AUTH_MAX)
#define TEXT_MAX AKA_SP_BASE64_SIZE(PACKED_MAX)

AKA_SETTING(spotify_devid, STRING, "", 0, AKA_SP_DEVICE_ID_CHARS, 0);
AKA_SETTING(spotify_user, STRING, "", 0, AKA_SP_USER_MAX - 1, AKA_SETTING_SECRET);
AKA_SETTING(spotify_blob, STRING, "", 0, AKA_SETTING_STRING_MAX, AKA_SETTING_SECRET);
AKA_SETTING(spotify_blob2, STRING, "", 0, AKA_SETTING_STRING_MAX, AKA_SETTING_SECRET);
AKA_SETTING(spotify_id, STRING, "", 0, ID_MAX, AKA_SETTING_SECRET);
AKA_SETTING(spotify_secret, STRING, "", 0, ID_MAX, AKA_SETTING_SECRET);
AKA_SETTING(spotify_vol, INT, -1, -1, 100, 0);

typedef enum { WRITE_ID, WRITE_LOGIN, WRITE_VOLUME } what_t;

typedef struct {
    what_t what;
    int volume;
    char id[AKA_SP_DEVICE_ID_CHARS + 1];
    char user[AKA_SP_USER_MAX];
    char text[TEXT_MAX]; // "" forgets
} job_t;

static StaticSemaphore_t lock_memory;
static SemaphoreHandle_t lock; // writes keep their order

__attribute__((constructor)) static void create_lock(void)
{
    lock = xSemaphoreCreateMutexStatic(&lock_memory);
}

static void put(const char *key, const char *value)
{
    const esp_err_t err = aka_settings_set_str(key, value);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "save key=%s rc=%s", key, esp_err_to_name(err));
    }
}

static void write_login(job_t *job)
{
    const size_t len = strlen(job->text);
    char first[AKA_SETTING_TEXT_MAX];
    const size_t head = len < AKA_SETTING_STRING_MAX ? len : AKA_SETTING_STRING_MAX;
    memcpy(first, job->text, head);
    first[head] = '\0';
    put("spotify_user", job->user);
    put("spotify_blob", first);
    put("spotify_blob2", job->text + head);
    memset(first, 0, sizeof(first));
}

static void writer(void *arg)
{
    job_t *job = arg;
    xSemaphoreTake(lock, portMAX_DELAY);
    switch (job->what) {
    case WRITE_ID: put("spotify_devid", job->id); break;
    case WRITE_LOGIN: write_login(job); break;
    case WRITE_VOLUME: {
        const esp_err_t err = aka_settings_set_int("spotify_vol", job->volume);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "save key=spotify_vol rc=%s", esp_err_to_name(err));
        }
        break;
    }
    }
    xSemaphoreGive(lock);
    memset(job, 0, sizeof(*job));
    free(job);
    vTaskDelete(NULL);
}

static void write(job_t *job)
{
    // In internal RAM: it writes flash.
    if (xTaskCreatePinnedToCore(writer, "sp_store", WRITER_STACK_BYTES, job, WRITER_PRIORITY,
                                NULL, 0)
        != pdPASS) {
        ESP_LOGW(TAG, "no memory to save");
        memset(job, 0, sizeof(*job));
        free(job);
    }
}

static job_t *job_new(what_t what)
{
    job_t *job = calloc(1, sizeof(*job));
    if (job == NULL) {
        ESP_LOGW(TAG, "no memory to save");
    } else {
        job->what = what;
    }
    return job;
}

void aka_sp_store_device_id(char out[AKA_SP_DEVICE_ID_CHARS + 1])
{
    char kept[AKA_SP_DEVICE_ID_CHARS + 1] = "";
    if (aka_settings_get_str("spotify_devid", kept, sizeof(kept)) == ESP_OK
        && strlen(kept) == AKA_SP_DEVICE_ID_CHARS
        && strspn(kept, "0123456789abcdef") == AKA_SP_DEVICE_ID_CHARS) {
        memcpy(out, kept, sizeof(kept));
        return;
    }
    // Random, so that it says nothing about this board.
    uint8_t bytes[ID_BYTES];
    aka_sp_random(bytes, sizeof(bytes));
    aka_sp_hex(bytes, sizeof(bytes), out);
    job_t *job = job_new(WRITE_ID);
    if (job != NULL) {
        memcpy(job->id, out, sizeof(job->id));
        write(job);
    }
}

bool aka_sp_store_load(aka_sp_creds_t *creds)
{
    memset(creds, 0, sizeof(*creds));
    char *text = calloc(1, 2 * AKA_SETTING_TEXT_MAX);
    uint8_t *packed = malloc(PACKED_MAX);
    size_t len = 0;
    bool ok = text != NULL && packed != NULL
              && aka_settings_get_str("spotify_user", creds->user, sizeof(creds->user)) == ESP_OK
              && creds->user[0] != '\0'
              && aka_settings_get_str("spotify_blob", text, AKA_SETTING_TEXT_MAX) == ESP_OK;
    if (ok) {
        const size_t head = strlen(text);
        ok = head > 0
             && aka_settings_get_str("spotify_blob2", text + head, AKA_SETTING_TEXT_MAX) == ESP_OK
             && aka_sp_base64_decode(text, strlen(text), packed, PACKED_MAX, &len) && len > 1;
    }
    if (ok) {
        creds->auth_type = packed[0];
        creds->auth_len = len - 1;
        memcpy(creds->auth, packed + 1, len - 1);
    } else {
        memset(creds, 0, sizeof(*creds));
    }
    if (text != NULL) {
        memset(text, 0, 2 * AKA_SETTING_TEXT_MAX);
    }
    if (packed != NULL) {
        memset(packed, 0, PACKED_MAX);
    }
    free(text);
    free(packed);
    return ok;
}

void aka_sp_store_save(const aka_sp_creds_t *creds)
{
    const bool usable = creds != NULL && creds->auth_len > 0
                        && creds->auth_len <= AKA_SP_AUTH_MAX && creds->auth_type <= UINT8_MAX;
    // Only NULL writes the empty values that erase the login.
    job_t *job = creds == NULL || usable ? job_new(WRITE_LOGIN) : NULL;
    if (job == NULL) {
        return;
    }
    if (usable) {
        uint8_t *packed = malloc(PACKED_MAX);
        if (packed == NULL) {
            ESP_LOGW(TAG, "no memory to save");
            free(job);
            return;
        }
        packed[0] = (uint8_t)creds->auth_type;
        memcpy(packed + 1, creds->auth, creds->auth_len);
        aka_sp_base64_encode(packed, 1 + creds->auth_len, job->text, sizeof(job->text));
        snprintf(job->user, sizeof(job->user), "%s", creds->user);
        memset(packed, 0, PACKED_MAX);
        free(packed);
    }
    write(job);
}

bool aka_sp_store_app_key(char *id, size_t id_size, char *secret, size_t secret_size)
{
    return aka_settings_get_str("spotify_id", id, id_size) == ESP_OK && id[0] != '\0'
           && aka_settings_get_str("spotify_secret", secret, secret_size) == ESP_OK
           && secret[0] != '\0';
}

int aka_sp_store_volume(void)
{
    int32_t level = -1;
    return aka_settings_get_int("spotify_vol", &level) == ESP_OK ? (int)level : -1;
}

void aka_sp_store_set_volume(int level)
{
    job_t *job = job_new(WRITE_VOLUME);
    if (job != NULL) {
        job->volume = level;
        write(job);
    }
}

// The process hook and the taps. The callbacks lock is held while they run, so
// a removed one is never called afterwards.
#include "aka_audio_port.h"
#include "aka_audio_priv.h"

typedef struct {
    aka_audio_tap_fn fn;
    void *ctx;
} tap_t;

static aka_audio_process_fn process_fn;
static void *process_ctx;
static tap_t taps[AKA_AUDIO_MAX_TAPS]; // free slots have no fn

static void lock(void)
{
    aka_audio_port_lock(AKA_AUDIO_LOCK_CALLBACKS);
}

static void unlock(void)
{
    aka_audio_port_unlock(AKA_AUDIO_LOCK_CALLBACKS);
}

esp_err_t aka_audio_set_process(aka_audio_process_fn fn, void *ctx)
{
    lock();
    process_fn = fn;
    process_ctx = ctx;
    unlock();
    return ESP_OK;
}

esp_err_t aka_audio_add_tap(aka_audio_tap_fn fn, void *ctx)
{
    if (fn == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ESP_ERR_NO_MEM;
    lock();
    for (int i = 0; i < AKA_AUDIO_MAX_TAPS; i++) {
        if (taps[i].fn == NULL) {
            taps[i] = (tap_t){.fn = fn, .ctx = ctx};
            err = ESP_OK;
            break;
        }
    }
    unlock();
    return err;
}

esp_err_t aka_audio_remove_tap(aka_audio_tap_fn fn, void *ctx)
{
    esp_err_t err = ESP_ERR_NOT_FOUND;
    lock();
    for (int i = 0; fn != NULL && i < AKA_AUDIO_MAX_TAPS; i++) {
        if (taps[i].fn == fn && taps[i].ctx == ctx) {
            taps[i] = (tap_t){0};
            err = ESP_OK;
            break;
        }
    }
    unlock();
    return err;
}

void audio_hooks_process(int32_t *frames, size_t n)
{
    lock();
    if (process_fn != NULL) {
        process_fn(process_ctx, frames, n);
    }
    unlock();
}

void audio_hooks_taps(const int32_t *frames, size_t n)
{
    lock();
    for (int i = 0; i < AKA_AUDIO_MAX_TAPS; i++) {
        if (taps[i].fn != NULL) {
            taps[i].fn(taps[i].ctx, frames, n);
        }
    }
    unlock();
}

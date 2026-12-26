// Shared by the parts of aka_sd; nothing outside the component includes this.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_events.h"
#include "esp_err.h"

#define AKA_SD_TAG "sd"

#define AKA_SD_KHZ_HIGH 40000    // high speed
#define AKA_SD_KHZ_DEFAULT 20000 // default speed
#define AKA_SD_KHZ_LOW 10000     // last resort on a noisy bus

#define AKA_SD_READ_RETRIES 3

// Posts an SD event on the default loop. Never blocks.
void aka_sd_post(aka_event_id_t id, esp_err_t err);

// The errors a bad signal causes, which a slower clock may cure.
bool aka_sd_is_signal_error(esp_err_t err);

// The next clock step below khz, or khz itself if there is none.
uint32_t aka_sd_lower_khz(uint32_t khz);

// What the read retry needs from the card.
typedef struct {
    esp_err_t (*read)(void *ctx, void *dst, uint32_t sector, uint32_t count);
    void (*slow_down)(void *ctx); // after a signal error, before the next try
    void (*gave_up)(void *ctx);   // after the last retry failed
    void *ctx;
} aka_sd_blockdev_t;

// Reads with up to AKA_SD_READ_RETRIES retries. When all fail it posts
// AKA_EVENT_SD_ERROR and returns the last error.
esp_err_t aka_sd_read_retry(const aka_sd_blockdev_t *dev, void *dst, uint32_t sector,
                            uint32_t count);

// The 2 s status poll: notices a removed card and mounts a new one.
void aka_sd_poll(void);

// What the engine needs from the system: locks, the feed task, memory, time,
// power locks, the DAC and I2S. The host tests replace this layer.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_events.h"
#include "esp_err.h"

#define AKA_AUDIO_DMA_BUFFERS 8
#define AKA_AUDIO_DMA_FRAMES 480 // per buffer; a multiple of 3 for 24-bit slots

typedef enum {
    AKA_AUDIO_LOCK_CONTROL,   // one control call at a time, may be held for long
    AKA_AUDIO_LOCK_STATE,     // the engine's fields, held briefly
    AKA_AUDIO_LOCK_CALLBACKS, // the process hook and the taps
    AKA_AUDIO_LOCK_COUNT,
} aka_audio_lock_t;

void aka_audio_port_lock(aka_audio_lock_t lock);
void aka_audio_port_unlock(aka_audio_lock_t lock);

// Creates the feed task (core 1, high priority) and the monitor task.
esp_err_t aka_audio_port_start_tasks(void);
void aka_audio_port_wake_feed(void);

// The feed task reports "stopped" and "room in the ring"; one waiter each may
// return early or late, so callers check the state again.
void aka_audio_port_signal_idle(void);
void aka_audio_port_wait_idle(uint32_t timeout_ms);
void aka_audio_port_signal_space(void);
void aka_audio_port_wait_space(uint32_t timeout_ms);

uint32_t aka_audio_port_now_ms(void);
void aka_audio_port_delay_ms(uint32_t ms);

// The ring buffer, in PSRAM. Never freed.
void *aka_audio_port_alloc_ring(size_t bytes);

// Runs fn(arg) once in its own task, below the feed task.
esp_err_t aka_audio_port_spawn(void (*fn)(void *arg), void *arg);

// CPU at full speed and no light sleep while `on`.
void aka_audio_port_pm_lock(bool on);

void aka_audio_port_post_fault(const aka_event_audio_fault_t *fault);

esp_err_t aka_audio_port_dac_format(int rate, int bits);
esp_err_t aka_audio_port_dac_mute(bool mute);
// Whether the DAC decodes DoP. Nothing is done if it is in that mode already.
esp_err_t aka_audio_port_dac_dop(bool dop);
// Powers the DAC down and up again.
esp_err_t aka_audio_port_dac_restart(void);

// I2S slave transmitter. open sets it up and starts it, close takes it down.
esp_err_t aka_audio_port_i2s_open(int rate, int bits);
esp_err_t aka_audio_port_i2s_write(const int32_t *frames, size_t n, size_t *written,
                                   uint32_t timeout_ms);
void aka_audio_port_i2s_close(void);
// Times the DMA ran out of data since the last open.
uint32_t aka_audio_port_i2s_underflows(void);

// The fakes of the aka_settings host tests.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_dsp.h"
#include "aka_session.h"
#include "esp_err.h"

// ---------------- NVS, events, card (fake_store.c) ----------------

typedef struct {
    esp_err_t open_error; // ESP_OK: works
    esp_err_t read_error;
    esp_err_t write_error;
    const char *fail_key; // writes of this key fail, after `fail_after` of them
    int fail_after;
    bool card_ready;
    char queue_dir[200];
    int events;                // AKA_EVENT_SETTING_CHANGED posted
    char last_key[16];         // of the last one
    int reboots;
    bool reboot_reset_first;
    void (*reboot_failed)(void);
} fake_store_t;

extern fake_store_t fake_store;

// An empty NVS, no errors, and a queue folder of its own.
void fake_store_reset(void);
// What NVS holds, as if written before this boot.
void fake_nvs_put_int(const char *key, int32_t value);
void fake_nvs_put_str(const char *key, const char *value);
bool fake_nvs_has(const char *key);

// ---------------- DSP, DAC, display (fake_devices.c) ----------------

typedef struct {
    int volume;
    esp_err_t volume_error; // ESP_OK: the DAC takes it
    int rg;
    bool eq_on;
    int preset;
    aka_dsp_band_t bands[AKA_DSP_BANDS]; // of the custom preset
    int gain;                            // -1 until set
    int backlight;
    int contrast;
    bool gapless;
} fake_devices_t;

extern fake_devices_t fake_devices;

// Everything at its default after boot.
void fake_devices_reset(void);

// ---------------- player (fake_play.c) ----------------

typedef struct {
    aka_session_info_t session;
    uint32_t duration_ms;
    bool silent;        // the sink is the one that drops everything
    bool heard;         // something played while it was not
    esp_err_t play_error;
    char loaded[512];   // the path of the loaded track
    int seeks;
} fake_play_t;

extern fake_play_t fake_play;

// Stopped, with an empty queue.
void fake_play_reset(void);

// The mode "usb_dac" on the board: the registration with the mode manager, the
// setting, the events and the console command.
#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "aka_audio.h"
#include "aka_console.h"
#include "aka_dsp.h"
#include "aka_events.h"
#include "aka_mode.h"
#include "aka_module.h"
#include "aka_player.h"
#include "aka_settings.h"
#include "aka_shutdown.h"
#include "aka_uac_feeder.h"
#include "aka_uac_screen.h"
#include "aka_uac_sink.h"
#include "aka_ui.h"
#include "esp_event.h"
#include "esp_log.h"

#define TAG "usb"
#define MODE_NAME "usb_dac"
#define MODULE_PRIORITY 875 // after the screens and the mode manager
#define SHUTDOWN_PRIORITY 210 // before the audio is shut down
// Two task stacks, the endpoints and up to 20 ms of I2S buffers at 192 kHz.
#define INTERNAL_KB 40
#define SETTING_WINDOWS "usb_windows"
#define TOAST_IN_DAC "USB DAC mode"

// Windows wants the feedback as 16.16, macOS, iOS and Linux as 10.14.
AKA_SETTING(usb_windows, BOOL, 0, 0, 1, 0);

static atomic_bool running;

static void warn(const char *what, esp_err_t err)
{
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "%s rc=%s", what, esp_err_to_name(err));
    }
}

static bool windows_feedback(void)
{
    int32_t value = 0;
    warn("setting", aka_settings_get_int(SETTING_WINDOWS, &value));
    return value != 0;
}

// The engine's own output again, and the player's own volume on the DAC.
static void give_output_back(void)
{
    warn("output", aka_audio_set_sink(NULL));
    warn("volume", aka_dsp_set_volume(aka_dsp_volume()));
}

static esp_err_t dac_start(void)
{
    warn("player stop", aka_player_stop());
    esp_err_t err = aka_audio_set_sink(aka_uac_sink());
    if (err == ESP_OK) {
        err = aka_uac_feeder_start(windows_feedback());
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "uac start rc=%s", esp_err_to_name(err));
        give_output_back();
        return err;
    }
    atomic_store(&running, true);
    aka_uac_screen_show(true);
    ESP_LOGI(TAG, "uac ready");
    return ESP_OK;
}

static esp_err_t dac_stop(void)
{
    if (!atomic_load(&running)) {
        return ESP_OK;
    }
    const esp_err_t err = aka_uac_feeder_stop();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "uac did not stop rc=%s", esp_err_to_name(err));
        return err;
    }
    atomic_store(&running, false);
    give_output_back();
    aka_uac_screen_show(false);
    ESP_LOGI(TAG, "uac stopped");
    return ESP_OK;
}

AKA_MODE_STACK(MODE_NAME, dac_start, dac_stop,
               {.usb_otg = true, .ble_ok = true, .psram_mb = 1, .internal_kb = INTERNAL_KB});

// ---------------- events ----------------

// The host owns the output: a track started by hand is stopped again.
static void on_play_started(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    (void)data;
    if (atomic_load(&running)) {
        warn("player stop", aka_player_stop());
        warn("toast", aka_ui_toast(TOAST_IN_DAC));
    }
}

static void on_setting(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    const aka_event_setting_t *setting = data;
    if (atomic_load(&running) && strcmp(setting->key, "volume") == 0) {
        aka_uac_feeder_volume_changed();
    }
}

// ---------------- console ----------------

static int cmd_usb(int argc, char **argv)
{
    if (argc != 2 || strcmp(argv[1], "stats") != 0) {
        printf("usage: usb stats\n");
        return 1;
    }
    const aka_uac_stats_t stats = aka_uac_feeder_stats();
    printf("usb: uac stats underruns=%" PRIu32 " overflows=%" PRIu32 " buffered_ms=%" PRIu32
           " latency_ms=%" PRIu32 "\n",
           stats.underruns, stats.overflows, stats.buffered_ms, stats.latency_ms);
    return 0;
}

AKA_CONSOLE_CMD(usb, "usb stats: the sound card's counters", cmd_usb);

// ---------------- module ----------------

static esp_err_t shutdown(void)
{
    return atomic_load(&running) ? aka_uac_feeder_stop() : ESP_OK;
}

static esp_err_t init(void)
{
    esp_err_t err = esp_event_handler_register(AKA_EVENT, AKA_EVENT_PLAY_STARTED,
                                               on_play_started, NULL);
    if (err == ESP_OK) {
        err = esp_event_handler_register(AKA_EVENT, AKA_EVENT_SETTING_CHANGED, on_setting, NULL);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "event handler rc=%s", esp_err_to_name(err));
    }
    return err;
}

AKA_MODULE(aka_usb_audio, init, MODULE_PRIORITY);
AKA_SHUTDOWN(aka_usb_audio, shutdown, SHUTDOWN_PRIORITY);

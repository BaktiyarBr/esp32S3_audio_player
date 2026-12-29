// The settings screen on the board.
#include <stdatomic.h>
#include <string.h>

#include "aka_module.h"
#include "aka_screen_settings_priv.h"
#include "aka_ui.h"
#include "esp_app_desc.h"
#include "esp_event.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define SCREEN_PRIORITY 300 // features

static const char *TAG = "settings";

static atomic_bool shown;

void aka_screen_settings_port_watch(bool visible)
{
    atomic_store(&shown, visible);
}

const char *aka_screen_settings_port_version(void)
{
    return esp_app_get_description()->version;
}

const char *aka_screen_settings_port_idf(void)
{
    return esp_app_get_description()->idf_ver;
}

void aka_screen_settings_port_log_stack(void)
{
    ESP_LOGI(TAG, "ui stack free=%u", (unsigned)uxTaskGetStackHighWaterMark(NULL));
}

// A value changed elsewhere (console, knob) shows at once.
static void on_changed(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    const char *key = ((const aka_event_setting_t *)data)->key;
    if (strcmp(key, "look") == 0 || strcmp(key, "motion") == 0) {
        aka_screen_settings_apply_looks(); // set on the console
    }
    if (atomic_load(&shown)) {
        aka_ui_redraw();
    }
}

static esp_err_t screen_init(void)
{
    aka_screen_settings_translate(); // aka_settings read the language at 225
    aka_screen_settings_apply_looks();
    return esp_event_handler_register(AKA_EVENT, AKA_EVENT_SETTING_CHANGED, on_changed, NULL);
}

AKA_MODULE(aka_screen_settings, screen_init, SCREEN_PRIORITY);

// The first module of the player: reports a rollback, then starts the recovery
// app if MX1 is held at power-up. The ladder is read here, before aka_input
// owns the ADC, and the ADC is given back afterwards.
#include <stdbool.h>

#include "aka_module.h"
#include "aka_ota.h"
#include "aka_ota_app.h"
#include "aka_ota_flash.h"
#include "aka_ota_slots.h"
#include "board_pins.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// First in the registry: the name sorts before "events".
#define BOOT_PRIORITY 0
#define SAMPLES 8
#define SAMPLE_GAP_MS 5
// The same setup as aka_input: 12 dB, the ladders hang on the 3.3 V rail.
#define LADDER_ATTEN ADC_ATTEN_DB_12
#define LADDER_BITS ADC_BITWIDTH_12
#define SUPPLY_MV 3300
#define PERMILLE 1000

static const char *TAG = "ota";

// Written once, by the first module.
static bool rolled_back;

bool aka_ota_app_rolled_back(void)
{
    return rolled_back;
}

// Reads the MX1/MX2 ladder in thousandths of the supply. Without calibration
// data the reading cannot be trusted, so that is an error.
static esp_err_t read_samples(adc_oneshot_unit_handle_t adc, adc_channel_t channel,
                              adc_cali_handle_t calibration, int permille[SAMPLES])
{
    for (int i = 0; i < SAMPLES; i++) {
        vTaskDelay(pdMS_TO_TICKS(SAMPLE_GAP_MS));
        int raw = 0;
        int millivolts = 0;
        esp_err_t err = adc_oneshot_read(adc, channel, &raw);
        if (err == ESP_OK) {
            err = adc_cali_raw_to_voltage(calibration, raw, &millivolts);
        }
        if (err != ESP_OK) {
            return err;
        }
        permille[i] = millivolts * PERMILLE / SUPPLY_MV;
    }
    return ESP_OK;
}

static esp_err_t sample_ladder(int permille[SAMPLES])
{
    adc_unit_t unit;
    adc_channel_t channel;
    esp_err_t err = adc_oneshot_io_to_channel(PIN_KEYS_12_ADC, &unit, &channel);
    if (err != ESP_OK) {
        return err;
    }
    adc_oneshot_unit_handle_t adc = NULL;
    const adc_oneshot_unit_init_cfg_t unit_config = {.unit_id = unit};
    err = adc_oneshot_new_unit(&unit_config, &adc);
    if (err != ESP_OK) {
        return err;
    }
    const adc_oneshot_chan_cfg_t config = {.atten = LADDER_ATTEN, .bitwidth = LADDER_BITS};
    const adc_cali_curve_fitting_config_t cali_config = {
        .unit_id = unit, .chan = channel, .atten = LADDER_ATTEN, .bitwidth = LADDER_BITS};
    adc_cali_handle_t calibration = NULL;
    err = adc_oneshot_config_channel(adc, channel, &config);
    if (err == ESP_OK) {
        err = adc_cali_create_scheme_curve_fitting(&cali_config, &calibration);
    }
    if (err == ESP_OK) {
        err = read_samples(adc, channel, calibration, permille);
        (void)adc_cali_delete_scheme_curve_fitting(calibration);
    }
    const esp_err_t released = adc_oneshot_del_unit(adc);
    return err != ESP_OK ? err : released;
}

static void start_recovery_if_asked(void)
{
    // Only a power-up (or the reset button): not a restart or a crash.
    if (esp_reset_reason() != ESP_RST_POWERON) {
        return;
    }
    int permille[SAMPLES] = {0};
    const esp_err_t err = sample_ladder(permille);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "key check rc=%s, starting normally", esp_err_to_name(err));
        return;
    }
    const bool held = aka_ota_mx1_held(permille, SAMPLES);
    if (aka_ota_boot_decision(held, true) != AKA_OTA_BOOT_RECOVERY) {
        return;
    }
    ESP_LOGI(TAG, "MX1 held, starting recovery");
    const esp_err_t selected = aka_ota_flash_select_recovery();
    if (selected != ESP_OK) {
        ESP_LOGE(TAG, "no recovery rc=%s", esp_err_to_name(selected));
        return;
    }
    esp_restart();
}

static esp_err_t boot_init(void)
{
    rolled_back = aka_ota_report_rollback();
    start_recovery_if_asked();
    return ESP_OK;
}

AKA_MODULE(aka_ota_boot, boot_init, BOOT_PRIORITY);

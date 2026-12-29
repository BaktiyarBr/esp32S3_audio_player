// The encoder pins, the key ladders on the ADC, the tactile button and event
// posting.
#include "aka_input_hw.h"
#include "board_pins.h"
#include "driver/gpio.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_timer.h"

// 12 dB covers the range the thresholds need, up to about 3.1 V.
#define LADDER_ATTEN ADC_ATTEN_DB_12
#define LADDER_BITS ADC_BITWIDTH_12
// The ladders hang on the 3.3 V rail.
#define SUPPLY_MV 3300
// Used only if the chip has no calibration data.
#define UNCALIBRATED_FULL_SCALE_MV 3100
#define ADC_MAX_RAW 4095
#define US_PER_MS 1000
#define EVENT_POST_TIMEOUT_MS 10

static const char *TAG = "input";

static const int LADDER_PINS[AKA_INPUT_LADDERS] = {PIN_KEYS_12_ADC, PIN_KEYS_34_ADC};

typedef struct {
    adc_channel_t channel;
    adc_cali_handle_t calibration; // NULL if there is none
    bool ready;
} ladder_t;

// Written once by the init functions, before the input task starts.
static adc_oneshot_unit_handle_t adc;
static ladder_t ladders[AKA_INPUT_LADDERS];
static QueueHandle_t encoder_queue;

uint32_t aka_input_hw_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / US_PER_MS);
}

// Both ladder pins are on the same ADC unit, which the first call creates.
static esp_err_t ladder_init(int index)
{
    adc_unit_t unit;
    adc_channel_t channel;
    esp_err_t err = adc_oneshot_io_to_channel(LADDER_PINS[index], &unit, &channel);
    if (err == ESP_OK && adc == NULL) {
        const adc_oneshot_unit_init_cfg_t config = {.unit_id = unit};
        err = adc_oneshot_new_unit(&config, &adc);
    }
    if (err != ESP_OK) {
        return err;
    }
    const adc_oneshot_chan_cfg_t config = {.atten = LADDER_ATTEN, .bitwidth = LADDER_BITS};
    err = adc_oneshot_config_channel(adc, channel, &config);
    if (err != ESP_OK) {
        return err;
    }
    ladders[index] = (ladder_t){.channel = channel, .ready = true};

    const adc_cali_curve_fitting_config_t calibration = {
        .unit_id = unit,
        .chan = channel,
        .atten = LADDER_ATTEN,
        .bitwidth = LADDER_BITS,
    };
    const esp_err_t cali_err = adc_cali_create_scheme_curve_fitting(&calibration,
                                                                    &ladders[index].calibration);
    if (cali_err != ESP_OK) {
        ladders[index].calibration = NULL;
        ESP_LOGW(TAG, "ladder %d uncalibrated rc=%s", index, esp_err_to_name(cali_err));
    }
    return ESP_OK;
}

static esp_err_t tactile_init(void)
{
    const gpio_config_t config = {
        .pin_bit_mask = 1ULL << PIN_BOOT_KEY,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    return gpio_config(&config);
}

esp_err_t aka_input_hw_keys_init(void)
{
    esp_err_t result = tactile_init();
    if (result != ESP_OK) {
        ESP_LOGE(TAG, "tactile pin rc=%s", esp_err_to_name(result));
    }
    for (int i = 0; i < AKA_INPUT_LADDERS; i++) {
        const esp_err_t err = ladder_init(i);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "ladder %d init rc=%s", i, esp_err_to_name(err));
            result = err;
        }
    }
    return result;
}

esp_err_t aka_input_port_ladder_read(int ladder, int *permille)
{
    if (!ladders[ladder].ready) {
        return ESP_ERR_INVALID_STATE;
    }
    int raw = 0;
    esp_err_t err = adc_oneshot_read(adc, ladders[ladder].channel, &raw);
    if (err != ESP_OK) {
        return err;
    }
    int millivolts = raw * UNCALIBRATED_FULL_SCALE_MV / ADC_MAX_RAW;
    if (ladders[ladder].calibration != NULL) {
        err = adc_cali_raw_to_voltage(ladders[ladder].calibration, raw, &millivolts);
        if (err != ESP_OK) {
            return err;
        }
    }
    *permille = millivolts * AKA_INPUT_PERMILLE / SUPPLY_MV;
    return ESP_OK;
}

bool aka_input_port_tactile_down(void)
{
    return gpio_get_level(PIN_BOOT_KEY) == 0;
}

esp_err_t aka_input_hw_encoder_init(void)
{
    const gpio_config_t config = {
        .pin_bit_mask = 1ULL << PIN_ENC_A | 1ULL << PIN_ENC_B,
        .mode = GPIO_MODE_INPUT, // pulled up on the board
    };
    return gpio_config(&config);
}

uint8_t aka_input_hw_encoder_levels(void)
{
    return (uint8_t)(gpio_get_level(PIN_ENC_A) << 1 | gpio_get_level(PIN_ENC_B));
}

static void IRAM_ATTR on_encoder_edge(void *arg)
{
    (void)arg;
    const aka_input_msg_t msg = {
        .type = AKA_INPUT_MSG_ENCODER,
        .at_ms = aka_input_hw_now_ms(),
        .value = aka_input_hw_encoder_levels(),
    };
    BaseType_t woken = pdFALSE;
    // A full queue drops the sample; the decoder is in step again at the next
    // detent.
    (void)xQueueSendFromISR(encoder_queue, &msg, &woken);
    portYIELD_FROM_ISR(woken);
}

// The GPIO interrupt service is shared, and another component may have it
// installed already. That is fine, but the driver would log it as an error.
static esp_err_t install_isr_service(void)
{
    const esp_log_level_t level = esp_log_level_get("gpio");
    esp_log_level_set("gpio", ESP_LOG_NONE);
    const esp_err_t err = gpio_install_isr_service(0);
    esp_log_level_set("gpio", level);
    return err == ESP_ERR_INVALID_STATE ? ESP_OK : err;
}

static esp_err_t watch_pin(gpio_num_t pin)
{
    const esp_err_t err = gpio_set_intr_type(pin, GPIO_INTR_ANYEDGE);
    return err != ESP_OK ? err : gpio_isr_handler_add(pin, on_encoder_edge, NULL);
}

esp_err_t aka_input_hw_encoder_watch(QueueHandle_t queue)
{
    encoder_queue = queue;
    esp_err_t err = install_isr_service();
    if (err == ESP_OK) {
        err = watch_pin(PIN_ENC_A);
    }
    return err == ESP_OK ? watch_pin(PIN_ENC_B) : err;
}

void aka_input_port_post(aka_event_id_t id, const void *payload, size_t size)
{
    const esp_err_t err = esp_event_post(AKA_EVENT, id, payload, size,
                                         pdMS_TO_TICKS(EVENT_POST_TIMEOUT_MS));
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "event %d rc=%s", (int)id, esp_err_to_name(err));
    }
}

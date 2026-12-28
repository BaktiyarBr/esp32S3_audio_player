// The input task: it owns the engine, takes messages from the encoder
// interrupt, the power key and the console, and samples the keys in between.
#include "aka_input_hw.h"
#include "aka_module.h"
#include "esp_event.h"
#include "esp_log.h"
#include "freertos/task.h"

// Core 0, above the power task and the console, below audio.
#define TASK_PRIORITY 5
#define TASK_CORE 0
#define TASK_STACK_BYTES 4096
#define QUEUE_LENGTH 64
#define SEND_TIMEOUT_MS 20
#define DRIVER_PRIORITY 120

static const char *TAG = "input";

static QueueHandle_t queue;
// Written before the task starts, then only read by it.
static uint8_t boot_levels;

esp_err_t aka_input_send(const aka_input_msg_t *msg)
{
    if (queue == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    return xQueueSend(queue, msg, pdMS_TO_TICKS(SEND_TIMEOUT_MS)) == pdTRUE ? ESP_OK
                                                                            : ESP_ERR_TIMEOUT;
}

static void on_power_key_up(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    const aka_event_pwr_key_t *key = data;
    const aka_input_msg_t msg = {.type = AKA_INPUT_MSG_PWR_KEY_UP, .value = key->hold_ms};
    const esp_err_t err = aka_input_send(&msg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "push lost rc=%s", esp_err_to_name(err));
    }
}

static void input_task(void *arg)
{
    (void)arg;
    aka_input_t input = aka_input_engine_init(boot_levels, aka_input_hw_now_ms());
    for (;;) {
        const uint32_t wait_ms = aka_input_engine_wait_ms(&input, aka_input_hw_now_ms());
        aka_input_msg_t msg;
        if (xQueueReceive(queue, &msg, pdMS_TO_TICKS(wait_ms)) == pdTRUE) {
            input = aka_input_engine_message(input, &msg);
        }
        input = aka_input_engine_tick(input, aka_input_hw_now_ms());
    }
}

// One missing part must not take the other controls with it: each failure is
// logged, and the first one is the module's result.
static esp_err_t first_error(esp_err_t result, esp_err_t err, const char *what)
{
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "%s rc=%s", what, esp_err_to_name(err));
    }
    return result == ESP_OK ? err : result;
}

static esp_err_t input_init(void)
{
    queue = xQueueCreate(QUEUE_LENGTH, sizeof(aka_input_msg_t));
    if (queue == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t result = first_error(ESP_OK, aka_input_hw_keys_init(), "keys");
    const esp_err_t encoder = aka_input_hw_encoder_init();
    result = first_error(result, encoder, "encoder pins");
    if (encoder == ESP_OK) {
        boot_levels = aka_input_hw_encoder_levels();
        result = first_error(result, aka_input_hw_encoder_watch(queue), "encoder interrupt");
    }
    if (xTaskCreatePinnedToCore(input_task, "input", TASK_STACK_BYTES, NULL, TASK_PRIORITY, NULL,
                                TASK_CORE)
        != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    const esp_err_t push = esp_event_handler_register(AKA_EVENT, AKA_EVENT_PWR_KEY_UP,
                                                      on_power_key_up, NULL);
    return first_error(result, push, "push handler");
}

AKA_MODULE(input, input_init, DRIVER_PRIORITY);

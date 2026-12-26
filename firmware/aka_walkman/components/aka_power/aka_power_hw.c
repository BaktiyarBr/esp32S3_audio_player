// Power key and KILL pins, the gauge on the I2C bus and event posting.
#include "aka_i2c.h"
#include "aka_power_hw.h"
#include "board_pins.h"
#include "driver/gpio.h"
#include "esp_event.h"
#include "esp_log.h"

// One register read takes about 0.15 ms. The driver applies the timeout to each
// wait of a transfer, of which there can be two, and a stuck gauge must not hold
// the bus for 5 ms.
#define GAUGE_TIMEOUT_MS 2
#define EVENT_POST_TIMEOUT_MS 100
// Lets the last log lines leave the UART before the power goes.
#define CUT_LOG_DRAIN_MS 100

static const char *TAG = "power";

static i2c_master_bus_handle_t bus;
static i2c_master_dev_handle_t gauge;
static bool gauge_answered = true;

static void IRAM_ATTR on_key_edge(void *arg)
{
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR((TaskHandle_t)arg, &woken);
    portYIELD_FROM_ISR(woken);
}

esp_err_t aka_power_hw_key_init(void)
{
    const gpio_config_t config = {
        .pin_bit_mask = 1ULL << PIN_PWR_INT,
        .mode = GPIO_MODE_INPUT, // R48 pulls it up
    };
    return gpio_config(&config);
}

esp_err_t aka_power_hw_key_watch(TaskHandle_t task)
{
    esp_err_t err = gpio_install_isr_service(0);
    // Another component may have installed the shared service already.
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }
    err = gpio_set_intr_type(PIN_PWR_INT, GPIO_INTR_ANYEDGE);
    if (err != ESP_OK) {
        return err;
    }
    return gpio_isr_handler_add(PIN_PWR_INT, on_key_edge, task);
}

bool aka_power_hw_key_low(void)
{
    return gpio_get_level(PIN_PWR_INT) == 0;
}

esp_err_t aka_power_hw_gauge_init(void)
{
    bus = aka_i2c_bus();
    if (bus == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    const i2c_device_config_t config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = AKA_POWER_GAUGE_ADDRESS,
        .scl_speed_hz = AKA_I2C_HZ,
    };
    return i2c_master_bus_add_device(bus, &config, &gauge);
}

static esp_err_t transfer(uint8_t reg, uint8_t out[2])
{
    return i2c_master_transmit_receive(gauge, &reg, sizeof(reg), out, 2, GAUGE_TIMEOUT_MS);
}

esp_err_t aka_power_hw_gauge_read(void *context, uint8_t reg, uint8_t out[2])
{
    (void)context;
    if (gauge == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    // A silent gauge is probed first, because a NACKed transfer logs an error
    // every time.
    if (!gauge_answered &&
        i2c_master_probe(bus, AKA_POWER_GAUGE_ADDRESS, GAUGE_TIMEOUT_MS) == ESP_ERR_NOT_FOUND) {
        return ESP_ERR_NOT_FOUND;
    }
    // A busy bus can fail one transfer. The retry also frees a stuck bus: after
    // a timeout the driver clears it at the start of the next transfer. No probe
    // may come between the two, because it drops the driver's timeout mark.
    esp_err_t err = transfer(reg, out);
    if (err != ESP_OK) {
        err = transfer(reg, out);
    }
    if (err != ESP_OK && gauge_answered) {
        ESP_LOGW(TAG, "gauge read reg=0x%02x rc=%s", reg, esp_err_to_name(err));
    }
    gauge_answered = err == ESP_OK;
    return err;
}

void aka_power_port_post(aka_event_id_t id, const void *payload, size_t size)
{
    const esp_err_t err = esp_event_post(AKA_EVENT, id, payload, size,
                                         pdMS_TO_TICKS(EVENT_POST_TIMEOUT_MS));
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "event %d rc=%s", (int)id, esp_err_to_name(err));
    }
}

esp_err_t aka_power_port_cut(void)
{
    vTaskDelay(pdMS_TO_TICKS(CUT_LOG_DRAIN_MS));
    // The level is set first, so the pin is low from the moment it drives.
    esp_err_t err = gpio_set_level(PIN_KILL, 0);
    if (err != ESP_OK) {
        return err;
    }
    const gpio_config_t config = {
        .pin_bit_mask = 1ULL << PIN_KILL,
        .mode = GPIO_MODE_OUTPUT_OD,
    };
    return gpio_config(&config);
}

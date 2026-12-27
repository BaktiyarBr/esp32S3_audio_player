// Light sleep. The chip is put to sleep by hand, not by tickless idle: then only
// this file decides when, and no other task's timing changes while awake.
//
// The FreeRTOS tick stands still during the sleep, so tick timeouts of other
// tasks stretch; esp_timer keeps real time. The power task is woken now and then
// so that the gauge is still read every few seconds.
//
// UART wake-up: the console's first bytes are lost, the chip then stays awake
// (aka_pm_task.c). A reset from the serial port (flashing) works at any time,
// it is the EN pin.
#include <stdlib.h>

#include "../aka_input/aka_input_priv.h"
#include "aka_pm_board.h"
#include "board_pins.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "driver/uart_wakeup.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#define SAMPLE_PERIOD_US 200000
#define SAMPLE_GAP_US 1000 // between the two reads of a key ladder
#define AWAKE_MS 2         // for the other tasks between two sleeps
#define GAUGE_EVERY_US 5000000
#define GAUGE_AWAKE_MS 20
#define UART_WAKE_EDGES 3
#define US_PER_MS 1000

static const char *TAG = "pm";

typedef struct {
    gpio_num_t pin;
    gpio_int_type_t edge; // what its owner uses; DISABLE: polled
} wake_pin_t;

static const wake_pin_t WAKE_PINS[] = {
    {PIN_PWR_INT, GPIO_INTR_ANYEDGE},
    {PIN_BOOT_KEY, GPIO_INTR_DISABLE},
    {PIN_ENC_A, GPIO_INTR_ANYEDGE},
    {PIN_ENC_B, GPIO_INTR_ANYEDGE},
};
#define WAKE_PIN_COUNT (sizeof(WAKE_PINS) / sizeof(WAKE_PINS[0]))

// ESP-IDF isolates every pin during sleep unless told not to. These keep their
// state: the DAC's reset and rail stay low, the backlight stays off and the
// cards and chips on the other pins see no noise. PIN_KILL is not listed: it is
// never driven.
static const gpio_num_t KEPT_PINS[] = {
    PIN_BOOT_KEY, PIN_PWR_INT,  PIN_ENC_A,    PIN_ENC_B,     PIN_KEYS_12_ADC, PIN_KEYS_34_ADC,
    PIN_RAIL_1V8, PIN_DAC_RST,  PIN_I2C_SDA,  PIN_I2C_SCL,   PIN_I2S_DOUT,    PIN_I2S_BCLK,
    PIN_I2S_LRCK, PIN_LCD_RST,  PIN_LCD_CE,   PIN_LCD_DC,    PIN_LCD_DIN,     PIN_LCD_CLK,
    PIN_LCD_BL,   PIN_SD_CLK,   PIN_SD_CMD,   PIN_SD_D0,     PIN_SD_D1,       PIN_SD_D2,
    PIN_SD_D3,
};

static void note(esp_err_t err, const char *what)
{
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "%s rc=%s", what, esp_err_to_name(err));
    }
}

void aka_pm_sleep_setup(void)
{
    for (size_t i = 0; i < sizeof(KEPT_PINS) / sizeof(KEPT_PINS[0]); i++) {
        note(gpio_sleep_sel_dis(KEPT_PINS[i]), "keep pin");
    }
    const uart_wakeup_cfg_t uart = {.wakeup_mode = UART_WK_MODE_ACTIVE_THRESH,
                                    .rx_edge_threshold = UART_WAKE_EDGES};
    note(uart_wakeup_setup(CONFIG_ESP_CONSOLE_UART_NUM, &uart), "uart wake");
}

bool aka_pm_controls_held(void)
{
    return gpio_get_level(PIN_PWR_INT) == 0 || gpio_get_level(PIN_BOOT_KEY) == 0;
}

static int encoder_levels(void)
{
    return gpio_get_level(PIN_ENC_A) << 1 | gpio_get_level(PIN_ENC_B);
}

// Two reads that agree that a key is down, so that noise does not wake.
static bool ladder_down(int ladder)
{
    for (int i = 0; i < 2; i++) {
        int permille = 0;
        if (aka_input_port_ladder_read(ladder, &permille) != ESP_OK ||
            aka_input_ladder_decode(permille) == 0) {
            return false;
        }
        if (i == 0) {
            esp_rom_delay_us(SAMPLE_GAP_US);
        }
    }
    return true;
}

static bool any_control(int encoder_before)
{
    return aka_pm_controls_held() || encoder_levels() != encoder_before || ladder_down(0) ||
           ladder_down(1);
}

// Wake-up is by level: the one the pin does not have now. The pin's interrupt
// is off meanwhile, or the level would fire it again and again.
static void arm_pins(void)
{
    for (size_t i = 0; i < WAKE_PIN_COUNT; i++) {
        const gpio_num_t pin = WAKE_PINS[i].pin;
        note(gpio_intr_disable(pin), "intr off");
        note(gpio_wakeup_enable(pin, gpio_get_level(pin) ? GPIO_INTR_LOW_LEVEL
                                                         : GPIO_INTR_HIGH_LEVEL),
             "gpio wake");
    }
}

static void disarm_pins(void)
{
    for (size_t i = 0; i < WAKE_PIN_COUNT; i++) {
        const gpio_num_t pin = WAKE_PINS[i].pin;
        note(gpio_wakeup_disable(pin), "gpio wake off");
        note(gpio_set_intr_type(pin, WAKE_PINS[i].edge), "intr type");
        if (WAKE_PINS[i].edge != GPIO_INTR_DISABLE) {
            note(gpio_intr_enable(pin), "intr on");
        }
    }
}

static void wake_task(const char *name)
{
    const TaskHandle_t task = xTaskGetHandle(name);
    if (task != NULL) {
        xTaskNotifyGive(task);
    }
}

// What the sleeps of one run were refused with.
typedef struct {
    uint32_t count;
    esp_err_t last;
} rejected_t;

static aka_pm_wake_t sleep_once(int encoder_before, uint32_t *cycles, rejected_t *rejected)
{
    arm_pins();
    const esp_err_t err = esp_light_sleep_start();
    if (err == ESP_OK) {
        (*cycles)++;
    } else {
        rejected->count++;
        rejected->last = err;
    }
    const uint32_t causes = err == ESP_OK ? esp_sleep_get_wakeup_causes() : 0;
    disarm_pins();
    if (causes & (1u << ESP_SLEEP_WAKEUP_UART)) {
        return AKA_PM_WOKE_UART;
    }
    const bool pin = (causes & (1u << ESP_SLEEP_WAKEUP_GPIO)) != 0;
    return pin || any_control(encoder_before) ? AKA_PM_WOKE_INPUT : AKA_PM_WOKE_NOT;
}

static aka_pm_wake_t sleep_loop(bool (*keep_sleeping)(void), uint32_t *cycles,
                                rejected_t *rejected)
{
    const int encoder_before = encoder_levels();
    int64_t gauge_at = esp_timer_get_time() + GAUGE_EVERY_US;
    while (keep_sleeping()) {
        const aka_pm_wake_t wake = sleep_once(encoder_before, cycles, rejected);
        if (wake != AKA_PM_WOKE_NOT) {
            return wake;
        }
        TickType_t awake = pdMS_TO_TICKS(AWAKE_MS);
        if (esp_timer_get_time() >= gauge_at) {
            gauge_at = esp_timer_get_time() + GAUGE_EVERY_US;
            wake_task("power");
            awake = pdMS_TO_TICKS(GAUGE_AWAKE_MS);
        }
        vTaskDelay(awake);
    }
    return AKA_PM_WOKE_NOT;
}

aka_pm_wake_t aka_pm_sleep_run(bool (*keep_sleeping)(void), uint32_t *cycles)
{
    esp_err_t err = esp_sleep_enable_timer_wakeup(SAMPLE_PERIOD_US);
    if (err == ESP_OK) {
        err = esp_sleep_enable_gpio_wakeup();
    }
    if (err == ESP_OK) {
        err = esp_sleep_enable_uart_wakeup(CONFIG_ESP_CONSOLE_UART_NUM);
    }
    aka_pm_wake_t wake = AKA_PM_WOKE_NOT;
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "light sleep");
        rejected_t rejected = {0};
        wake = sleep_loop(keep_sleeping, cycles, &rejected);
        // Once per run: a refusal can repeat every few milliseconds.
        if (rejected.count > 0) {
            ESP_LOGW(TAG, "sleep refused %u times, last rc=%s", (unsigned)rejected.count,
                     esp_err_to_name(rejected.last));
        }
    } else {
        ESP_LOGE(TAG, "wake source rc=%s", esp_err_to_name(err));
    }
    note(esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL), "wake sources off");
    // The knob's push woke it: the power task saw no edge and has to look, or
    // holding it would not switch off.
    wake_task("power");
    return wake;
}

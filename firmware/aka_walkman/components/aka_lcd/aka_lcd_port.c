// The display on the board: SPI2 with DMA, two GPIOs and one LEDC channel.
#include <stdio.h>
#include <string.h>
#include <sys/lock.h>

#include "aka_lcd_port.h"
#include "aka_lcd_priv.h"
#include "aka_module.h"
#include "board_pins.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "driver/uart.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#define LCD_SPI_HOST SPI2_HOST
#define LCD_SPI_HZ (2 * 1000 * 1000) // as lcd5110.h; the PCD8544 takes up to 4 MHz
#define LCD_SPI_MODE 0
#define LCD_RESET_MS 10

// Room left in the console's transmit buffer for log lines while a dump is
// queued, and how long to wait for it.
#define CONSOLE_LOG_HEADROOM_BYTES 2048
#define CONSOLE_ROOM_WAIT_MS 2000

#define BL_MODE LEDC_LOW_SPEED_MODE
#define BL_TIMER LEDC_TIMER_0
#define BL_CHANNEL LEDC_CHANNEL_0
#define BL_PWM_HZ 5000

// Drivers start after the core modules.
#define LCD_MODULE_PRIORITY 110

static const char *TAG = "lcd";

static spi_device_handle_t device;
static _lock_t lock;
// Transfers come from here: DMA needs internal, word aligned memory.
static DMA_ATTR uint8_t transfer[AKA_LCD_FB_BYTES];

static esp_err_t logged(esp_err_t err, const char *what)
{
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "%s rc=%s", what, esp_err_to_name(err));
    }
    return err;
}

static esp_err_t pins_init(void)
{
    const gpio_config_t config = {
        .pin_bit_mask = (1ULL << PIN_LCD_DC) | (1ULL << PIN_LCD_RST),
        .mode = GPIO_MODE_OUTPUT,
    };
    return logged(gpio_config(&config), "gpio");
}

static esp_err_t spi_init(void)
{
    const spi_bus_config_t bus = {
        .mosi_io_num = PIN_LCD_DIN,
        .miso_io_num = -1,
        .sclk_io_num = PIN_LCD_CLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = AKA_LCD_FB_BYTES,
    };
    esp_err_t err = logged(spi_bus_initialize(LCD_SPI_HOST, &bus, SPI_DMA_CH_AUTO), "spi bus");
    if (err != ESP_OK) {
        return err;
    }
    const spi_device_interface_config_t config = {
        .mode = LCD_SPI_MODE,
        .clock_speed_hz = LCD_SPI_HZ,
        .spics_io_num = PIN_LCD_CE,
        .queue_size = 1,
    };
    return logged(spi_bus_add_device(LCD_SPI_HOST, &config, &device), "spi device");
}

static esp_err_t backlight_init(void)
{
    const ledc_timer_config_t timer = {
        .speed_mode = BL_MODE,
        .duty_resolution = AKA_LCD_BL_DUTY_BITS,
        .timer_num = BL_TIMER,
        .freq_hz = BL_PWM_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    esp_err_t err = logged(ledc_timer_config(&timer), "backlight timer");
    if (err != ESP_OK) {
        return err;
    }
    const ledc_channel_config_t channel = {
        .gpio_num = PIN_LCD_BL,
        .speed_mode = BL_MODE,
        .channel = BL_CHANNEL,
        .timer_sel = BL_TIMER,
        .duty = AKA_LCD_BL_DUTY_MAX, // high: off until the screen is cleared
    };
    return logged(ledc_channel_config(&channel), "backlight channel");
}

static esp_err_t reset_display(void)
{
    esp_err_t err = logged(gpio_set_level(PIN_LCD_RST, 0), "reset low");
    if (err != ESP_OK) {
        return err;
    }
    vTaskDelay(pdMS_TO_TICKS(LCD_RESET_MS));
    return logged(gpio_set_level(PIN_LCD_RST, 1), "reset high");
}

esp_err_t aka_lcd_port_init(void)
{
    esp_err_t err = pins_init();
    if (err == ESP_OK) {
        err = spi_init();
    }
    if (err == ESP_OK) {
        err = backlight_init();
    }
    if (err == ESP_OK) {
        err = reset_display();
    }
    return err;
}

esp_err_t aka_lcd_port_send(bool is_data, const uint8_t *bytes, size_t size)
{
    if (size == 0 || size > sizeof(transfer)) {
        return ESP_ERR_INVALID_SIZE;
    }
    esp_err_t err = gpio_set_level(PIN_LCD_DC, is_data);
    if (err != ESP_OK) {
        return err;
    }
    memcpy(transfer, bytes, size);
    spi_transaction_t transaction = {.length = size * 8, .tx_buffer = transfer};
    return spi_device_transmit(device, &transaction);
}

esp_err_t aka_lcd_port_set_backlight_duty(uint32_t duty)
{
    esp_err_t err = ledc_set_duty(BL_MODE, BL_CHANNEL, duty);
    return err != ESP_OK ? err : ledc_update_duty(BL_MODE, BL_CHANNEL);
}

// uart_write_bytes() keeps the UART's own lock until everything is queued, and
// log calls wait for that lock. So wait for room first, without it. Gives up
// after a while and writes anyway.
static void wait_for_console_room(size_t size)
{
    const TickType_t start = xTaskGetTickCount();
    size_t room = 0;
    while (uart_get_tx_buffer_free_size(CONFIG_ESP_CONSOLE_UART_NUM, &room) == ESP_OK
           && room < size + CONSOLE_LOG_HEADROOM_BYTES
           && xTaskGetTickCount() - start < pdMS_TO_TICKS(CONSOLE_ROOM_WAIT_MS)) {
        vTaskDelay(1);
    }
}

esp_err_t aka_lcd_port_console_write(const char *text, size_t size)
{
    if (!uart_is_driver_installed(CONFIG_ESP_CONSOLE_UART_NUM)) {
        return ESP_ERR_INVALID_STATE;
    }
    fflush(stdout);
    wait_for_console_room(size);
    int written = uart_write_bytes(CONFIG_ESP_CONSOLE_UART_NUM, text, size);
    return written == (int)size ? ESP_OK : ESP_FAIL;
}

int64_t aka_lcd_port_now_us(void)
{
    return esp_timer_get_time();
}

void aka_lcd_port_lock(void)
{
    _lock_acquire(&lock);
}

void aka_lcd_port_unlock(void)
{
    _lock_release(&lock);
}

AKA_MODULE(lcd, aka_lcd_start, LCD_MODULE_PRIORITY);

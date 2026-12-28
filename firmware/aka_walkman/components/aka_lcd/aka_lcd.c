// The driver's framebuffer, the PCD8544 commands and the dirty-rectangle flush.
// Plain C: the hardware is behind aka_lcd_port.h.
#include <string.h>

#include "aka_lcd_port.h"
#include "aka_lcd_priv.h"
#include "esp_log.h"

// PCD8544 commands. The address and display commands belong to the basic set.
#define CMD_EXTENDED_SET 0x21
#define CMD_BASIC_SET 0x20
#define CMD_SET_VOP 0x80       // extended: contrast
#define CMD_TEMPERATURE 0x04   // extended: coefficient 0
#define CMD_BIAS 0x14          // extended: 1:48
#define CMD_DISPLAY_NORMAL 0x0C
#define CMD_SET_BANK 0x40
#define CMD_SET_COLUMN 0x80

#define SPI_ERROR_LOG_PERIOD_US 1000000

static const char *TAG = "lcd";

// All of this is guarded by aka_lcd_port_lock().
static aka_lcd_fb_t frame;
static aka_lcd_fb_t shown;  // what the display holds
static bool shown_valid;    // false until then, and after a failed transfer
static bool ready;          // the port is set up
static bool spi_error_logged;
static int64_t spi_error_logged_at_us;
static esp_err_t spi_error_to_log; // ESP_OK: none

typedef struct {
    int first_bank;
    int last_bank;
    int first_column;
    int last_column;
} dirty_t;

// Called with the lock held: only picks the error. unlock_and_report() logs it.
static void note_spi_error(esp_err_t err)
{
    const int64_t now = aka_lcd_port_now_us();
    if (spi_error_logged && now - spi_error_logged_at_us < SPI_ERROR_LOG_PERIOD_US) {
        return;
    }
    spi_error_logged = true;
    spi_error_logged_at_us = now;
    spi_error_to_log = err;
}

// A log call can wait for the serial port: never do that with the lock held.
static void unlock_and_report(void)
{
    const esp_err_t err = spi_error_to_log;
    spi_error_to_log = ESP_OK;
    aka_lcd_port_unlock();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "spi error rc=%s", esp_err_to_name(err));
    }
}

static esp_err_t send(bool is_data, const uint8_t *bytes, size_t size)
{
    esp_err_t err = aka_lcd_port_send(is_data, bytes, size);
    if (err != ESP_OK) {
        note_spi_error(err);
    }
    return err;
}

// The smallest rectangle of banks and columns that holds every change.
static bool find_dirty(dirty_t *dirty)
{
    if (!shown_valid) {
        *dirty = (dirty_t){0, AKA_LCD_BANKS - 1, 0, AKA_LCD_WIDTH - 1};
        return true;
    }
    *dirty = (dirty_t){AKA_LCD_BANKS, -1, AKA_LCD_WIDTH, -1};
    for (int i = 0; i < AKA_LCD_FB_BYTES; i++) {
        if (frame.bytes[i] == shown.bytes[i]) {
            continue;
        }
        const int bank = i / AKA_LCD_WIDTH;
        const int column = i % AKA_LCD_WIDTH;
        dirty->first_bank = bank < dirty->first_bank ? bank : dirty->first_bank;
        dirty->last_bank = bank > dirty->last_bank ? bank : dirty->last_bank;
        dirty->first_column = column < dirty->first_column ? column : dirty->first_column;
        dirty->last_column = column > dirty->last_column ? column : dirty->last_column;
    }
    return dirty->last_bank >= 0;
}

static esp_err_t send_bank(int bank, int column, size_t width)
{
    const uint8_t address[] = {(uint8_t)(CMD_SET_BANK | bank), (uint8_t)(CMD_SET_COLUMN | column)};
    esp_err_t err = send(false, address, sizeof(address));
    if (err != ESP_OK) {
        return err;
    }
    return send(true, &frame.bytes[bank * AKA_LCD_WIDTH + column], width);
}

static esp_err_t flush_locked(size_t *sent_bytes)
{
    *sent_bytes = 0;
    if (!ready) {
        return ESP_ERR_INVALID_STATE;
    }
    dirty_t dirty;
    if (!find_dirty(&dirty)) {
        return ESP_OK;
    }
    const size_t width = (size_t)(dirty.last_column - dirty.first_column + 1);
    for (int bank = dirty.first_bank; bank <= dirty.last_bank; bank++) {
        esp_err_t err = send_bank(bank, dirty.first_column, width);
        if (err != ESP_OK) {
            shown_valid = false; // send everything next time
            return err;
        }
        const size_t offset = (size_t)(bank * AKA_LCD_WIDTH + dirty.first_column);
        memcpy(&shown.bytes[offset], &frame.bytes[offset], width);
        *sent_bytes += width;
    }
    shown_valid = true;
    return ESP_OK;
}

static esp_err_t send_setup(int contrast)
{
    const uint8_t commands[] = {CMD_EXTENDED_SET, (uint8_t)(CMD_SET_VOP | contrast),
                                CMD_TEMPERATURE,  CMD_BIAS,
                                CMD_BASIC_SET,    CMD_DISPLAY_NORMAL};
    return send(false, commands, sizeof(commands));
}

esp_err_t aka_lcd_start(void)
{
    esp_err_t err = aka_lcd_port_init();
    if (err != ESP_OK) {
        return err; // logged by the port
    }
    size_t sent = 0;
    aka_lcd_port_lock();
    ready = true;
    shown_valid = false; // the display's memory is undefined after a reset
    aka_fb_clear(&frame);
    err = send_setup(AKA_LCD_CONTRAST_DEFAULT);
    if (err == ESP_OK) {
        err = flush_locked(&sent);
    }
    unlock_and_report();
    esp_err_t light = aka_lcd_set_backlight(AKA_LCD_BACKLIGHT_DEFAULT);
    return err != ESP_OK ? err : light;
}

esp_err_t aka_lcd_flush_counted(size_t *sent_bytes)
{
    aka_lcd_port_lock();
    esp_err_t err = flush_locked(sent_bytes);
    unlock_and_report();
    return err;
}

esp_err_t aka_lcd_flush(void)
{
    size_t sent = 0;
    return aka_lcd_flush_counted(&sent);
}

esp_err_t aka_lcd_set_contrast(int contrast)
{
    if (contrast < 0 || contrast > AKA_LCD_CONTRAST_MAX) {
        return ESP_ERR_INVALID_ARG;
    }
    const uint8_t commands[] = {CMD_EXTENDED_SET, (uint8_t)(CMD_SET_VOP | contrast), CMD_BASIC_SET};
    aka_lcd_port_lock();
    esp_err_t err = ready ? send(false, commands, sizeof(commands)) : ESP_ERR_INVALID_STATE;
    unlock_and_report();
    return err;
}

esp_err_t aka_lcd_set_backlight(int percent)
{
    if (percent < 0 || percent > AKA_LCD_BACKLIGHT_MAX) {
        return ESP_ERR_INVALID_ARG;
    }
    // The pin is inverted on this board: high turns the light off.
    const uint32_t lit = (uint32_t)percent * AKA_LCD_BL_DUTY_MAX / AKA_LCD_BACKLIGHT_MAX;
    aka_lcd_port_lock();
    esp_err_t err = ready ? aka_lcd_port_set_backlight_duty(AKA_LCD_BL_DUTY_MAX - lit)
                          : ESP_ERR_INVALID_STATE;
    aka_lcd_port_unlock();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "backlight rc=%s", esp_err_to_name(err));
    }
    return err;
}

void aka_lcd_snapshot(aka_lcd_fb_t *copy)
{
    aka_lcd_port_lock();
    *copy = frame;
    aka_lcd_port_unlock();
}

aka_lcd_fb_t *aka_lcd_frame_lock(void)
{
    aka_lcd_port_lock();
    return &frame;
}

void aka_lcd_frame_unlock(void)
{
    aka_lcd_port_unlock();
}

void aka_lcd_clear(void)
{
    aka_lcd_port_lock();
    aka_fb_clear(&frame);
    aka_lcd_port_unlock();
}

void aka_lcd_pixel(int x, int y, bool on)
{
    aka_lcd_port_lock();
    aka_fb_pixel(&frame, x, y, on);
    aka_lcd_port_unlock();
}

void aka_lcd_line(int x0, int y0, int x1, int y1, bool on)
{
    aka_lcd_port_lock();
    aka_fb_line(&frame, x0, y0, x1, y1, on);
    aka_lcd_port_unlock();
}

void aka_lcd_rect(int x, int y, int width, int height, aka_lcd_fill_t fill, bool on)
{
    aka_lcd_port_lock();
    aka_fb_rect(&frame, x, y, width, height, fill, on);
    aka_lcd_port_unlock();
}

void aka_lcd_invert_rect(int x, int y, int width, int height)
{
    aka_lcd_port_lock();
    aka_fb_invert_rect(&frame, x, y, width, height);
    aka_lcd_port_unlock();
}

void aka_lcd_bitmap(int x, int y, int width, int height, const uint8_t *bits)
{
    aka_lcd_port_lock();
    aka_fb_bitmap(&frame, x, y, width, height, bits);
    aka_lcd_port_unlock();
}

void aka_lcd_text(int x, int y, aka_lcd_font_t font, const char *text)
{
    aka_lcd_port_lock();
    aka_fb_text(&frame, x, y, font, text);
    aka_lcd_port_unlock();
}

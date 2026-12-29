// The `lcd` console command.
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "aka_console.h"
#include "aka_lcd_port.h"
#include "aka_lcd_priv.h"
#include "esp_log.h"

#define COLUMNS_6X8 14
#define ROWS_6X8 6
#define US_PER_MS 1000

// The rows of a dump end in a bare LF, so that each is exactly 84 characters.
#define DUMP_BEGIN "lcd: dump begin\r\n"
#define DUMP_END "lcd: dump end\r\n"
#define DUMP_ROW_BYTES (AKA_LCD_WIDTH + 1)
#define DUMP_BYTES \
    (sizeof(DUMP_BEGIN) - 1 + AKA_LCD_HEIGHT * DUMP_ROW_BYTES + sizeof(DUMP_END) - 1)

static const char *TAG = "lcd";

typedef struct {
    const char *name;
    int argc; // with "lcd" and the name
    esp_err_t (*run)(char **argv);
    const char *usage;
} subcommand_t;

static esp_err_t parse_number(const char *text, const char *what, int min, int max, int *value)
{
    char *end = NULL;
    errno = 0;
    long number = strtol(text, &end, 10);
    if (end == text || *end != '\0' || errno != 0 || number < min || number > max) {
        return aka_console_fail("%s must be %d..%d", what, min, max);
    }
    *value = (int)number;
    return ESP_OK;
}

static esp_err_t failed(const char *what, esp_err_t err)
{
    if (err == ESP_OK) {
        return ESP_OK;
    }
    return aka_console_fail("%s failed: %s", what, esp_err_to_name(err));
}

// Border, both fonts, an inverted bar, a line, a filled box and a picture.
static esp_err_t run_test(char **argv)
{
    (void)argv;
    static const uint8_t note[] = {0x1F, 0x11, 0x11, 0x11, 0x11, 0x33, 0x77, 0x22};
    aka_lcd_clear();
    aka_lcd_rect(0, 0, AKA_LCD_WIDTH, AKA_LCD_HEIGHT, AKA_LCD_OUTLINE, true);
    aka_lcd_text(3, 2, AKA_LCD_FONT_6X8, "aka_walkman");
    aka_lcd_invert_rect(1, 1, AKA_LCD_WIDTH - 2, 9);
    aka_lcd_text(3, 12, AKA_LCD_FONT_4X6, "abcdefghij 0123456789");
    aka_lcd_text(3, 19, AKA_LCD_FONT_6X8, "ÄÉñöß ЖЩюя");
    aka_lcd_rect(4, 31, 20, 13, AKA_LCD_FILLED, true);
    aka_lcd_line(28, 44, 66, 30, true);
    aka_lcd_bitmap(70, 33, 8, sizeof(note), note);
    return ESP_OK;
}

static esp_err_t run_text(char **argv)
{
    int column = 0;
    int row = 0;
    esp_err_t err = parse_number(argv[2], "col", 0, COLUMNS_6X8 - 1, &column);
    if (err == ESP_OK) {
        err = parse_number(argv[3], "row", 0, ROWS_6X8 - 1, &row);
    }
    if (err == ESP_OK) {
        aka_lcd_text(column * 6, row * 8, AKA_LCD_FONT_6X8, argv[4]);
    }
    return err;
}

static esp_err_t run_clear(char **argv)
{
    (void)argv;
    aka_lcd_clear();
    return ESP_OK;
}

static esp_err_t run_flush(char **argv)
{
    (void)argv;
    size_t sent = 0;
    const int64_t start = aka_lcd_port_now_us();
    esp_err_t err = aka_lcd_flush_counted(&sent);
    const int64_t took_us = aka_lcd_port_now_us() - start;
    if (err != ESP_OK) {
        return failed("flush", err);
    }
    // Rounded up, so that a slow flush cannot look fast enough.
    ESP_LOGI(TAG, "flush bytes=%u ms=%u", (unsigned)sent,
             (unsigned)((took_us + US_PER_MS - 1) / US_PER_MS));
    return ESP_OK;
}

static void format_dump(const aka_lcd_fb_t *fb, char *text)
{
    memcpy(text, DUMP_BEGIN, sizeof(DUMP_BEGIN) - 1);
    char *row = text + sizeof(DUMP_BEGIN) - 1;
    for (int y = 0; y < AKA_LCD_HEIGHT; y++, row += DUMP_ROW_BYTES) {
        aka_lcd_dump_row(fb, y, row);
        row[AKA_LCD_WIDTH] = '\n';
    }
    memcpy(row, DUMP_END, sizeof(DUMP_END) - 1);
}

// The whole dump goes out in one write: no log line can land inside it.
static esp_err_t run_dump(char **argv)
{
    (void)argv;
    char *text = malloc(DUMP_BYTES);
    if (text == NULL) {
        return aka_console_fail("no memory");
    }
    aka_lcd_fb_t copy;
    aka_lcd_snapshot(&copy);
    format_dump(&copy, text);
    esp_err_t err = aka_lcd_port_console_write(text, DUMP_BYTES);
    free(text);
    return failed("dump", err);
}

static esp_err_t run_backlight(char **argv)
{
    int percent = 0;
    esp_err_t err = parse_number(argv[2], "brightness", 0, AKA_LCD_BACKLIGHT_MAX, &percent);
    return err != ESP_OK ? err : failed("backlight", aka_lcd_set_backlight(percent));
}

static esp_err_t run_contrast(char **argv)
{
    int contrast = 0;
    esp_err_t err = parse_number(argv[2], "contrast", 0, AKA_LCD_CONTRAST_MAX, &contrast);
    return err != ESP_OK ? err : failed("contrast", aka_lcd_set_contrast(contrast));
}

static const subcommand_t SUBCOMMANDS[] = {
    {"test", 2, run_test, "lcd test"},
    {"text", 5, run_text, "lcd text <col> <row> <string> (quote spaces)"},
    {"clear", 2, run_clear, "lcd clear"},
    {"flush", 2, run_flush, "lcd flush"},
    {"dump", 2, run_dump, "lcd dump"},
    {"bl", 3, run_backlight, "lcd bl <0-100>"},
    {"contrast", 3, run_contrast, "lcd contrast <0-127>"},
};

static esp_err_t cmd_lcd(int argc, char **argv)
{
    for (size_t i = 0; argc > 1 && i < sizeof(SUBCOMMANDS) / sizeof(SUBCOMMANDS[0]); i++) {
        const subcommand_t *sub = &SUBCOMMANDS[i];
        if (strcmp(argv[1], sub->name) != 0) {
            continue;
        }
        return argc == sub->argc ? sub->run(argv) : aka_console_fail("usage: %s", sub->usage);
    }
    return aka_console_fail("usage: lcd test|text|clear|flush|dump|bl|contrast");
}

AKA_CONSOLE_CMD(lcd, "display: test text clear flush dump bl contrast", cmd_lcd);

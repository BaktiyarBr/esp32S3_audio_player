#include <stdio.h>
#include <string.h>

#include "aka_lcd_port.h"
#include "fake_port.h"
#include "fake_ui.h"
#include "unity.h"

fake_ui_t fake_ui;

uint32_t aka_ui_port_now_ms(void)
{
    return fake_ui.now_ms;
}

void aka_ui_port_battery(int *percent, bool *charging)
{
    *percent = fake_ui.battery_percent;
    *charging = fake_ui.charging;
}

esp_err_t aka_ui_port_send(const aka_ui_msg_t *msg)
{
    if (fake_ui.queued >= FAKE_QUEUE_LENGTH) {
        return ESP_ERR_TIMEOUT;
    }
    fake_ui.queue[fake_ui.queued++] = *msg;
    return ESP_OK;
}

void fake_ui_pump(void)
{
    while (fake_ui.queued > 0) {
        const aka_ui_msg_t msg = fake_ui.queue[0];
        fake_ui.queued--;
        memmove(&fake_ui.queue[0], &fake_ui.queue[1],
                (size_t)fake_ui.queued * sizeof(fake_ui.queue[0]));
        fake_ui.ui = aka_ui_core_message(fake_ui.ui, &msg);
        fake_ui.ui = aka_ui_core_tick(fake_ui.ui);
    }
    fake_ui.ui = aka_ui_core_tick(fake_ui.ui);
}

esp_err_t aka_ui_port_sync(void)
{
    fake_ui_pump();
    return ESP_OK;
}

void fake_ui_advance(uint32_t ms)
{
    const uint32_t end = fake_ui.now_ms + ms;
    fake_ui_pump();
    for (;;) {
        const uint32_t wait = aka_ui_core_wait_ms(&fake_ui.ui);
        if (wait > end - fake_ui.now_ms) {
            break;
        }
        fake_ui.now_ms += wait > 0 ? wait : 1;
        fake_ui_pump();
        if (fake_ui.now_ms >= end) {
            break;
        }
    }
    fake_ui.now_ms = end;
    fake_ui_pump();
}

void fake_ui_start(void)
{
    fake_port_reset();
    TEST_ASSERT_EQUAL(ESP_OK, aka_lcd_start());
    fake_ui = (fake_ui_t){.now_ms = 1000, .battery_percent = 76};
    fake_ui.ui = aka_ui_core_init(fake_ui.now_ms);
    fake_ui_pump();
}

void fake_ui_key(aka_key_id_t key, aka_key_action_t action, int value)
{
    const aka_ui_msg_t msg = {
        .type = AKA_UI_MSG_KEY,
        .key = {.key = key, .action = action, .value = (int16_t)value},
    };
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_port_send(&msg));
    fake_ui_pump();
}

void fake_ui_dump(char dump[FAKE_DUMP_BYTES])
{
    aka_lcd_fb_t fb;
    aka_lcd_snapshot(&fb);
    char *row = dump;
    for (int y = 0; y < AKA_LCD_HEIGHT; y++, row += AKA_LCD_WIDTH + 1) {
        aka_lcd_dump_row(&fb, y, row);
        row[AKA_LCD_WIDTH] = '\n';
    }
    *row = '\0';
}

int fake_ui_pixels(int x0, int y0, int x1, int y1)
{
    aka_lcd_fb_t fb;
    aka_lcd_snapshot(&fb);
    int count = 0;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            count += aka_fb_get(&fb, x, y) ? 1 : 0;
        }
    }
    return count;
}

void fake_ui_assert_golden(const char *name)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", AKA_GOLDEN_DIR, name);
    char actual[FAKE_DUMP_BYTES];
    fake_ui_dump(actual);

    char golden[FAKE_DUMP_BYTES + 1] = {0};
    FILE *file = fopen(path, "r");
    if (file != NULL) {
        const size_t size = fread(golden, 1, FAKE_DUMP_BYTES, file);
        golden[size] = '\0';
        fclose(file);
    }
    if (strcmp(golden, actual) != 0) {
        snprintf(path, sizeof(path), "%s.actual", name);
        FILE *out = fopen(path, "w");
        if (out != NULL) {
            fputs(actual, out);
            fclose(out);
        }
    }
    TEST_ASSERT_EQUAL_STRING_MESSAGE(golden, actual, name);
}

void fake_ui_assert_close(const char *name, int allowed)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", AKA_GOLDEN_DIR, name);
    char actual[FAKE_DUMP_BYTES];
    fake_ui_dump(actual);
    char golden[FAKE_DUMP_BYTES] = {0};
    FILE *file = fopen(path, "r");
    TEST_ASSERT_NOT_NULL_MESSAGE(file, path);
    const size_t size = fread(golden, 1, FAKE_DUMP_BYTES - 1, file);
    fclose(file);
    TEST_ASSERT_EQUAL_MESSAGE(FAKE_DUMP_BYTES - 1, size, name);

    int differ = 0;
    for (size_t i = 0; i < size; i++) {
        differ += golden[i] != actual[i];
    }
    if (differ > allowed) {
        const char *file_name = strrchr(name, '/') != NULL ? strrchr(name, '/') + 1 : name;
        snprintf(path, sizeof(path), "%s.actual", file_name);
        FILE *out = fopen(path, "w");
        if (out != NULL) {
            fputs(actual, out);
            fclose(out);
        }
    }
    char message[128];
    snprintf(message, sizeof(message), "%s: %d pixels differ", name, differ);
    TEST_ASSERT_TRUE_MESSAGE(differ <= allowed, message);
}

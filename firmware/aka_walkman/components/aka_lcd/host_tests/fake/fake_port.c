#include <string.h>
#include <time.h>
#include <unistd.h>

#include "fake_port.h"
#include "unity.h"

fake_port_t fake;

void fake_port_reset(void)
{
    const int64_t now_us = fake.now_us;
    memset(&fake, 0, sizeof(fake));
    fake.now_us = now_us;
}

size_t fake_port_data_bytes(void)
{
    size_t total = 0;
    for (int i = 0; i < fake.transfers && i < FAKE_LOG_TRANSFERS; i++) {
        total += fake.log[i].is_data ? fake.log[i].size : 0;
    }
    return total;
}

esp_err_t aka_lcd_port_init(void)
{
    return ESP_OK;
}

esp_err_t aka_lcd_port_send(bool is_data, const uint8_t *bytes, size_t size)
{
    TEST_ASSERT_TRUE_MESSAGE(fake.locked, "transfer without the driver's lock");
    TEST_ASSERT_TRUE(size > 0 && size <= sizeof(fake.log[0].bytes));
    if (fake.send_delay_us > 0) {
        usleep(fake.send_delay_us);
    }
    if (fake.transfers < FAKE_LOG_TRANSFERS) {
        fake_transfer_t *entry = &fake.log[fake.transfers];
        entry->is_data = is_data;
        entry->size = size;
        memcpy(entry->bytes, bytes, size);
    }
    fake.transfers++;
    return fake.send_result;
}

esp_err_t aka_lcd_port_set_backlight_duty(uint32_t duty)
{
    fake.bl_duty = duty;
    return ESP_OK;
}

esp_err_t aka_lcd_port_console_write(const char *text, size_t size)
{
    TEST_ASSERT_TRUE(fake.console_size + size <= FAKE_CONSOLE_BYTES);
    memcpy(fake.console + fake.console_size, text, size);
    fake.console_size += size;
    fake.console[fake.console_size] = '\0';
    return ESP_OK;
}

int64_t aka_lcd_port_now_us(void)
{
    return fake.now_us;
}

void aka_lcd_port_lock(void)
{
    TEST_ASSERT_FALSE_MESSAGE(fake.locked, "lock taken twice");
    fake.locked = true;
    fake.locks++;
}

void aka_lcd_port_unlock(void)
{
    TEST_ASSERT_TRUE_MESSAGE(fake.locked, "unlock without lock");
    fake.locked = false;
    fake.unlocks++;
}

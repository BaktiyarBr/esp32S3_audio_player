#include <stdio.h>
#include <string.h>

#include "aka_dsp.h"
#include "fake_np.h"
#include "unity.h"

fake_np_t fake_np;

void fake_np_reset(void)
{
    fake_np = (fake_np_t){
        .volume = 30,
        .power = {.soc_percent = 76, .state = AKA_CHARGE_DISCHARGING},
        .session = {.source = "local"},
        .bluetooth = true,
    };
    memset(fake_np.levels, AKA_BANDS_FULL, sizeof(fake_np.levels));
    aka_np_media_reset();
}

void fake_np_playing(const char *title, const char *format, uint32_t position_ms,
                     uint32_t duration_ms)
{
    fake_np.session = (aka_session_info_t){
        .source = "local",
        .state = AKA_SESSION_PLAYING,
        .position_ms = position_ms,
        .duration_ms = duration_ms,
    };
    snprintf(fake_np.session.title, sizeof(fake_np.session.title), "%s", title);
    snprintf(fake_np.session.format, sizeof(fake_np.session.format), "%s", format);
}

esp_err_t aka_session_info(aka_session_info_t *out)
{
    *out = fake_np.session;
    fake_np.pictures++;
    return ESP_OK;
}

esp_err_t aka_session_cmd(aka_session_cmd_t cmd, int32_t value)
{
    TEST_ASSERT_TRUE(fake_np.command_count < FAKE_NP_COMMANDS);
    fake_np.commands[fake_np.command_count] = cmd;
    fake_np.values[fake_np.command_count] = value;
    fake_np.command_count++;
    if (cmd == AKA_SESSION_CMD_VOLUME && fake_np.command_result == ESP_OK) {
        fake_np.volume = (int)value;
    }
    return fake_np.command_result;
}

int aka_dsp_volume(void)
{
    return fake_np.volume;
}

aka_power_status_t aka_power_status(void)
{
    return fake_np.power;
}

size_t aka_queue_length(void)
{
    return fake_np.queue_length;
}

esp_err_t aka_tags_read(const char *path, aka_tags_t *out)
{
    (void)path;
    TEST_ASSERT_EQUAL_MESSAGE(0, fake_np.locked, "the card is read with the lock held");
    fake_np.tags_reads++;
    *out = fake_np.tags_result == ESP_OK ? fake_np.tags : (aka_tags_t){0};
    void (*const during)(void) = fake_np.during_tags;
    fake_np.during_tags = NULL;
    if (during != NULL) {
        during();
    }
    return fake_np.tags_result;
}

esp_err_t aka_tags_cover(const char *path, const aka_tags_t *tags, aka_tags_cover_t *out)
{
    (void)path;
    (void)tags;
    fake_np.cover_reads++;
    *out = fake_np.cover;
    return ESP_OK;
}

void aka_np_port_lock(void)
{
    TEST_ASSERT_EQUAL(0, fake_np.locked);
    fake_np.locked++;
}

void aka_np_port_unlock(void)
{
    TEST_ASSERT_EQUAL(1, fake_np.locked);
    fake_np.locked--;
}

void aka_np_port_wake(void)
{
    fake_np.wakes++;
}

void aka_np_port_visible(bool visible)
{
    fake_np.visible = visible;
}

bool aka_np_port_bluetooth_on(void)
{
    return fake_np.bluetooth;
}

void aka_bands_listen(bool on)
{
    fake_np.listening = on;
}

void aka_bands_levels(uint8_t levels[AKA_BANDS_COUNT])
{
    if (fake_np.listening) {
        memcpy(levels, fake_np.levels, AKA_BANDS_COUNT);
    } else {
        memset(levels, 0, AKA_BANDS_COUNT);
    }
}

#include <stdio.h>
#include <string.h>

#include "fake_lyrics.h"
#include "unity.h"

fake_lyrics_t fake_lyrics;
size_t aka_test_psram_limit = SIZE_MAX;

void aka_lyrics_port_lock(void)
{
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, fake_lyrics.locked, "lock taken twice");
    fake_lyrics.locked++;
}

void aka_lyrics_port_unlock(void)
{
    fake_lyrics.locked--;
}

void aka_lyrics_port_wake(void)
{
    fake_lyrics.wakes++;
}

// Stands for the lyrics task running while the caller sleeps.
void aka_lyrics_port_sleep(uint32_t ms)
{
    fake_lyrics.now_ms += ms;
    (void)aka_lyrics_step(fake_lyrics.now_ms);
}

uint32_t aka_lyrics_port_now_ms(void)
{
    return fake_lyrics.now_ms;
}

esp_err_t aka_player_current_path(char *path, size_t size)
{
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, fake_lyrics.locked, "player asked under the lock");
    fake_lyrics.path_asked++;
    if (fake_lyrics.path[0] == '\0') {
        return ESP_ERR_INVALID_STATE;
    }
    snprintf(path, size, "%s", fake_lyrics.path);
    return ESP_OK;
}

esp_err_t aka_session_info(aka_session_info_t *out)
{
    *out = fake_lyrics.session;
    return ESP_OK;
}

int aka_queue_current(void)
{
    return fake_lyrics.queue_current;
}

esp_err_t aka_queue_get(size_t index, aka_queue_entry_t *out)
{
    (void)index;
    *out = fake_lyrics.queue_entry;
    return ESP_OK;
}

void fake_lyrics_reset(void)
{
    aka_lyrics_service_reset();
    memset(&fake_lyrics, 0, sizeof(fake_lyrics));
    fake_lyrics.queue_current = -1;
    fake_lyrics.now_ms = 1000;
}

void fake_lyrics_play(const char *path, uint32_t position_ms, uint32_t duration_ms)
{
    snprintf(fake_lyrics.path, sizeof(fake_lyrics.path), "%s", path);
    fake_lyrics.session = (aka_session_info_t){.source = "local",
                                               .position_ms = position_ms,
                                               .duration_ms = duration_ms,
                                               .state = AKA_SESSION_PLAYING};
}

void fake_lyrics_stop(void)
{
    fake_lyrics.path[0] = '\0';
    fake_lyrics.session.state = AKA_SESSION_STOPPED;
}

const char *fake_lyrics_file(const char *name, const void *data, size_t len)
{
    FILE *file = fopen(name, "wb");
    TEST_ASSERT_NOT_NULL(file);
    TEST_ASSERT_EQUAL_size_t(len, fwrite(data, 1, len, file));
    TEST_ASSERT_EQUAL_INT(0, fclose(file));
    return name;
}

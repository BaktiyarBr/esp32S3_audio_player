#include <stdio.h>
#include <string.h>

#include "aka_cs43131.h"
#include "aka_dsp_port.h"
#include "aka_queue.h"
#include "fake_system.h"

fake_system_t fake;

void fake_reset(void)
{
    memset(&fake, 0, sizeof(fake));
}

esp_err_t aka_cs43131_set_volume_db(float db)
{
    if (fake.volume_err == ESP_OK) {
        fake.volume_db = db;
        fake.volume_writes++;
    }
    return fake.volume_err;
}

esp_err_t aka_audio_set_process(aka_audio_process_fn fn, void *ctx)
{
    (void)ctx;
    fake.process = fn;
    return ESP_OK;
}

esp_err_t aka_player_set_transform(aka_player_transform_fn fn, void *ctx)
{
    (void)ctx;
    fake.transform = fn;
    return ESP_OK;
}

// The current entry is index 0, or index 1 while `moves_on_get` says that an
// earlier entry is still about to be removed.
int aka_queue_current(void)
{
    if (fake.current == NULL) {
        return -1;
    }
    return fake.moves_on_get > 0 ? 1 : 0;
}

esp_err_t aka_queue_get(size_t index, aka_queue_entry_t *out)
{
    const char *path = fake.current;
    if (fake.moves_on_get > 0) { // removed between the two reads
        fake.moves_on_get--;
        path = index == 1 ? fake.neighbour : fake.current;
    }
    if (path == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    *out = (aka_queue_entry_t){0};
    snprintf(out->path, sizeof(out->path), "%s", path);
    return ESP_OK;
}

esp_err_t aka_tags_read(const char *path, aka_tags_t *out)
{
    (void)path;
    fake.tags_reads++;
    memset(out, 0, sizeof(*out));
    if (fake.tags_err == ESP_OK) {
        out->track_gain = fake.track_gain;
        out->album_gain = fake.album_gain;
    }
    return fake.tags_err;
}

void aka_dsp_port_lock(void) {}
void aka_dsp_port_unlock(void) {}
void aka_dsp_port_shared_lock(void) {}
void aka_dsp_port_shared_unlock(void) {}

int64_t aka_dsp_port_now_us(void)
{
    fake.now_us += fake.tick_us;
    return fake.now_us;
}

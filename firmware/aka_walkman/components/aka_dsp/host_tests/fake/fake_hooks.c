// The player's three functions that aka_dsp calls.
#include "fake_system.h"

esp_err_t aka_player_set_transform(aka_player_transform_fn fn, void *ctx)
{
    (void)ctx;
    fake.transform = fn;
    return ESP_OK;
}

void aka_player_set_volume_handler(aka_player_volume_fn fn, void *ctx)
{
    (void)ctx;
    fake.volume_handler = fn;
}

const char *aka_player_transform_path(uint32_t *track)
{
    if (track != NULL) {
        *track = fake.serial;
    }
    return fake.path;
}

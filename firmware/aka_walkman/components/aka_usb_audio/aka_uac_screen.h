// What the display says while the player is a sound card.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_uac_stream.h"

typedef struct {
    bool connected;
    aka_uac_format_t format; // rate 0: no stream selected
    bool mute;
    int16_t volume; // the host's, 1/256 dB
    int max_volume; // the player's own volume, the loudest the host gets
} aka_uac_view_t;

// Draws again if the view is another one. From any task.
void aka_uac_screen_update(const aka_uac_view_t *view);
// Brings the screen up, or takes it away. From any task but the UI's.
void aka_uac_screen_show(bool on);

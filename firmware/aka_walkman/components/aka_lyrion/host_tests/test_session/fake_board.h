// What the fake board saw.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "aka_session.h"

typedef struct {
    int32_t *kept; // every frame written, stereo
    size_t frames;
    int opens;
    int flushes;
    int volume;
    aka_session_info_t info; // published last
} fake_board_t;

extern fake_board_t fake_board;

void fake_board_reset(void);

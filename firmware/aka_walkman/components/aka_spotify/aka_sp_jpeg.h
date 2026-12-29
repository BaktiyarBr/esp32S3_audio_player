// A cover's JPEG as the display's 32 x 32 one-bit picture.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_sp_cover.h"

// false if it cannot be decoded.
bool aka_sp_jpeg_cover(const uint8_t *jpeg, size_t len, uint8_t bits[AKA_SP_COVER_BYTES]);

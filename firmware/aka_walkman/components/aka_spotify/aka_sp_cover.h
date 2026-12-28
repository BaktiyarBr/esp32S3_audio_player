// A decoded cover picture as the 32 x 32 one-bit image the display shows. Plain
// C, tested on the host.
#pragma once

#include <stdint.h>

#define AKA_SP_COVER_SIDE 32
#define AKA_SP_COVER_BYTES (AKA_SP_COVER_SIDE * AKA_SP_COVER_SIDE / 8)

// `gray` is width x height brightness values, 0 black. `bits`: rows of 4 bytes,
// the leftmost pixel in the highest bit, a set bit dark.
void aka_sp_cover_bits(const uint8_t *gray, int width, int height,
                       uint8_t bits[AKA_SP_COVER_BYTES]);

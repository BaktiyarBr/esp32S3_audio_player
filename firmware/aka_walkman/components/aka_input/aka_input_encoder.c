// Rotary encoder decoder and acceleration. Plain C, tested on the host.
#include "aka_input_priv.h"

// One detent is a full cycle of both channels.
#define QUARTERS_PER_DETENT 4
// Half a detent is enough, so that one missed transition does not lose a step.
#define QUARTERS_NEEDED (QUARTERS_PER_DETENT / 2)

// Faster than these many steps a second, a step counts double or four times.
#define FAST_STEPS_PER_S 8
#define FASTER_STEPS_PER_S 16
#define FAST_FACTOR 2
#define FASTER_FACTOR 4
#define MS_PER_S 1000

// Indexed by previous levels << 2 | new levels. 0: no change, or both changed.
static const int8_t TRANSITIONS[16] = {
    0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0,
};

aka_input_encoder_t aka_input_encoder_init(uint8_t ab)
{
    return (aka_input_encoder_t){.ab = ab & AKA_INPUT_ENC_DETENT};
}

static int16_t acceleration(aka_input_encoder_t encoder, int8_t dir, uint32_t now_ms)
{
    if (encoder.last_dir != dir) {
        return 1;
    }
    const uint32_t interval_ms = now_ms - encoder.last_step_ms;
    if (interval_ms <= MS_PER_S / FASTER_STEPS_PER_S) {
        return FASTER_FACTOR;
    }
    return interval_ms < MS_PER_S / FAST_STEPS_PER_S ? FAST_FACTOR : 1;
}

aka_input_encoder_step_t aka_input_encoder_update(aka_input_encoder_t encoder, uint8_t ab,
                                                  uint32_t now_ms)
{
    const uint8_t levels = ab & AKA_INPUT_ENC_DETENT;
    aka_input_encoder_step_t step = {.encoder = encoder};
    step.encoder.ab = levels;
    step.encoder.quarters =
        (int8_t)(encoder.quarters + TRANSITIONS[(encoder.ab << 2 | levels) & 15]);
    if (levels != AKA_INPUT_ENC_DETENT) {
        return step;
    }

    // Back at a detent: count the step, and start again from here.
    const int8_t quarters = step.encoder.quarters;
    step.encoder.quarters = 0;
    if (quarters > -QUARTERS_NEEDED && quarters < QUARTERS_NEEDED) {
        return step;
    }
    const int8_t dir = quarters > 0 ? 1 : -1;
    step.value = (int16_t)(dir * acceleration(encoder, dir, now_ms));
    step.encoder.last_dir = dir;
    step.encoder.last_step_ms = now_ms;
    return step;
}

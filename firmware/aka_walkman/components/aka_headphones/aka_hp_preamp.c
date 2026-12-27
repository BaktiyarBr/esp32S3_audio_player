#include <math.h>
#include <stdatomic.h>

#include "aka_audio.h"
#include "aka_hp_sound.h"

#define ONE_SHIFT 24
#define ONE (1u << ONE_SHIFT) // a factor of 1; +12 dB is 4 times that

static atomic_uint factor = ONE;

void aka_hp_preamp_set(float db)
{
    if (!isfinite(db)) {
        return;
    }
    const float limited = fminf(fmaxf(db, AKA_HP_PREAMP_MIN_DB), AKA_HP_PREAMP_MAX_DB);
    atomic_store(&factor, (unsigned)lroundf(powf(10.0f, limited / 20.0f) * (float)ONE));
}

float aka_hp_preamp_db(void)
{
    return 20.0f * log10f((float)atomic_load(&factor) / (float)ONE);
}

void aka_hp_preamp_apply(int32_t *frames, size_t n)
{
    const int64_t by = (int64_t)atomic_load(&factor);
    if (by == ONE) {
        return;
    }
    for (size_t i = 0; i < n * AKA_AUDIO_CHANNELS; i++) {
        const int64_t sample = (frames[i] * by) >> ONE_SHIFT;
        frames[i] = sample > INT32_MAX   ? INT32_MAX
                    : sample < INT32_MIN ? INT32_MIN
                                         : (int32_t)sample;
    }
}

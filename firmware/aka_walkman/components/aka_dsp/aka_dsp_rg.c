// Plain C, tested on the host.
#include <math.h>
#include <string.h>

#include "aka_dsp_rg.h"

#define TAG_GAIN_MAX_DB 60.0f // beyond that a tag is taken as damaged
#define TAG_PEAK_MAX 16.0f
#define PEAK_UNKNOWN 1.0f // full scale: no boost without a peak
#define CHANNELS 2

static bool usable_gain(const aka_tags_gain_t *tag)
{
    return tag != NULL && tag->has_gain && isfinite(tag->gain_db)
           && fabsf(tag->gain_db) <= TAG_GAIN_MAX_DB;
}

static bool usable_peak(const aka_tags_gain_t *tag)
{
    return tag != NULL && tag->has_peak && isfinite(tag->peak) && tag->peak > 0.0f
           && tag->peak <= TAG_PEAK_MAX;
}

aka_dsp_rg_t aka_dsp_rg_gain(aka_dsp_rg_mode_t mode, float preamp_db,
                             const aka_tags_gain_t *track, const aka_tags_gain_t *album)
{
    const aka_dsp_rg_t none = {.gain = 1.0f, .db = 0.0f, .source = AKA_DSP_RG_FROM_NONE};
    if (mode != AKA_DSP_RG_TRACK && mode != AKA_DSP_RG_ALBUM) {
        return none;
    }
    const bool from_album = mode == AKA_DSP_RG_ALBUM && usable_gain(album);
    const aka_tags_gain_t *tag = from_album ? album : track;
    if (!usable_gain(tag)) {
        return none;
    }
    const float peak = usable_peak(tag)     ? tag->peak
                       : usable_peak(track) ? track->peak
                                            : PEAK_UNKNOWN;
    aka_dsp_rg_t result = {
        .db = tag->gain_db + preamp_db,
        .source = from_album ? AKA_DSP_RG_FROM_ALBUM : AKA_DSP_RG_FROM_TRACK,
    };
    result.gain = powf(10.0f, result.db / 20.0f);
    if (result.gain * peak > 1.0f) {
        result.gain = 1.0f / peak;
        result.db = 20.0f * log10f(result.gain);
        result.limited = true;
    }
    return result;
}

void aka_dsp_gain_init(aka_dsp_gain_t *gain)
{
    *gain = (aka_dsp_gain_t){.now = 1.0f, .target = 1.0f, .dither = AKA_DSP_DITHER_SEED};
}

void aka_dsp_gain_set(aka_dsp_gain_t *gain, float target, uint32_t ramp_frames)
{
    gain->target = target;
    gain->left = target == gain->now ? 0 : ramp_frames;
    if (gain->left == 0) {
        gain->now = target;
        return;
    }
    gain->step = (target - gain->now) / (float)gain->left;
}

static void advance(aka_dsp_gain_t *gain)
{
    if (gain->left == 0) {
        return;
    }
    gain->left--;
    gain->now = gain->left == 0 ? gain->target : gain->now + gain->step;
}

void aka_dsp_gain_apply(aka_dsp_gain_t *gain, const int32_t *in, int32_t *out, size_t n,
                        int bits)
{
    if (gain->left == 0 && gain->now == 1.0f) {
        memcpy(out, in, n * CHANNELS * sizeof(*out));
        return;
    }
    const aka_dsp_quant_t quant = aka_dsp_quant(bits);
    for (size_t i = 0; i < n; i++) {
        advance(gain);
        for (size_t c = 0; c < CHANNELS; c++) {
            const size_t at = i * CHANNELS + c;
            out[at] = aka_dsp_sample((float)in[at] * gain->now, &quant, &gain->dither);
        }
    }
}

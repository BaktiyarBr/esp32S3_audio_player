// Sound settings between the player and the output: volume (through the DAC),
// ReplayGain and a 10-band equaliser.
//
// ReplayGain runs in the player's transform (ticket 015), so that it changes
// exactly at a track boundary, a gapless join included; a new setting is heard
// once what was decoded before it has been played. The equaliser runs in the engine's process hook
// (ticket 006) and is heard at once. Every call may come from any task except
// the audio feed task and the transform.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

#define AKA_DSP_VOLUME_MAX 100
#define AKA_DSP_VOLUME_DEFAULT 30 // -30 dB

#define AKA_DSP_PREAMP_MAX_DB 12.0f // and as far down

#define AKA_DSP_BANDS 10
#define AKA_DSP_HZ_MIN 20.0f
#define AKA_DSP_HZ_MAX 20000.0f
#define AKA_DSP_GAIN_MAX_DB 12.0f // and as far down
#define AKA_DSP_Q_MIN 0.3f
#define AKA_DSP_Q_MAX 4.0f
#define AKA_DSP_Q_DEFAULT 1.0f

typedef enum {
    AKA_DSP_RG_OFF, // the default
    AKA_DSP_RG_TRACK,
    AKA_DSP_RG_ALBUM, // the track gain for a file without an album gain
    AKA_DSP_RG_COUNT,
} aka_dsp_rg_mode_t;

typedef enum {
    AKA_DSP_PRESET_FLAT, // the default
    AKA_DSP_PRESET_WARM,
    AKA_DSP_PRESET_BASS,
    AKA_DSP_PRESET_VOCAL,
    AKA_DSP_PRESET_CUSTOM,
    AKA_DSP_PRESET_COUNT,
} aka_dsp_preset_t;

typedef struct {
    float hz;
    float gain_db;
    float q;
} aka_dsp_band_t;

// The volume curve: 0 is -80 dB, 30 is -30 dB, 100 is 0 dB. Values outside are
// taken as the nearest end.
float aka_dsp_volume_db(int volume);

// ESP_ERR_INVALID_ARG outside 0..100. An error of the DAC is passed on; the
// volume then stays as it was.
esp_err_t aka_dsp_set_volume(int volume);
int aka_dsp_volume(void);

esp_err_t aka_dsp_set_rg_mode(aka_dsp_rg_mode_t mode);
aka_dsp_rg_mode_t aka_dsp_rg_mode(void);
// Added to the gain of a file that has one. -12..+12 dB.
esp_err_t aka_dsp_set_rg_preamp(float db);
float aka_dsp_rg_preamp(void);

// On by default, with the preset Flat.
void aka_dsp_set_eq_enabled(bool on);
bool aka_dsp_eq_enabled(void);
esp_err_t aka_dsp_set_eq_preset(aka_dsp_preset_t preset);
aka_dsp_preset_t aka_dsp_eq_preset(void);
// Changes one band of the preset in use; the result becomes the Custom preset.
// ESP_ERR_INVALID_ARG for a band or a value out of range.
esp_err_t aka_dsp_set_eq_band(size_t index, const aka_dsp_band_t *band);
// A band of the preset in use.
esp_err_t aka_dsp_eq_band(size_t index, aka_dsp_band_t *out);

// "Flat", "Warm", "Bass+", "Vocal", "Custom"; "?" for anything else.
const char *aka_dsp_preset_name(aka_dsp_preset_t preset);

// Share of one core that the equaliser takes, over the last second of audio.
unsigned aka_dsp_cpu_pct(void);

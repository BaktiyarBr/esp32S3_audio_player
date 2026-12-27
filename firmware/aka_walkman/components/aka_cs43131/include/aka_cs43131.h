// Driver for the CS43131 headphone DAC on the shared I2C bus. The DAC is the
// I2S clock master. It is initialised at boot (module "cs43131") and powered
// down by a shutdown handler. All functions may be called from any task.
//
// Except for init and power_down, every function returns ESP_ERR_INVALID_STATE
// while the DAC is off.
//
// The headphone amplifier is off after init, so nothing is heard or clicks at
// boot. aka_cs43131_set_format and aka_cs43131_mute(false) switch it on.
//
// Mute bits, as `dac regs` shows them:
//   PCM  register 0x90003, bit 1 (channel A) and bit 0 (channel B)
//        0xEF muted, 0xEC not muted
//   DSD  register 0x70002, the same two bits (used in DoP mode)
#pragma once

#include <stdbool.h>

#include "esp_err.h"

#define AKA_CS43131_VOLUME_MIN_DB (-80.0f)
#define AKA_CS43131_VOLUME_MAX_DB 0.0f
#define AKA_CS43131_VOLUME_DEFAULT_DB (-30.0f)

// Output level profiles. HV mode (1.73 and 2 Vrms) does not exist here on
// purpose.
typedef enum {
    AKA_CS43131_GAIN_LOW,  // 0.5 Vrms full scale
    AKA_CS43131_GAIN_MID,  // 1 Vrms
    AKA_CS43131_GAIN_HIGH, // 1.41 Vrms, the default (250 ohm headphones)
} aka_cs43131_gain_t;

// Powers the DAC up and configures it: -30 dB, high gain, not muted, PCM,
// 48000 Hz 32 bit, headphone detect on. Does nothing if the DAC is already on.
// Returns ESP_ERR_NOT_FOUND if the DAC does not answer.
esp_err_t aka_cs43131_init(void);

// Mutes, stops the clocks, asserts reset and turns the 1.8 V rail off.
esp_err_t aka_cs43131_power_down(void);

// Rates 44100, 48000, 88200, 96000, 176400 and 192000 Hz at 16, 24 or 32 bits,
// and 352800 Hz at 24 bits. The I2S frame has two 32-bit slots, at 352800 Hz
// two 24-bit slots. Returns ESP_ERR_INVALID_ARG for anything else and keeps the
// old format.
esp_err_t aka_cs43131_set_format(int rate, int bits);

// -80 to 0 dB in 0.5 dB steps. Values outside are clamped with a warning.
// Returns ESP_ERR_INVALID_ARG for a value that is not a finite number.
esp_err_t aka_cs43131_set_volume_db(float db);

esp_err_t aka_cs43131_mute(bool mute);

esp_err_t aka_cs43131_set_gain(aka_cs43131_gain_t profile);

// Decodes the serial port as DSD-over-PCM instead of PCM. The switch happens
// while muted, with the volume written again for both modes, and the mute state
// is restored afterwards. The DSD speed follows the format: 128xFs at
// 352800 Hz, else 64xFs. After a failed switch the DAC stays muted until the
// call is repeated (or aka_cs43131_mute(false)).
esp_err_t aka_cs43131_set_dop(bool dop);

// Debounced plug state (250 ms both ways, so it reads "not plugged" for the
// first 250 ms after init). There is no interrupt line: poll.
esp_err_t aka_cs43131_hp_present(bool *present);

// DC resistance of the headphones: the lower of the two channels, 8 to 1200
// ohm. Takes about 1 s. Returns
//   ESP_ERR_INVALID_STATE     the DAC is off, or audio is playing (the
//                             headphone amplifier is on and not muted)
//   ESP_ERR_NOT_FOUND         nothing is plugged in
//   ESP_ERR_INVALID_RESPONSE  a channel is outside 8 to 1200 ohm
esp_err_t aka_cs43131_measure_load(float *ohm);

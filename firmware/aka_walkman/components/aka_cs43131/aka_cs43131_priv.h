// Parts of the driver that only this component and its tests use.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_cs43131.h"

// Registers (datasheet DS1155F1, chapter 7).
#define CS_REG_DEVID_AB 0x10000
#define CS_REG_DEVID_CD 0x10001
#define CS_REG_DEVID_E 0x10002
#define CS_REG_REVID 0x10004
#define CS_REG_CLOCKING 0x10006
#define CS_REG_SPRATE 0x1000B
#define CS_REG_SPSIZE 0x1000C
#define CS_REG_PAD_CFG 0x1000D
#define CS_REG_POP_FREE_1 0x10010 // only documented in the power-up sequence
#define CS_REG_PDN 0x20000
#define CS_REG_XTAL_IBIAS 0x20052
#define CS_REG_PLL_START 0x30001
#define CS_REG_PLL_FRAC_0 0x30002
#define CS_REG_PLL_FRAC_1 0x30003
#define CS_REG_PLL_FRAC_2 0x30004
#define CS_REG_PLL_DIV_INT 0x30005
#define CS_REG_PLL_OUT_DIV 0x30008
#define CS_REG_PLL_CAL_RATIO 0x3000A
#define CS_REG_PLL_MODE 0x3001B
#define CS_REG_PLL_REF_PREDIV 0x40002
#define CS_REG_ASP_N_LSB 0x40010
#define CS_REG_ASP_N_MSB 0x40011
#define CS_REG_ASP_M_LSB 0x40012
#define CS_REG_ASP_M_MSB 0x40013
#define CS_REG_ASP_LCHI_LSB 0x40014
#define CS_REG_ASP_LCHI_MSB 0x40015
#define CS_REG_ASP_LCPR_LSB 0x40016
#define CS_REG_ASP_LCPR_MSB 0x40017
#define CS_REG_ASP_CLOCK 0x40018
#define CS_REG_ASP_FRAME 0x40019
#define CS_REG_ASP_CH1_LOC 0x50000
#define CS_REG_ASP_CH2_LOC 0x50001
#define CS_REG_ASP_CH1_SIZE 0x5000A
#define CS_REG_ASP_CH2_SIZE 0x5000B
#define CS_REG_DSD_VOL_B 0x70000
#define CS_REG_DSD_VOL_A 0x70001
#define CS_REG_DSD_CTL1 0x70002
#define CS_REG_DSD_CTL2 0x70004
#define CS_REG_DSD_CTL3 0x70006
#define CS_REG_HP_OUTPUT 0x80000
#define CS_REG_POP_FREE_2 0x80032 // only documented in the power-up sequence
#define CS_REG_PCM_FILTER 0x90000
#define CS_REG_PCM_VOL_B 0x90001
#define CS_REG_PCM_VOL_A 0x90002
#define CS_REG_PCM_CTL1 0x90003
#define CS_REG_PCM_CTL2 0x90004
#define CS_REG_CLASS_H 0xB0000
#define CS_REG_HP_DETECT 0xD0000
#define CS_REG_HP_STATUS 0xD0001
#define CS_REG_HPLOAD 0xE0000
#define CS_REG_HPLOAD_DC_0 0xE000D
#define CS_REG_HPLOAD_DC_1 0xE000E
#define CS_REG_INT_STATUS_1 0xF0000
#define CS_REG_INT_STATUS_2 0xF0001
#define CS_REG_INT_STATUS_4 0xF0003
#define CS_REG_INT_MASK_1 0xF0010
#define CS_REG_INT_MASK_4 0xF0013
#define CS_REG_SCLK_SLEW 0x100000

// CS_REG_PDN bits, 1 = powered down.
#define CS_PDN_ASP 0x40
#define CS_PDN_HP 0x10
#define CS_PDN_XTAL 0x08
#define CS_PDN_PLL 0x04
#define CS_PDN_ALL 0xFE

// CS_REG_INT_STATUS_1 bits.
#define CS_INT1_XTAL_READY 0x10
#define CS_INT1_XTAL_ERROR 0x08
#define CS_INT1_PLL_READY 0x04
#define CS_INT1_PLL_ERROR 0x02
#define CS_INT1_PDN_DONE 0x01

#define CS_WAIT_TIMEOUT_MS 200

typedef struct {
    bool on;        // powered, out of reset and configured
    bool output_on;    // amplifier or serial port may be powered: stop before a change
    bool output_ready;  // the whole power-up of the output has worked
    bool output_wanted; // sound was asked for: start the output after a change
    bool muted;
    bool dop;
    bool dop_stale; // the last DoP switch failed: apply it again
    bool pll; // MCLK comes from the PLL (44.1 kHz family)
    int rate;
    int bits;
    uint8_t volume_steps; // attenuation in 0.5 dB steps
    aka_cs43131_gain_t gain;
    uint8_t pdn; // last value written to CS_REG_PDN
} cs43131_state_t;

// The one DAC. Read and written only with the port lock held.
extern cs43131_state_t cs43131_state;

// Register access. All of them are called with the port lock held.
esp_err_t cs43131_read(uint32_t reg, uint8_t *value);
esp_err_t cs43131_write(uint32_t reg, uint8_t value);

typedef struct {
    uint32_t reg;
    uint8_t value;
} cs43131_reg_t;

// Writes in order and stops at the first failure.
esp_err_t cs43131_write_list(const cs43131_reg_t *list, size_t count);
// Changes CS_REG_PDN: sets `set`, clears `clear`.
esp_err_t cs43131_pdn(uint8_t set, uint8_t clear);
// Polls CS_REG_INT_STATUS_1 until `good` or `bad` shows up.
esp_err_t cs43131_wait_status(uint8_t good, uint8_t bad);

// Format check, clocking and the output path.
bool cs43131_format_supported(int rate, int bits);
// Runs the chip from its internal RC oscillator, e.g. to stop the PLL.
esp_err_t cs43131_use_rc_clock(void);
// Sets the clocks and the serial port for a supported format. The output must
// be off.
esp_err_t cs43131_apply_format(int rate, int bits);
esp_err_t cs43131_output_start(void);
esp_err_t cs43131_output_stop(void);

// Volume, mute, gain and DoP registers from the given values.
esp_err_t cs43131_write_volume(uint8_t steps);
esp_err_t cs43131_write_mute(bool mute);
esp_err_t cs43131_write_gain(aka_cs43131_gain_t profile);
// DSD decoder registers for the current DoP mode and rate.
esp_err_t cs43131_write_dsd_path(void);
uint8_t cs43131_volume_steps(float db);

// Both channels of the load measurement, ohm[0] is HPOUTA. The values are valid
// only when it returns ESP_OK; otherwise as aka_cs43131_measure_load.
esp_err_t cs43131_measure_channels(float ohm[2]);

// Reads the debounced plug state and the raw status register.
esp_err_t cs43131_read_hp(bool *present, uint8_t *status);
// The same, with the lock. For the console.
esp_err_t cs43131_hp_status(bool *present, uint8_t *status);

// The id and revision read at the last init, e.g. 0x43131 and 0xB1.
esp_err_t cs43131_read_id(uint32_t *id, uint8_t *revision);
// One register, with the lock. For `dac regs`.
esp_err_t cs43131_dump_register(uint32_t reg, uint8_t *value);

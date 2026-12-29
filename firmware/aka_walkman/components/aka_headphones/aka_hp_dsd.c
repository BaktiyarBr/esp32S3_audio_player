// A DSD stream is not touched in software, so a profile's preamp is taken off
// the DAC's own DSD volume: a DSD file is then no louder than the same music in
// PCM. Every register list of the DAC driver goes through here (CMakeLists.txt);
// only the two DSD volume registers are changed, and only towards quieter.
#include <math.h>
#include <stdatomic.h>

#include "../aka_cs43131/aka_cs43131_port.h"
#include "../aka_cs43131/aka_cs43131_priv.h"
#include "aka_hp_gate.h"
#include "aka_hp_sound.h"
#include "esp_log.h"

#define STEPS_PER_DB 2.0f // of the DAC's volume registers
#define CHANNELS_MUTE 0x03 // bits of CS_REG_PCM_CTL1

static const char *TAG = "hp";

esp_err_t __real_cs43131_write_list(const cs43131_reg_t *list, size_t count);
esp_err_t __wrap_cs43131_write_list(const cs43131_reg_t *list, size_t count);

static atomic_bool unmute_wanted; // say when sound can be heard again

void aka_hp_dsd_report_unmute(void)
{
    atomic_store(&unmute_wanted, true);
}

static void report_unmute(const cs43131_reg_t *written)
{
    static const char *const GAINS[] = {"low", "mid", "high"};
    if (written->reg == CS_REG_PCM_CTL1 && (written->value & CHANNELS_MUTE) == 0
        && atomic_exchange(&unmute_wanted, false)) {
        // As on the chip, which the gate may hold below what was asked for.
        const unsigned gain =
            aka_hp_gate_value(CS_REG_HP_OUTPUT, (uint8_t)(cs43131_state.gain << 4)) >> 4;
        ESP_LOGI(TAG, "unmute after wake: gain=%s vol=%u (half dB down)", GAINS[gain],
                 (unsigned)aka_hp_gate_value(CS_REG_PCM_VOL_A, cs43131_state.volume_steps));
    }
}

static unsigned preamp_steps(void)
{
    const float db = aka_hp_preamp_db();
    return db < 0.0f ? (unsigned)lroundf(-db * STEPS_PER_DB) : 0;
}

static uint8_t quieter(uint8_t steps, unsigned by)
{
    const unsigned sum = steps + by;
    return sum < UINT8_MAX ? (uint8_t)sum : UINT8_MAX;
}

// Called with the port lock held, as the function it stands for.
esp_err_t __wrap_cs43131_write_list(const cs43131_reg_t *list, size_t count)
{
    const unsigned by = preamp_steps();
    esp_err_t err = ESP_OK;
    for (size_t i = 0; i < count && err == ESP_OK; i++) {
        cs43131_reg_t next = list[i];
        next.value = aka_hp_gate_value(next.reg, next.value);
        if (next.reg == CS_REG_DSD_VOL_A || next.reg == CS_REG_DSD_VOL_B) {
            next.value = quieter(next.value, by);
        }
        err = __real_cs43131_write_list(&next, 1);
        if (err == ESP_OK) {
            report_unmute(&next);
        }
    }
    return err;
}

void aka_hp_dsd_follow_preamp(void)
{
    aka_cs43131_port_lock();
    const bool on = cs43131_state.on;
    const uint8_t steps = cs43131_state.volume_steps;
    esp_err_t err = ESP_OK;
    if (on) {
        const cs43131_reg_t volume[] = {{CS_REG_DSD_VOL_B, steps}, {CS_REG_DSD_VOL_A, steps}};
        err = cs43131_write_list(volume, sizeof(volume) / sizeof(volume[0]));
    }
    aka_cs43131_port_unlock();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "dsd volume rc=%s", esp_err_to_name(err));
    } else if (on) {
        ESP_LOGI(TAG, "dac volume pcm=%u dsd=%u (half dB down)", (unsigned)steps,
                 (unsigned)quieter(steps, preamp_steps()));
    }
}

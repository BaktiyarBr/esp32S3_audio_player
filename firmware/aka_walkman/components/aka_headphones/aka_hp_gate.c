// See aka_hp_gate.h. The driver goes on noting what was asked for; only what
// reaches the chip is held down, so nothing has to be remembered twice.
#include <stdbool.h>

#include "../aka_cs43131/aka_cs43131_port.h"
#include "../aka_cs43131/aka_cs43131_priv.h"
#include "aka_hp_gate.h"
#include "aka_hp_wake.h"
#include "esp_log.h"

#define CAP_STEPS 60 // -30 dB, in the half dB steps of the volume registers

static const char *TAG = "hp";

static bool lifted; // behind the DAC lock

esp_err_t __real_cs43131_write(uint32_t reg, uint8_t value);
esp_err_t __wrap_cs43131_write(uint32_t reg, uint8_t value);

uint8_t aka_hp_gate_value(uint32_t reg, uint8_t value)
{
    // The first write of every power-up, before any level register.
    if (reg == CS_REG_CLASS_H) {
        lifted = false;
    }
    if (lifted) {
        return value;
    }
    switch (reg) {
    case CS_REG_HP_OUTPUT:
        return 0; // the code of AKA_CS43131_GAIN_LOW
    case CS_REG_PCM_VOL_A:
    case CS_REG_PCM_VOL_B:
    case CS_REG_DSD_VOL_A:
    case CS_REG_DSD_VOL_B:
        return value > CAP_STEPS ? value : CAP_STEPS;
    default:
        return value;
    }
}

// Single writes of the driver; register lists go through aka_hp_dsd.c.
esp_err_t __wrap_cs43131_write(uint32_t reg, uint8_t value)
{
    return __real_cs43131_write(reg, aka_hp_gate_value(reg, value));
}

void aka_hp_gate_lift(void)
{
    aka_cs43131_port_lock();
    esp_err_t err = ESP_OK;
    if (!lifted && !aka_hp_task_wake_abandoned()) {
        lifted = true;
        if (cs43131_state.on) {
            // What the gain register holds, so that the next set writes it.
            cs43131_state.gain = AKA_CS43131_GAIN_LOW;
            err = cs43131_write_volume(cs43131_state.volume_steps);
        }
    }
    aka_cs43131_port_unlock();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "volume not restored rc=%s", esp_err_to_name(err));
    }
}

// What happens on an audio fault. Plain C, tested on the host.
#include "aka_diag_priv.h"
#include "esp_log.h"

#define ERROR_DAC "E02"

static const char *TAG = "recover";

static void give_up(void)
{
    aka_diag_port_stop();
    aka_diag_port_show_error(ERROR_DAC);
}

aka_diag_recover_t aka_diag_recover(aka_diag_recover_t state, uint32_t fault_ms)
{
    // Raised while the last one was being dealt with: the same glitch.
    if (state.acted && (int32_t)(fault_ms - state.done_ms) <= 0) {
        return state;
    }
    const bool again = state.failed && fault_ms - state.failed_ms < AKA_DIAG_RECOVER_WINDOW_MS;
    state.failed = true;
    state.failed_ms = fault_ms;
    if (again) {
        ESP_LOGE(TAG, "second failure within 30 s, stopping");
        give_up();
    } else {
        const esp_err_t err = aka_diag_port_restart();
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "dac reinit ok");
        } else {
            ESP_LOGE(TAG, "dac reinit fail");
            give_up(); // that was the second failure
        }
    }
    state.acted = true;
    state.done_ms = aka_diag_port_now_ms();
    return state;
}

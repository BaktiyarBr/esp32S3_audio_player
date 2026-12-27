// aka_pm powers the DAC down when it is idle and up again before it is used
// (ticket 027). Both go through here (--wrap):
//
// - Down, with headphones in: the DAC is muted and its clocks stopped, but its
//   rail stays on, with the plug detection and its sticky "unplugged" flag
//   (datasheet standby, about 0.6 mW). The driver takes it for off. Without
//   headphones the rail goes off as before.
// - Up: the flag is read before the driver resets the chip. No unplug since the
//   way down proves that the headphones are the same ones. Whoever asked for the
//   DAC then waits while the headphones task settles gain and volume, so that
//   nothing is heard before that.
#include <stdatomic.h>

#include "../aka_cs43131/aka_cs43131_port.h"
#include "../aka_cs43131/aka_cs43131_priv.h"
#include "../aka_pm/aka_pm_priv.h"
#include "aka_hp_standby.h"
#include "aka_hp_wake.h"
#include "aka_shutdown.h"
#include "esp_log.h"

#define UNPLUG_FLAG 0x20 // CS_REG_INT_STATUS_1, sticky until read
#define OFF_PRIORITY 301 // after the driver's own power-down
// Longer than the detect debounce: what switching off did to the sense pin has
// then been flagged, and is cleared with the rest.
#define SETTLE_MS 300

esp_err_t __real_aka_pm_dac_down(void);
esp_err_t __wrap_aka_pm_dac_down(void);
esp_err_t __real_aka_pm_dac_up(void);
esp_err_t __wrap_aka_pm_dac_up(void);
esp_err_t __real_aka_cs43131_power_down(void);
esp_err_t __wrap_aka_cs43131_power_down(void);
esp_err_t __real_aka_cs43131_port_set_reset(bool asserted);
esp_err_t __wrap_aka_cs43131_port_set_reset(bool asserted);

static const char *TAG = "hp";

static atomic_bool plugged;
static atomic_uint power_ups;
static _Thread_local bool idle_down; // this task is in aka_pm's power-down
static bool parked;                  // behind the DAC lock
static uint8_t detect_setup;         // CS_REG_HP_DETECT while parked

void aka_hp_standby_plugged(bool in)
{
    atomic_store(&plugged, in);
}

// Everything off but the plug detection. With the port lock held and the DAC on.
static esp_err_t quiet_chip(void)
{
    esp_err_t err = cs43131_write_mute(true);
    if (err == ESP_OK && cs43131_state.output_on) {
        err = cs43131_output_stop();
    }
    if (err == ESP_OK) {
        err = cs43131_use_rc_clock();
    }
    if (err == ESP_OK) {
        const cs43131_reg_t clocks_off[] = {{CS_REG_PLL_START, 0x00}, {CS_REG_PDN, CS_PDN_ALL}};
        err = cs43131_write_list(clocks_off, sizeof(clocks_off) / sizeof(clocks_off[0]));
    }
    // Last: the steps above read this register too. What is in it now is old.
    uint8_t old = 0;
    if (err == ESP_OK) {
        aka_cs43131_port_delay_ms(SETTLE_MS);
        err = cs43131_read(CS_REG_INT_STATUS_1, &old);
    }
    if (err == ESP_OK) {
        err = cs43131_read(CS_REG_HP_DETECT, &detect_setup);
    }
    bool present = false;
    uint8_t status = 0;
    if (err == ESP_OK) {
        err = cs43131_read_hp(&present, &status);
    }
    return err == ESP_OK && !present ? ESP_ERR_NOT_FOUND : err;
}

static bool park(void)
{
    aka_cs43131_port_lock();
    const esp_err_t err = cs43131_state.on ? quiet_chip() : ESP_ERR_INVALID_STATE;
    const bool done = err == ESP_OK;
    if (done) {
        cs43131_state = (cs43131_state_t){0}; // to everybody else it is off
        parked = true;
        ESP_LOGI(TAG, "standby: the DAC keeps watching the jack");
    } else {
        ESP_LOGW(TAG, "no standby rc=%s: the DAC goes off", esp_err_to_name(err));
    }
    aka_cs43131_port_unlock();
    return done;
}

// The flag and the setup, read before anything resets the chip.
static esp_err_t read_proof(bool *same)
{
    uint8_t setup = 0;
    uint8_t flags = 0;
    uint8_t status = 0;
    bool present = false;
    esp_err_t err = cs43131_read(CS_REG_HP_DETECT, &setup);
    if (err == ESP_OK) {
        err = cs43131_read(CS_REG_INT_STATUS_1, &flags);
    }
    if (err == ESP_OK) {
        err = cs43131_read_hp(&present, &status);
    }
    *same = err == ESP_OK && setup == detect_setup && (flags & UNPLUG_FLAG) == 0 && present;
    return err;
}

// Whether nothing has left the jack since park(). A chip that lost its setup
// meanwhile proves nothing.
static bool same_plug(void)
{
    aka_cs43131_port_lock();
    bool same = false;
    if (parked && !cs43131_state.on) {
        const esp_err_t err = read_proof(&same);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "standby not readable rc=%s", esp_err_to_name(err));
        }
    }
    parked = false;
    aka_cs43131_port_unlock();
    return same;
}

esp_err_t aka_hp_standby_off(void)
{
    aka_cs43131_port_lock();
    esp_err_t err = ESP_OK;
    if (parked && !cs43131_state.on) {
        err = aka_cs43131_port_set_reset(true);
        const esp_err_t rail = aka_cs43131_port_set_rail(false);
        err = err != ESP_OK ? err : rail;
    }
    parked = false;
    aka_cs43131_port_unlock();
    return err;
}

unsigned aka_hp_standby_power_ups(void)
{
    return atomic_load(&power_ups);
}

// The driver releases the reset in every power-up, and only there.
esp_err_t __wrap_aka_cs43131_port_set_reset(bool asserted)
{
    if (!asserted) {
        atomic_fetch_add(&power_ups, 1);
    }
    return __real_aka_cs43131_port_set_reset(asserted);
}

esp_err_t __wrap_aka_cs43131_power_down(void)
{
    // Only aka_pm's idle power-down: `dac off` and a restart mean off.
    // A task busy elsewhere has not seen a swap: its word is then too old.
    // In this order: see looked() in aka_hp_task.c.
    if (idle_down && aka_hp_task_polled_lately() && atomic_load(&plugged) && park()) {
        return ESP_OK;
    }
    return __real_aka_cs43131_power_down();
}

esp_err_t __wrap_aka_pm_dac_down(void)
{
    idle_down = true;
    const esp_err_t err = __real_aka_pm_dac_down();
    idle_down = false;
    return err;
}

esp_err_t __wrap_aka_pm_dac_up(void)
{
    // A wake under way is waited for, though the DAC already looks up.
    if (!aka_pm_dac_is_down() && !aka_hp_task_wake_busy()) {
        return __real_aka_pm_dac_up();
    }
    const bool held = aka_hp_task_wake_begin();
    esp_err_t err = ESP_OK;
    if (!aka_pm_dac_is_down()) { // the one waited for has done it
        err = __real_aka_pm_dac_up();
    } else {
        const bool same = same_plug(); // before the driver resets the chip
        err = __real_aka_pm_dac_up();
        if (err == ESP_OK) {
            aka_hp_task_wake(same);
        }
    }
    if (held) {
        aka_hp_task_wake_end();
    }
    return err;
}

AKA_SHUTDOWN(aka_hp_standby, aka_hp_standby_off, OFF_PRIORITY);

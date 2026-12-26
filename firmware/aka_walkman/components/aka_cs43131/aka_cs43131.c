// Power-up, identification and power-down of the DAC. Register values follow
// datasheet DS1155F1 (datasheets/CS43131.PDF), examples 5-3, 5-5 and 5-7.
#include <inttypes.h>

#include "aka_cs43131_port.h"
#include "aka_cs43131_priv.h"
#include "aka_module.h"
#include "aka_shutdown.h"
#include "esp_log.h"
#include "sdkconfig.h"

#define RAIL_SETTLE_MS 20
#define RESET_SETTLE_MS 20 // the control port needs 1.5 ms after reset

#define ID_AB 0x43
#define ID_CD 0x13
#define ID_E_DIGIT 0x1 // high nibble of CS_REG_DEVID_E

#define XTAL_IBIAS_12UA5 0x04
// Unmasks the crystal, PLL and power-down-done status.
#define INT_MASK_1_CLOCKS 0xE0
#define PCM_FILTER_HIGH_PASS 0x02
#define CLASS_H_ADAPTIVE_NO_HV 0x1C

// Detect enabled, 250 ms debounce both ways; bit 5 inverts the pin.
#if CONFIG_AKA_HP_DETECT_INV
#define HP_DETECT_SETUP 0xEA
#else
#define HP_DETECT_SETUP 0xCA
#endif

#define DEFAULT_RATE 48000
#define DEFAULT_BITS 32
#define DAC_PRIORITY 150    // drivers
#define DAC_OFF_PRIORITY 300 // hardware off

static const char *TAG = "cs43131";

cs43131_state_t cs43131_state;

static void keep_first(esp_err_t *first, esp_err_t err)
{
    if (*first == ESP_OK) {
        *first = err;
    }
}

// Reset asserted before the rail goes off. Tries both even if one fails.
static esp_err_t pins_off(void)
{
    esp_err_t err = aka_cs43131_port_set_reset(true);
    keep_first(&err, aka_cs43131_port_set_rail(false));
    return err;
}

static esp_err_t pins_on(void)
{
    esp_err_t err = aka_cs43131_port_set_reset(true);
    if (err == ESP_OK) {
        err = aka_cs43131_port_set_rail(true);
    }
    if (err != ESP_OK) {
        return err;
    }
    aka_cs43131_port_delay_ms(RAIL_SETTLE_MS);
    err = aka_cs43131_port_set_reset(false);
    aka_cs43131_port_delay_ms(RESET_SETTLE_MS);
    return err;
}

esp_err_t cs43131_read_id(uint32_t *id, uint8_t *revision)
{
    aka_cs43131_port_lock();
    esp_err_t err = cs43131_state.on ? ESP_OK : ESP_ERR_INVALID_STATE;
    uint8_t ab = 0;
    uint8_t cd = 0;
    uint8_t e = 0;
    if (err == ESP_OK) {
        err = cs43131_read(CS_REG_DEVID_AB, &ab);
    }
    if (err == ESP_OK) {
        err = cs43131_read(CS_REG_DEVID_CD, &cd);
    }
    if (err == ESP_OK) {
        err = cs43131_read(CS_REG_DEVID_E, &e);
    }
    if (err == ESP_OK) {
        err = cs43131_read(CS_REG_REVID, revision);
    }
    aka_cs43131_port_unlock();
    if (err == ESP_OK) {
        *id = ((uint32_t)ab << 12) | ((uint32_t)cd << 4) | (e >> 4);
    }
    return err;
}

static esp_err_t identify(void)
{
    uint8_t ab = 0;
    uint8_t cd = 0;
    uint8_t e = 0;
    uint8_t revision = 0;
    esp_err_t err = cs43131_read(CS_REG_DEVID_AB, &ab);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "init failed (no ack)");
        return ESP_ERR_NOT_FOUND;
    }
    err = cs43131_read(CS_REG_DEVID_CD, &cd);
    if (err == ESP_OK) {
        err = cs43131_read(CS_REG_DEVID_E, &e);
    }
    if (err == ESP_OK) {
        err = cs43131_read(CS_REG_REVID, &revision);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "init failed (id read rc=%s)", esp_err_to_name(err));
        return err;
    }
    uint32_t id = ((uint32_t)ab << 12) | ((uint32_t)cd << 4) | (e >> 4);
    if (ab != ID_AB || cd != ID_CD || (e >> 4) != ID_E_DIGIT) {
        ESP_LOGE(TAG, "init failed (wrong id 0x%05" PRIX32 ")", id);
        return ESP_ERR_INVALID_RESPONSE;
    }
    ESP_LOGI(TAG, "id=0x%05" PRIX32 " rev=%02X", id, revision);
    return ESP_OK;
}

static esp_err_t start_crystal(void)
{
    uint8_t stale = 0;
    esp_err_t err = cs43131_write(CS_REG_XTAL_IBIAS, XTAL_IBIAS_12UA5);
    if (err == ESP_OK) {
        err = cs43131_read(CS_REG_INT_STATUS_1, &stale);
    }
    if (err == ESP_OK) {
        err = cs43131_write(CS_REG_INT_MASK_1, INT_MASK_1_CLOCKS);
    }
    if (err == ESP_OK) {
        err = cs43131_pdn(0, CS_PDN_XTAL); // only the crystal on
    }
    if (err == ESP_OK) {
        err = cs43131_wait_status(CS_INT1_XTAL_READY, CS_INT1_XTAL_ERROR);
    }
    return err;
}

static esp_err_t configure(void)
{
    // First of all: the reset values select 1.73 V and HV mode. Neither is ever
    // used, and both registers only matter once the amplifier is powered.
    esp_err_t err = cs43131_write(CS_REG_CLASS_H, CLASS_H_ADAPTIVE_NO_HV);
    if (err == ESP_OK) {
        err = cs43131_write_gain(cs43131_state.gain);
    }
    if (err == ESP_OK) {
        err = start_crystal();
    }
    if (err == ESP_OK) {
        const cs43131_reg_t path[] = {
            {CS_REG_PCM_FILTER, PCM_FILTER_HIGH_PASS},
            {CS_REG_PCM_CTL2, 0x00},
            {CS_REG_HP_DETECT, HP_DETECT_SETUP},
        };
        err = cs43131_write_list(path, sizeof(path) / sizeof(path[0]));
    }
    if (err == ESP_OK) {
        err = cs43131_write_volume(cs43131_state.volume_steps);
    }
    if (err == ESP_OK) {
        err = cs43131_write_mute(cs43131_state.muted);
    }
    if (err == ESP_OK) {
        err = cs43131_apply_format(DEFAULT_RATE, DEFAULT_BITS);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "init failed (configure rc=%s)", esp_err_to_name(err));
    }
    return err;
}

static esp_err_t power_up(void)
{
    esp_err_t err = aka_cs43131_port_open();
    if (err == ESP_OK) {
        err = pins_on();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "init failed (power-up rc=%s)", esp_err_to_name(err));
        return err;
    }
    cs43131_state = (cs43131_state_t){
        .volume_steps = cs43131_volume_steps(AKA_CS43131_VOLUME_DEFAULT_DB),
        .gain = AKA_CS43131_GAIN_HIGH,
        .pdn = CS_PDN_ALL, // reset value of the register
    };
    err = identify();
    if (err == ESP_OK) {
        err = configure();
    }
    return err;
}

esp_err_t aka_cs43131_init(void)
{
    aka_cs43131_port_lock();
    esp_err_t err = ESP_OK;
    if (!cs43131_state.on) {
        err = power_up();
        if (err == ESP_OK) {
            cs43131_state.on = true;
        } else {
            esp_err_t off = pins_off();
            if (off != ESP_OK) {
                ESP_LOGE(TAG, "power off rc=%s", esp_err_to_name(off));
            }
            cs43131_state = (cs43131_state_t){0};
        }
    }
    aka_cs43131_port_unlock();
    return err;
}

// Every step runs even if an earlier one failed: the rail must end up off.
static esp_err_t shut_down(void)
{
    esp_err_t err = cs43131_write_mute(true);
    if (cs43131_state.output_on) {
        keep_first(&err, cs43131_output_stop());
    }
    // The clock moves to the RC oscillator before the PLL stops: without a
    // clock the control port is dead until the next reset.
    keep_first(&err, cs43131_use_rc_clock());
    const cs43131_reg_t clocks_off[] = {
        {CS_REG_PLL_START, 0x00},
        {CS_REG_PDN, CS_PDN_ALL},
    };
    keep_first(&err, cs43131_write_list(clocks_off, sizeof(clocks_off) / sizeof(clocks_off[0])));
    keep_first(&err, pins_off());
    return err;
}

esp_err_t aka_cs43131_power_down(void)
{
    aka_cs43131_port_lock();
    esp_err_t err = ESP_OK;
    if (cs43131_state.on) {
        err = shut_down();
        cs43131_state = (cs43131_state_t){0};
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "power down rc=%s", esp_err_to_name(err));
        }
    }
    aka_cs43131_port_unlock();
    return err;
}

esp_err_t cs43131_dump_register(uint32_t reg, uint8_t *value)
{
    aka_cs43131_port_lock();
    esp_err_t err = cs43131_state.on ? cs43131_read(reg, value) : ESP_ERR_INVALID_STATE;
    aka_cs43131_port_unlock();
    return err;
}

AKA_MODULE(cs43131, aka_cs43131_init, DAC_PRIORITY);
AKA_SHUTDOWN(cs43131, aka_cs43131_power_down, DAC_OFF_PRIORITY);

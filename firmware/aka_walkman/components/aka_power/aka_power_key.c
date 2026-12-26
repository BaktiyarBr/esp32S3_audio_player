// The power key state machine. Plain C, tested on the host.
#include "aka_power_priv.h"
#include "esp_log.h"

static const char *TAG = "power";

static void post_key(aka_event_id_t id, uint32_t hold_ms)
{
    const aka_event_pwr_key_t payload = {.hold_ms = hold_ms};
    aka_power_port_post(id, &payload, sizeof(payload));
}

aka_power_key_t aka_power_key_init(bool pin_low)
{
    return (aka_power_key_t){.boot_press = pin_low};
}

aka_power_key_t aka_power_key_update(aka_power_key_t key, bool pin_low, uint32_t now_ms)
{
    if (key.boot_press) {
        return (aka_power_key_t){.boot_press = pin_low};
    }
    if (!key.pressed) {
        if (!pin_low) {
            return key;
        }
        post_key(AKA_EVENT_PWR_KEY_DOWN, 0);
        return (aka_power_key_t){.pressed = true, .down_ms = now_ms};
    }

    aka_power_key_t next = key;
    const uint32_t held_ms = now_ms - key.down_ms;
    if (!key.off_sent && held_ms >= AKA_POWER_HOLD_OFF_MS) {
        next.off_sent = true;
        ESP_LOGI(TAG, "hold %d ms, powering off", AKA_POWER_HOLD_OFF_MS);
        const esp_err_t err = aka_power_off(false);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "power off rc=%s", esp_err_to_name(err));
        }
    }
    if (!pin_low) {
        post_key(AKA_EVENT_PWR_KEY_UP, held_ms);
        return (aka_power_key_t){0};
    }
    return next;
}

uint32_t aka_power_key_wait_ms(aka_power_key_t key, uint32_t now_ms)
{
    if (!key.pressed || key.off_sent) {
        return AKA_POWER_NO_DEADLINE;
    }
    const uint32_t held_ms = now_ms - key.down_ms;
    return held_ms < AKA_POWER_HOLD_OFF_MS ? AKA_POWER_HOLD_OFF_MS - held_ms : 0;
}

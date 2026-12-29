// One battery reading, turned into log lines and events. Plain C, tested on the
// host.
#include "aka_power_priv.h"
#include "esp_log.h"

static const char *TAG = "power";

static void post_battery(aka_event_id_t id, aka_power_status_t status)
{
    const aka_event_batt_t payload = {.soc_percent = status.soc_percent,
                                      .millivolts = status.millivolts};
    aka_power_port_post(id, &payload, sizeof(payload));
}

aka_power_battery_t aka_power_monitor_poll(aka_power_battery_t battery, aka_power_read_fn read,
                                           void *context)
{
    const aka_power_battery_step_t step =
        aka_power_battery_update(battery, aka_power_gauge_read(read, context));
    const aka_power_status_t status = step.battery.status;

    if (step.gauge_lost) {
        ESP_LOGW(TAG, "fuel gauge missing");
    }
    if (step.charge_changed) {
        const aka_event_charge_t payload = {.state = status.state,
                                            .soc_percent = status.soc_percent};
        aka_power_port_post(AKA_EVENT_CHARGE_CHANGED, &payload, sizeof(payload));
    }
    if (step.low) {
        post_battery(AKA_EVENT_BATT_LOW, status);
    }
    if (step.critical) {
        post_battery(AKA_EVENT_BATT_CRITICAL, status);
    }
    return step.battery;
}

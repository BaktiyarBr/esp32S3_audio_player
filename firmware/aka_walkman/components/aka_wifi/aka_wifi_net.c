// What needs an address: the name walkman.local (mDNS) and the clock (NTP).
// Both start with each connection and are freed when it goes.
#include <stdatomic.h>
#include <sys/time.h>
#include <time.h>

#include "aka_events.h"
#include "aka_wifi_priv.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "mdns.h"

#define TAG AKA_WIFI_TAG
#define NTP_SERVER "pool.ntp.org"
#define HOSTNAME "walkman"
#define INSTANCE "aka_walkman"
#define HTTP_PORT 80

static atomic_bool synced; // at least once since the start

// Runs on the TCP/IP task.
static void on_sync(struct timeval *now)
{
    atomic_store(&synced, true);
    const aka_event_time_t payload = {.unix_seconds = (int64_t)now->tv_sec};
    const esp_err_t err = esp_event_post(AKA_EVENT, AKA_EVENT_TIME_SYNCED, &payload,
                                         sizeof(payload), 0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "time not posted rc=%s", esp_err_to_name(err));
    }
    ESP_LOGI(TAG, "time synced");
}

bool aka_wifi_port_time(int64_t *unix_seconds)
{
    *unix_seconds = (int64_t)time(NULL);
    return atomic_load(&synced);
}

static esp_err_t advertise(void)
{
    esp_err_t err = mdns_init();
    if (err != ESP_OK) {
        return err;
    }
    err = mdns_hostname_set(HOSTNAME);
    if (err == ESP_OK) {
        err = mdns_instance_name_set(INSTANCE);
    }
    if (err == ESP_OK) {
        err = mdns_service_add(NULL, "_http", "_tcp", HTTP_PORT, NULL, 0);
    }
    if (err != ESP_OK) {
        mdns_free();
    }
    return err;
}

void aka_wifi_port_services(bool on)
{
    static bool advertised;
    static bool asking_time;
    if (!on) {
        if (advertised) {
            mdns_free();
            advertised = false;
        }
        if (asking_time) {
            esp_netif_sntp_deinit();
            asking_time = false;
        }
        return;
    }
    if (!advertised) {
        const esp_err_t err = advertise();
        advertised = err == ESP_OK;
        if (!advertised) {
            ESP_LOGE(TAG, "mdns rc=%s", esp_err_to_name(err));
        }
    }
    if (!asking_time) {
        esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG(NTP_SERVER);
        config.sync_cb = on_sync;
        const esp_err_t err = esp_netif_sntp_init(&config);
        asking_time = err == ESP_OK;
        if (!asking_time) {
            ESP_LOGE(TAG, "ntp rc=%s", esp_err_to_name(err));
        }
    }
}

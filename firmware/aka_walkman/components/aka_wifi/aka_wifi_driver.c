// The radio on the board: esp_wifi and its network interfaces. The driver is
// started on first use and freed again when Wi-Fi goes off. Passwords stay in
// RAM (WIFI_STORAGE_RAM): the only copy in flash is aka_wifi_store's.
#include <stdio.h>
#include <string.h>

#include "aka_wifi_board.h"
#include "aka_wifi_priv.h"
#if CONFIG_BT_ENABLED
#include "esp_bt.h"
#endif
#include "esp_check.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_pm.h"
#include "esp_random.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

#define TAG AKA_WIFI_TAG
#define HOSTNAME "walkman"
#define AP_CHANNEL 1
// Turning the radio off destroys the network interfaces while sockets may still
// hold received data. Without the copy that data lies in the driver's buffers and
// is given back through the destroyed interface when the socket is read or
// closed: a jump to address 0.
#if !CONFIG_LWIP_L2_TO_L3_COPY
#error "turning Wi-Fi off needs CONFIG_LWIP_L2_TO_L3_COPY: remove sdkconfig and build again"
#endif
// Per channel: longer than a beacon interval of 204.8 ms, so that a network is
// heard even when its answer to the probe is lost or withheld.
#define LONG_DWELL_MS 300
#define AP_CLIENTS_MAX 4

static esp_netif_t *sta_netif;
static esp_netif_t *ap_netif;
// The last scan: written by the Wi-Fi task, read by the portal, behind the lock.
static aka_wifi_seen_t seen[AKA_WIFI_SEEN_MAX];
static int seen_count;
// Set by a leave, cleared by its event or by the next address.
static volatile bool leaving;

// Held while Wi-Fi is wanted (aka_wifi_port_awake).
static esp_pm_lock_handle_t awake;
static bool awake_held;

void aka_wifi_port_awake(bool on)
{
    if (on == awake_held) {
        return;
    }
    if (awake == NULL) {
        const esp_err_t made = esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "aka_wifi", &awake);
        if (made != ESP_OK) {
            ESP_LOGW(TAG, "sleep lock rc=%s", esp_err_to_name(made));
            return;
        }
    }
    const esp_err_t err = on ? esp_pm_lock_acquire(awake) : esp_pm_lock_release(awake);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "sleep lock rc=%s", esp_err_to_name(err));
        return;
    }
    awake_held = on;
}

static bool refused(uint8_t reason)
{
    return reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT || reason == WIFI_REASON_HANDSHAKE_TIMEOUT
           || reason == WIFI_REASON_AUTH_FAIL || reason == WIFI_REASON_MIC_FAILURE;
}

// Runs on the event loop task: only tells the Wi-Fi task.
static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    aka_wifi_msg_t msg = {0};
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        leaving = false;
        msg.type = AKA_WIFI_MSG_UP;
        msg.number = ((const ip_event_got_ip_t *)data)->ip_info.ip.addr;
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        msg.type = AKA_WIFI_MSG_SCANNED;
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const uint8_t reason = ((const wifi_event_sta_disconnected_t *)data)->reason;
        if (reason == WIFI_REASON_ASSOC_LEAVE && leaving) {
            leaving = false;
            return; // left on purpose: not an answer to the join that follows
        }
        msg.type = AKA_WIFI_MSG_DOWN;
        msg.number = reason;
        msg.flag = refused(reason);
    } else {
        return;
    }
    if (aka_wifi_send(&msg) != ESP_OK) {
        ESP_LOGE(TAG, "event %d lost", (int)id);
    }
}

// Once: the parts that stay when the radio goes off.
static esp_err_t prepare(void)
{
    static bool done;
    if (done) {
        return ESP_OK;
    }
    ESP_RETURN_ON_ERROR(nvs_flash_init(), TAG, "nvs"); // calibration data
    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL),
                        TAG, "events");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL),
                        TAG, "events");
    done = true;
    return ESP_OK;
}

static void destroy(esp_netif_t **netif)
{
    if (*netif != NULL) {
        esp_netif_destroy_default_wifi(*netif);
        *netif = NULL;
    }
}

static esp_err_t start_driver(void)
{
    const wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&config), TAG, "init");
    esp_err_t err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (err == ESP_OK) {
        err = esp_wifi_set_mode(WIFI_MODE_STA);
    }
    if (err == ESP_OK) {
        err = esp_wifi_start();
    }
    if (err != ESP_OK) {
        (void)esp_wifi_deinit();
    }
    return err;
}

esp_err_t aka_wifi_port_radio_on(void)
{
    ESP_RETURN_ON_ERROR(prepare(), TAG, "prepare");
    sta_netif = esp_netif_create_default_wifi_sta();
    if (sta_netif == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = esp_netif_set_hostname(sta_netif, HOSTNAME);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "hostname rc=%s", esp_err_to_name(err));
    }
    err = start_driver();
    if (err != ESP_OK) {
        destroy(&sta_netif);
    }
    return err;
}

void aka_wifi_port_radio_off(void)
{
    esp_err_t err = esp_wifi_stop();
    if (err == ESP_OK) {
        err = esp_wifi_deinit();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "stop rc=%s", esp_err_to_name(err));
    }
    destroy(&ap_netif);
    destroy(&sta_netif);
    aka_wifi_port_lock();
    seen_count = 0;
    aka_wifi_port_unlock();
}

static bool bluetooth_on(void)
{
#if CONFIG_BT_ENABLED
    return esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_ENABLED;
#else
    return false;
#endif
}

// How long every search listens on a channel from now on, the one inside a join
// too. With Bluetooth on, the driver refuses times other than its own.
static void set_dwell(bool longer)
{
    const wifi_scan_default_params_t params = {
        .scan_time.active.max = LONG_DWELL_MS,
    };
    const bool change = longer && !bluetooth_on();
    const esp_err_t err = esp_wifi_set_scan_parameters(change ? &params : NULL);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "dwell rc=%s", esp_err_to_name(err));
    }
}

esp_err_t aka_wifi_port_scan(bool longer)
{
    set_dwell(longer);
    const wifi_scan_config_t config = {.show_hidden = true};
    return esp_wifi_scan_start(&config, false);
}

void aka_wifi_driver_collect(void)
{
    uint16_t count = AKA_WIFI_SEEN_MAX;
    wifi_ap_record_t *records = heap_caps_calloc(count, sizeof(*records),
                                                 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (records == NULL) {
        ESP_LOGE(TAG, "scan: no memory");
        (void)esp_wifi_clear_ap_list();
        return;
    }
    // Strongest first; this also frees what the driver kept.
    const esp_err_t err = esp_wifi_scan_get_ap_records(&count, records);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "scan records rc=%s", esp_err_to_name(err));
        count = 0;
    }
    aka_wifi_port_lock();
    seen_count = count;
    for (int i = 0; i < seen_count; i++) {
        snprintf(seen[i].ssid, sizeof(seen[i].ssid), "%s", (const char *)records[i].ssid);
        seen[i].rssi = records[i].rssi;
        seen[i].channel = records[i].primary;
        seen[i].open = records[i].authmode == WIFI_AUTH_OPEN;
    }
    aka_wifi_port_unlock();
    heap_caps_free(records);
}

int aka_wifi_port_seen(aka_wifi_seen_t *out, int max)
{
    aka_wifi_port_lock();
    const int count = seen_count < max ? seen_count : max;
    memcpy(out, seen, (size_t)count * sizeof(*out));
    aka_wifi_port_unlock();
    return count;
}

esp_err_t aka_wifi_port_join(const char *ssid, const char *pass, int channel)
{
    wifi_config_t config = {0};
    // Both fields may be full, without a terminator.
    memcpy(config.sta.ssid, ssid, strnlen(ssid, sizeof(config.sta.ssid)));
    memcpy(config.sta.password, pass, strnlen(pass, sizeof(config.sta.password)));
    // On a known channel the first access point of that name will do; else all
    // channels are searched for the strongest.
    config.sta.channel = (uint8_t)channel;
    config.sta.scan_method = channel > 0 ? WIFI_FAST_SCAN : WIFI_ALL_CHANNEL_SCAN;
    config.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    // With a password, never an open network of the same name.
    config.sta.threshold.authmode = pass[0] != '\0' ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;
    config.sta.pmf_cfg.capable = true;
    config.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    (void)esp_wifi_scan_stop(); // one of the portal's may still run
    set_dwell(true);
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &config);
    return err == ESP_OK ? esp_wifi_connect() : err;
}

int aka_wifi_port_channel(void)
{
    wifi_ap_record_t joined;
    return esp_wifi_sta_get_ap_info(&joined) == ESP_OK ? joined.primary : 0;
}

void aka_wifi_port_leave(void)
{
    leaving = true;
    const esp_err_t err = esp_wifi_disconnect();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "disconnect rc=%s", esp_err_to_name(err));
    }
}

int aka_wifi_port_rssi(void)
{
    int rssi = 0;
    return esp_wifi_sta_get_rssi(&rssi) == ESP_OK ? rssi : 0;
}

static esp_err_t configure_ap(const char *ssid, const char *pass)
{
    wifi_config_t config = {0};
    const size_t length = strnlen(ssid, sizeof(config.ap.ssid));
    memcpy(config.ap.ssid, ssid, length);
    config.ap.ssid_len = (uint8_t)length;
    memcpy(config.ap.password, pass, strnlen(pass, sizeof(config.ap.password) - 1));
    config.ap.authmode = WIFI_AUTH_WPA2_PSK;
    config.ap.channel = AP_CHANNEL; // follows the joined network later
    config.ap.max_connection = AP_CLIENTS_MAX;
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_APSTA), TAG, "ap mode");
    return esp_wifi_set_config(WIFI_IF_AP, &config);
}

esp_err_t aka_wifi_port_ap_on(const char *ssid, const char *pass)
{
    ap_netif = esp_netif_create_default_wifi_ap();
    if (ap_netif == NULL) {
        return ESP_ERR_NO_MEM;
    }
    aka_wifi_portal_announce(ap_netif);
    esp_err_t err = configure_ap(ssid, pass);
    if (err == ESP_OK) {
        err = aka_wifi_portal_start();
    }
    if (err != ESP_OK) {
        aka_wifi_port_ap_off();
    }
    return err;
}

void aka_wifi_port_ap_off(void)
{
    aka_wifi_portal_stop();
    const esp_err_t err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ap stop rc=%s", esp_err_to_name(err));
    }
    destroy(&ap_netif);
}

// Bluetooth shares the radio, and gets its turns while Wi-Fi's modem sleeps.
void aka_wifi_port_power_save(bool on)
{
    const bool sleep = on || bluetooth_on();
    const esp_err_t err = esp_wifi_set_ps(sleep ? WIFI_PS_MIN_MODEM : WIFI_PS_NONE);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "power save rc=%s", esp_err_to_name(err));
    }
}

void aka_wifi_port_ap_name(char out[AKA_WIFI_AP_SSID_BYTES])
{
    uint8_t mac[6] = {0};
    const esp_err_t err = esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "mac rc=%s", esp_err_to_name(err));
    }
    snprintf(out, AKA_WIFI_AP_SSID_BYTES, "aka_walkman-%02X%02X", mac[4], mac[5]);
}

uint32_t aka_wifi_port_random(void)
{
    return esp_random(); // the radio is on: true random numbers
}

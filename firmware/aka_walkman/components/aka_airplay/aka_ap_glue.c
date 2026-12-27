// The parts of upstream's firmware that aka_airplay does not compile (settings,
// DAC, playback events, Wi-Fi), as far as the rest of upstream calls them.
// Everything here runs on upstream's tasks, so it only answers from memory or
// sends the control task a message.
#include <stdio.h>
#include <string.h>

#include "aka_ap_glue.h"
#include "aka_ap_volume.h"
#include "aka_dsp.h"
#include "dac.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "settings.h"
#include "wifi.h"

#define TAG "airplay"
// walkman.local is the player's name on the network (aka_wifi); upstream sets
// the mDNS host name too, so it gets the same one.
#define HOSTNAME "walkman"

static char device_name[AKA_AP_DEVICE_NAME_MAX + 1];

void aka_ap_glue_set_name(const char *name)
{
    snprintf(device_name, sizeof(device_name), "%s", name);
}

static void post_value(aka_ap_msg_type_t type, int value)
{
    const aka_ap_msg_t msg = {.type = type, .value = value};
    aka_ap_ctrl_post(&msg);
}

void aka_airplay_unsupported(const char *what)
{
    ESP_LOGW(TAG, "unsupported %s", what);
}

// ---------------- settings.h ----------------

esp_err_t settings_get_device_name(char *name, size_t len)
{
    snprintf(name, len, "%s", device_name);
    return ESP_OK;
}

void settings_device_name_to_hostname(const char *name, char *out, size_t out_len)
{
    (void)name;
    snprintf(out, out_len, "%s", HOSTNAME);
}

// Asked once for every connection, and told to the sender as the slider's place.
esp_err_t settings_get_volume(float *volume_db)
{
    *volume_db = aka_ap_volume_airplay_db(aka_dsp_volume());
    post_value(AKA_AP_MSG_SENDER, 0);
    return ESP_OK;
}

esp_err_t settings_set_volume(float volume_db)
{
    post_value(AKA_AP_MSG_VOLUME, aka_ap_volume_percent(volume_db));
    return ESP_OK;
}

esp_err_t settings_persist_volume(void)
{
    return ESP_OK; // the player keeps its own volume
}

bool settings_airplay_v1(void)
{
    return false;
}

// ---------------- dac.h ----------------

// Upstream sets its DAC to the connection's volume when a stream starts. The
// player's volume is already what the sender was told.
void dac_set_volume(float volume_db)
{
    (void)volume_db;
}

// ---------------- playback_events.h ----------------

void playback_events_emit(playback_source_t source, playback_event_t event,
                          const playback_event_data_t *data)
{
    (void)source;
    aka_ap_msg_t msg = {0};
    switch (event) {
    case PLAYBACK_EVENT_PLAYING:
        msg.type = AKA_AP_MSG_PLAYING;
        break;
    case PLAYBACK_EVENT_PAUSED:
        msg.type = AKA_AP_MSG_PAUSED;
        break;
    case PLAYBACK_EVENT_DISCONNECTED:
        msg.type = AKA_AP_MSG_DISCONNECTED;
        break;
    case PLAYBACK_EVENT_METADATA:
        if (data == NULL) {
            return;
        }
        msg.type = AKA_AP_MSG_METADATA;
        msg.meta = data->metadata;
        break;
    default:
        return; // a connection alone changes nothing that is shown or heard
    }
    aka_ap_ctrl_post(&msg);
}

// ---------------- wifi.h ----------------

// The device id of the mDNS records and /info. It is never logged.
void wifi_get_mac_str(char *mac_str, size_t len)
{
    uint8_t mac[6] = {0};
    const esp_err_t err = esp_read_mac(mac, ESP_MAC_WIFI_STA);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "device id rc=%s", esp_err_to_name(err));
    }
    snprintf(mac_str, len, "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3],
             mac[4], mac[5]);
}

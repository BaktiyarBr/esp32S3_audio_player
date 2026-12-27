// Who wants Wi-Fi: `wifi connect` (or the settings row), the holders of
// aka_wifi_acquire(), and the setup mode. Each message changes one of these and
// reconcile() then brings the radio and the access point in line. Joining is in
// aka_wifi_join.c. Plain C, tested on the host.
#include <string.h>

#include "aka_wifi_state.h"
#include "esp_log.h"

#define TAG AKA_WIFI_TAG

aka_wifi_core_t aka_wifi_core;
// What aka_wifi_core_status() hands out, behind the port's lock.
static aka_wifi_status_t published;

static void publish(void)
{
    aka_wifi_port_lock();
    published = aka_wifi_core.status;
    aka_wifi_port_unlock();
}

aka_wifi_status_t aka_wifi_core_status(void)
{
    aka_wifi_port_lock();
    const aka_wifi_status_t status = published;
    aka_wifi_port_unlock();
    return status;
}

void aka_wifi_core_reset(void)
{
    memset(&aka_wifi_core, 0, sizeof(aka_wifi_core));
    aka_wifi_core.deadline = AKA_WIFI_NO_DEADLINE;
    publish();
}

uint32_t aka_wifi_core_deadline(void)
{
    return aka_wifi_core.deadline;
}

static int held(void)
{
    int count = 0;
    for (int i = 0; i < AKA_WIFI_HOLDS_MAX; i++) {
        count += aka_wifi_core.holds[i].count;
    }
    return count;
}

static void hold(const char *reason)
{
    int free_slot = -1;
    for (int i = 0; i < AKA_WIFI_HOLDS_MAX; i++) {
        aka_wifi_hold_t *entry = &aka_wifi_core.holds[i];
        if (entry->count > 0 && strcmp(entry->reason, reason) == 0) {
            entry->count++;
            return;
        }
        if (entry->count == 0 && free_slot < 0) {
            free_slot = i;
        }
    }
    if (free_slot < 0) {
        ESP_LOGE(TAG, "acquire %s: too many reasons", reason);
        return;
    }
    aka_wifi_hold_t *entry = &aka_wifi_core.holds[free_slot];
    strncpy(entry->reason, reason, AKA_WIFI_REASON_MAX);
    entry->reason[AKA_WIFI_REASON_MAX] = '\0';
    entry->count = 1;
}

static void unhold(const char *reason)
{
    for (int i = 0; i < AKA_WIFI_HOLDS_MAX; i++) {
        aka_wifi_hold_t *entry = &aka_wifi_core.holds[i];
        if (entry->count > 0 && strcmp(entry->reason, reason) == 0) {
            entry->count--;
            return;
        }
    }
    ESP_LOGW(TAG, "release %s: not held", reason);
}

static bool nothing_saved(void)
{
    aka_wifi_network_t list[AKA_WIFI_NETWORKS_MAX];
    return aka_wifi_store_list(list) == 0;
}

static bool ap_wanted(void)
{
    if (aka_wifi_core.off) {
        return false;
    }
    // In a network mode that asks for Wi-Fi with nothing saved: the portal.
    return aka_wifi_core.setup
           || (aka_wifi_core.network_mode && held() > 0 && nothing_saved());
}

static bool sta_wanted(void)
{
    return !aka_wifi_core.off && (aka_wifi_core.manual || held() > 0);
}

static void ap_on(void)
{
    char pass[AKA_WIFI_AP_PASS_DIGITS + 1];
    for (int i = 0; i < AKA_WIFI_AP_PASS_DIGITS; i++) {
        pass[i] = (char)('0' + aka_wifi_port_random() % 10);
    }
    pass[AKA_WIFI_AP_PASS_DIGITS] = '\0';
    aka_wifi_status_t *status = &aka_wifi_core.status;
    aka_wifi_port_ap_name(status->ap_ssid);
    const esp_err_t err = aka_wifi_port_ap_on(status->ap_ssid, pass);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ap rc=%s", esp_err_to_name(err));
        aka_wifi_core.deadline = aka_wifi_core.now + AKA_WIFI_RETRY_MS;
        return;
    }
    status->ap = true;
    ESP_LOGI(TAG, "ap ssid=%s", status->ap_ssid); // never the password
    aka_wifi_port_setup_screen(status->ap_ssid, pass);
    const esp_err_t scan = aka_wifi_port_scan(false); // for the portal's list
    if (scan != ESP_OK) {
        ESP_LOGW(TAG, "scan rc=%s", esp_err_to_name(scan));
    }
}

static void ap_off(void)
{
    aka_wifi_port_ap_off();
    aka_wifi_port_setup_screen(NULL, NULL);
    aka_wifi_core.status.ap = false;
    aka_wifi_core.chosen = false;
    ESP_LOGI(TAG, "ap off");
}

static void radio_off(void)
{
    if (aka_wifi_core.status.ap) {
        ap_off();
    }
    aka_wifi_join_stop();
    aka_wifi_port_radio_off();
    aka_wifi_core.radio = false;
    aka_wifi_core.status.state = AKA_WIFI_OFF;
    aka_wifi_core.deadline = AKA_WIFI_NO_DEADLINE;
    ESP_LOGI(TAG, "off");
}

static bool radio_on(void)
{
    const esp_err_t err = aka_wifi_port_radio_on();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "start rc=%s", esp_err_to_name(err));
        aka_wifi_core.status.failure = AKA_WIFI_FAIL_OTHER;
        aka_wifi_core.status.rounds++;
        aka_wifi_core.deadline = aka_wifi_core.now + AKA_WIFI_RETRY_MS;
        return false;
    }
    aka_wifi_core.radio = true;
    return true;
}

static void reconcile(void)
{
    const bool ap = ap_wanted();
    const bool sta = sta_wanted();
    if ((ap || sta) != aka_wifi_core.wanted) {
        aka_wifi_core.wanted = ap || sta;
        aka_wifi_port_wanted(aka_wifi_core.wanted);
    }
    if (!ap && !sta) {
        if (aka_wifi_core.radio) {
            radio_off();
        }
        aka_wifi_core.status.state = AKA_WIFI_OFF;
        aka_wifi_core.deadline = AKA_WIFI_NO_DEADLINE;
        aka_wifi_port_awake(false); // after the radio is off
        return;
    }
    aka_wifi_port_awake(true); // before the radio starts, and while a retry waits
    if (!aka_wifi_core.radio && !radio_on()) {
        return;
    }
    if (ap && !aka_wifi_core.status.ap) {
        ap_on();
    } else if (!ap && aka_wifi_core.status.ap) {
        ap_off();
    }
    // With the access point up only the portal's choice is joined: hopping
    // between channels would throw the phone off, and the portal must not be
    // there for the home network too.
    if ((!sta || aka_wifi_core.status.ap) && !aka_wifi_core.chosen) {
        aka_wifi_join_stop();
    } else if (sta && !aka_wifi_core.status.ap
               && aka_wifi_core.phase == AKA_WIFI_PHASE_IDLE) {
        aka_wifi_join_round();
    }
}

static void mode_changed(bool network_mode)
{
    aka_wifi_core.network_mode = network_mode;
    // `wifi connect` and `wifi off` hold until the mode changes. A finished
    // setup stays connected.
    aka_wifi_core.manual = aka_wifi_core.keep_after_setup;
    aka_wifi_core.keep_after_setup = false;
    aka_wifi_core.off = false;
}

static void apply(const aka_wifi_msg_t *msg)
{
    switch (msg->type) {
    case AKA_WIFI_MSG_CONNECT:
        aka_wifi_core.manual = true;
        aka_wifi_core.off = false;
        if (!aka_wifi_core.setup && nothing_saved()) {
            aka_wifi_port_notice("No saved Wi-Fi");
        }
        aka_wifi_join_now();
        break;
    case AKA_WIFI_MSG_OFF:
        aka_wifi_core.manual = false;
        aka_wifi_core.off = true;
        if (aka_wifi_core.setup) {
            // Or the player would stay in a setup mode with no portal.
            aka_wifi_port_leave_setup();
        }
        break;
    case AKA_WIFI_MSG_ACQUIRE:
        hold(msg->text);
        aka_wifi_core.off = false;
        break;
    case AKA_WIFI_MSG_RELEASE:
        unhold(msg->text);
        break;
    case AKA_WIFI_MSG_MODE:
        mode_changed(msg->flag);
        break;
    case AKA_WIFI_MSG_SETUP_ON:
        aka_wifi_core.setup = true;
        aka_wifi_core.off = false;
        break;
    case AKA_WIFI_MSG_SETUP_OFF:
        aka_wifi_core.setup = false;
        break;
    case AKA_WIFI_MSG_CHOSEN:
        aka_wifi_join_chosen(msg->text, msg->pass);
        break;
    case AKA_WIFI_MSG_SAVED:
        aka_wifi_join_saved_changed();
        break;
    case AKA_WIFI_MSG_SCANNED:
        aka_wifi_join_scanned();
        break;
    case AKA_WIFI_MSG_UP:
        aka_wifi_join_up(msg->number);
        break;
    case AKA_WIFI_MSG_DOWN:
        aka_wifi_join_down((int)msg->number, msg->flag);
        break;
    case AKA_WIFI_MSG_STREAM:
        aka_wifi_core.streams += msg->flag ? 1 : (aka_wifi_core.streams > 0 ? -1 : 0);
        if (aka_wifi_core.radio && !aka_wifi_core.status.ap) {
            aka_wifi_port_power_save(aka_wifi_core.streams == 0);
        }
        break;
    case AKA_WIFI_MSG_TICK:
        if (aka_wifi_core.deadline != AKA_WIFI_NO_DEADLINE
            && (int32_t)(aka_wifi_core.now - aka_wifi_core.deadline) >= 0) {
            aka_wifi_join_timeout();
        }
        break;
    }
}

void aka_wifi_core_handle(const aka_wifi_msg_t *msg, uint32_t now_ms)
{
    aka_wifi_core.now = now_ms;
    apply(msg);
    reconcile();
    publish();
}

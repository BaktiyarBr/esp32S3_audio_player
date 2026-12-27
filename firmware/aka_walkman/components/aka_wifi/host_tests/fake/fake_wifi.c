#include "fake_wifi.h"

#include <stdio.h>
#include <string.h>

#include "aka_settings.h"
#include "aka_wifi_mask.h"

#define SLOTS 16
#define VALUE_BYTES 128

fake_wifi_t fake;
uint32_t fake_now;

static struct {
    char key[AKA_EVENT_SETTING_KEY_LEN];
    char value[VALUE_BYTES];
} stored[SLOTS];
static int locks;

static char *slot(const char *key)
{
    for (int i = 0; i < SLOTS; i++) {
        if (stored[i].key[0] == '\0') {
            snprintf(stored[i].key, sizeof(stored[i].key), "%s", key);
        }
        if (strcmp(stored[i].key, key) == 0) {
            return stored[i].value;
        }
    }
    return NULL;
}

esp_err_t aka_settings_get_str(const char *key, char *out, size_t size)
{
    snprintf(out, size, "%s", slot(key));
    return ESP_OK;
}

esp_err_t aka_settings_set_str(const char *key, const char *value)
{
    fake.settings_writes++;
    snprintf(slot(key), VALUE_BYTES, "%s", value);
    return ESP_OK;
}

void fake_reset(void)
{
    memset(&fake, 0, sizeof(fake));
    memset(stored, 0, sizeof(stored));
    fake_now = 0;
    aka_wifi_core_reset();
}

void fake_in_reach(const char *first, const char *second)
{
    memset(fake.seen, 0, sizeof(fake.seen));
    fake.seen_count = 0;
    const char *const names[] = {first, second};
    for (int i = 0; i < 2; i++) {
        if (names[i] != NULL) {
            fake.seen[fake.seen_count].channel = 6;
            snprintf(fake.seen[fake.seen_count++].ssid, AKA_WIFI_SSID_MAX + 1, "%s", names[i]);
        }
    }
}

static void deliver(aka_wifi_msg_t msg)
{
    aka_wifi_core_handle(&msg, fake_now);
}

void fake_send(aka_wifi_msg_type_t type)
{
    deliver((aka_wifi_msg_t){.type = type});
}

void fake_reason(aka_wifi_msg_type_t type, const char *reason)
{
    aka_wifi_msg_t msg = {.type = type};
    snprintf(msg.text, sizeof(msg.text), "%s", reason);
    deliver(msg);
}

void fake_mode(bool network_mode)
{
    deliver((aka_wifi_msg_t){.type = AKA_WIFI_MSG_MODE, .flag = network_mode});
}

void fake_scanned(void)
{
    fake_send(AKA_WIFI_MSG_SCANNED);
}

void fake_joined(void)
{
    deliver((aka_wifi_msg_t){.type = AKA_WIFI_MSG_UP, .number = 0x2a01a8c0}); // 192.168.1.42
}

void fake_refused(void)
{
    deliver((aka_wifi_msg_t){.type = AKA_WIFI_MSG_DOWN, .number = 15, .flag = true});
}

void fake_down(int reason)
{
    deliver((aka_wifi_msg_t){.type = AKA_WIFI_MSG_DOWN, .number = reason});
}

void fake_lost(void)
{
    deliver((aka_wifi_msg_t){.type = AKA_WIFI_MSG_DOWN, .number = 200});
}

void fake_after(uint32_t ms)
{
    fake_now += ms;
    const uint32_t deadline = aka_wifi_core_deadline();
    if (deadline != AKA_WIFI_NO_DEADLINE && fake_now >= deadline) {
        fake_send(AKA_WIFI_MSG_TICK);
    }
}

// ---------------- the port ----------------

void aka_wifi_port_awake(bool on)
{
    fake.awake = on;
}

esp_err_t aka_wifi_port_radio_on(void)
{
    fake.awake_at_start = fake.awake;
    if (fake.radio_result == ESP_OK) {
        fake.radio_on++;
        fake.radio = true;
    }
    return fake.radio_result;
}

void aka_wifi_port_radio_off(void)
{
    fake.radio_off++;
    fake.radio = false;
}

esp_err_t aka_wifi_port_scan(bool longer)
{
    fake.scans++;
    fake.scan_longer = longer;
    return ESP_OK;
}

int aka_wifi_port_seen(aka_wifi_seen_t *out, int max)
{
    const int count = fake.seen_count < max ? fake.seen_count : max;
    memcpy(out, fake.seen, (size_t)count * sizeof(*out));
    return count;
}

int aka_wifi_port_channel(void)
{
    return fake.channel;
}

esp_err_t aka_wifi_port_join(const char *ssid, const char *pass, int channel)
{
    fake.joins++;
    fake.channel_asked = channel;
    snprintf(fake.ssid, sizeof(fake.ssid), "%s", ssid);
    snprintf(fake.pass, sizeof(fake.pass), "%s", pass);
    return ESP_OK;
}

void aka_wifi_port_leave(void)
{
    fake.leaves++;
}

int aka_wifi_port_rssi(void)
{
    return -50;
}

esp_err_t aka_wifi_port_ap_on(const char *ssid, const char *pass)
{
    (void)ssid;
    fake.ap_on++;
    fake.ap = true;
    snprintf(fake.ap_pass, sizeof(fake.ap_pass), "%s", pass);
    return ESP_OK;
}

void aka_wifi_port_ap_off(void)
{
    fake.ap_off++;
    fake.ap = false;
}

void aka_wifi_port_power_save(bool on)
{
    fake.power_save = on;
}

void aka_wifi_port_services(bool on)
{
    fake.services = on;
}

void aka_wifi_port_went_up(const char *ssid, uint32_t ip4)
{
    (void)ssid;
    (void)ip4;
    fake.went_up++;
}

void aka_wifi_port_went_down(int reason)
{
    (void)reason;
    fake.went_down++;
}

void aka_wifi_port_setup_screen(const char *ssid, const char *pass)
{
    (void)pass;
    snprintf(fake.screen, sizeof(fake.screen), "%s", ssid != NULL ? ssid : "");
}

void aka_wifi_port_ap_name(char out[AKA_WIFI_AP_SSID_BYTES])
{
    snprintf(out, AKA_WIFI_AP_SSID_BYTES, "aka_walkman-BEEF");
}

uint32_t aka_wifi_port_random(void)
{
    static uint32_t next;
    return next += 7;
}

void aka_wifi_port_notice(const char *text)
{
    snprintf(fake.notice, sizeof(fake.notice), "%s", text);
}

bool aka_wifi_port_time(int64_t *unix_seconds)
{
    *unix_seconds = 1798372800; // 2026-12-27T12:00:00Z
    return fake.synced;
}

void aka_wifi_port_wanted(bool on)
{
    fake.wanted = on;
}

void aka_wifi_port_leave_setup(void)
{
    fake.leave_setup++;
}

void aka_wifi_port_lock(void)
{
    locks++;
}

void aka_wifi_port_unlock(void)
{
    locks--;
}

void aka_wifi_port_store_lock(void)
{
    locks++;
}

void aka_wifi_port_store_unlock(void)
{
    locks--;
}

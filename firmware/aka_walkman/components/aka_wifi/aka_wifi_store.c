// The saved networks: one secret setting each, so that they are kept in NVS,
// read as "***" on the console and go with a factory reset. Plain C, tested on
// the host.
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_settings.h"
#include "aka_wifi_priv.h"
#include "esp_log.h"

#define TAG AKA_WIFI_TAG
// "<used>\n<ssid>\n<password>"
#define ENTRY_BYTES 120

AKA_SETTING(wifi_net0, STRING, "", 0, ENTRY_BYTES - 1, AKA_SETTING_SECRET);
AKA_SETTING(wifi_net1, STRING, "", 0, ENTRY_BYTES - 1, AKA_SETTING_SECRET);
AKA_SETTING(wifi_net2, STRING, "", 0, ENTRY_BYTES - 1, AKA_SETTING_SECRET);
AKA_SETTING(wifi_net3, STRING, "", 0, ENTRY_BYTES - 1, AKA_SETTING_SECRET);
AKA_SETTING(wifi_net4, STRING, "", 0, ENTRY_BYTES - 1, AKA_SETTING_SECRET);
AKA_SETTING(wifi_net5, STRING, "", 0, ENTRY_BYTES - 1, AKA_SETTING_SECRET);
AKA_SETTING(wifi_net6, STRING, "", 0, ENTRY_BYTES - 1, AKA_SETTING_SECRET);
AKA_SETTING(wifi_net7, STRING, "", 0, ENTRY_BYTES - 1, AKA_SETTING_SECRET);
// "<channel>\n<ssid>" of the network joined last.
#define LAST_KEY "wifi_last"
#define LAST_BYTES 40
#define CHANNEL_MAX 14
AKA_SETTING(wifi_last, STRING, "", 0, LAST_BYTES - 1, AKA_SETTING_SECRET);

static const char *const KEYS[AKA_WIFI_NETWORKS_MAX] = {
    "wifi_net0", "wifi_net1", "wifi_net2", "wifi_net3",
    "wifi_net4", "wifi_net5", "wifi_net6", "wifi_net7",
};

const char *aka_wifi_network_invalid(const char *ssid, const char *pass)
{
    const size_t name = ssid != NULL ? strnlen(ssid, AKA_WIFI_SSID_MAX + 1) : 0;
    if (name == 0 || name > AKA_WIFI_SSID_MAX || strchr(ssid, '\n') != NULL) {
        return "bad ssid";
    }
    const size_t length = pass != NULL ? strnlen(pass, AKA_WIFI_PASS_MAX + 1) : 0;
    if (length > AKA_WIFI_PASS_MAX) {
        return "password too long";
    }
    if (length > 0 && length < AKA_WIFI_PASS_MIN) {
        return "password too short";
    }
    return pass != NULL && strchr(pass, '\n') != NULL ? "bad password" : NULL;
}

// false for an empty or damaged slot.
static bool read_slot(int slot, aka_wifi_network_t *out)
{
    char entry[ENTRY_BYTES];
    if (aka_settings_get_str(KEYS[slot], entry, sizeof(entry)) != ESP_OK) {
        return false;
    }
    char *ssid = strchr(entry, '\n');
    char *pass = ssid != NULL ? strchr(ssid + 1, '\n') : NULL;
    if (pass == NULL) {
        return false;
    }
    *ssid++ = '\0';
    *pass++ = '\0';
    if (aka_wifi_network_invalid(ssid, pass) != NULL) {
        return false;
    }
    out->used = (uint32_t)strtoul(entry, NULL, 10);
    snprintf(out->ssid, sizeof(out->ssid), "%s", ssid);
    snprintf(out->pass, sizeof(out->pass), "%s", pass);
    return true;
}

static esp_err_t write_slot(int slot, const aka_wifi_network_t *network)
{
    char entry[ENTRY_BYTES] = "";
    if (network != NULL) {
        snprintf(entry, sizeof(entry), "%" PRIu32 "\n%s\n%s", network->used, network->ssid,
                 network->pass);
    }
    const esp_err_t err = aka_settings_set_str(KEYS[slot], entry);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "save slot=%d rc=%s", slot, esp_err_to_name(err));
    }
    return err;
}

typedef struct {
    int slot_of_ssid; // -1: not saved
    int free_slot;    // -1: all taken
    int oldest_slot;
    uint32_t newest; // the highest `used`
    uint32_t used_of_ssid;
} scan_t;

static scan_t look(const char *ssid)
{
    scan_t found = {.slot_of_ssid = -1, .free_slot = -1};
    uint32_t oldest = UINT32_MAX;
    for (int slot = 0; slot < AKA_WIFI_NETWORKS_MAX; slot++) {
        aka_wifi_network_t network;
        if (!read_slot(slot, &network)) {
            found.free_slot = found.free_slot < 0 ? slot : found.free_slot;
            continue;
        }
        if (strcmp(network.ssid, ssid) == 0) {
            found.slot_of_ssid = slot;
            found.used_of_ssid = network.used;
        }
        if (network.used < oldest) {
            oldest = network.used;
            found.oldest_slot = slot;
        }
        found.newest = network.used > found.newest ? network.used : found.newest;
    }
    return found;
}

static esp_err_t put(int slot, const char *ssid, const char *pass, uint32_t used)
{
    aka_wifi_network_t network = {.used = used};
    snprintf(network.ssid, sizeof(network.ssid), "%s", ssid);
    snprintf(network.pass, sizeof(network.pass), "%s", pass);
    return write_slot(slot, &network);
}

// Lock held.
static esp_err_t add(const char *ssid, const char *pass)
{
    if (aka_wifi_network_invalid(ssid, pass) != NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    const scan_t found = look(ssid);
    int slot = found.slot_of_ssid;
    if (slot < 0) {
        slot = found.free_slot >= 0 ? found.free_slot : found.oldest_slot;
    }
    return put(slot, ssid, pass != NULL ? pass : "", found.newest + 1);
}

esp_err_t aka_wifi_store_add(const char *ssid, const char *pass)
{
    aka_wifi_port_store_lock();
    const esp_err_t err = add(ssid, pass);
    aka_wifi_port_store_unlock();
    return err;
}

int aka_wifi_store_list(aka_wifi_network_t out[AKA_WIFI_NETWORKS_MAX])
{
    int count = 0;
    for (int slot = 0; slot < AKA_WIFI_NETWORKS_MAX; slot++) {
        aka_wifi_network_t network;
        if (!read_slot(slot, &network)) {
            continue;
        }
        int at = count++;
        for (; at > 0 && out[at - 1].used < network.used; at--) {
            out[at] = out[at - 1];
        }
        out[at] = network;
    }
    return count;
}

// Lock held.
static void used(const char *ssid)
{
    const scan_t found = look(ssid);
    // The newest one already: no flash write at every connection.
    if (found.slot_of_ssid < 0 || found.used_of_ssid == found.newest) {
        return;
    }
    aka_wifi_network_t network;
    if (read_slot(found.slot_of_ssid, &network)) {
        network.used = found.newest + 1;
        (void)write_slot(found.slot_of_ssid, &network); // logged there
    }
}

void aka_wifi_store_used(const char *ssid)
{
    aka_wifi_port_store_lock();
    used(ssid);
    aka_wifi_port_store_unlock();
}

// Lock held. 0 unless `ssid` is the network the channel is kept for.
static int channel_of(const char *ssid)
{
    char entry[LAST_BYTES];
    if (aka_settings_get_str(LAST_KEY, entry, sizeof(entry)) != ESP_OK) {
        return 0;
    }
    const char *name = strchr(entry, '\n');
    if (name == NULL || strcmp(name + 1, ssid) != 0) {
        return 0;
    }
    const long channel = strtol(entry, NULL, 10);
    return channel > 0 && channel <= CHANNEL_MAX ? (int)channel : 0;
}

// Lock held. "" forgets it.
static esp_err_t write_last(const char *entry)
{
    const esp_err_t err = aka_settings_set_str(LAST_KEY, entry);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "save channel rc=%s", esp_err_to_name(err));
    }
    return err;
}

int aka_wifi_store_channel(const char *ssid)
{
    aka_wifi_port_store_lock();
    const int channel = channel_of(ssid);
    aka_wifi_port_store_unlock();
    return channel;
}

void aka_wifi_store_set_channel(const char *ssid, int channel)
{
    aka_wifi_port_store_lock();
    // No flash write at every connection, and no name that was just forgotten.
    if (channel > 0 && channel <= CHANNEL_MAX && channel != channel_of(ssid)
        && look(ssid).slot_of_ssid >= 0) {
        char entry[LAST_BYTES];
        snprintf(entry, sizeof(entry), "%d\n%s", channel, ssid);
        (void)write_last(entry); // logged there
    }
    aka_wifi_port_store_unlock();
}

// Lock held.
static esp_err_t forget(int number)
{
    aka_wifi_network_t list[AKA_WIFI_NETWORKS_MAX];
    const int count = aka_wifi_store_list(list);
    if (number < 1 || number > count) {
        return ESP_ERR_NOT_FOUND;
    }
    const scan_t found = look(list[number - 1].ssid);
    if (channel_of(list[number - 1].ssid) != 0) {
        (void)write_last(""); // its name goes too
    }
    return found.slot_of_ssid >= 0 ? write_slot(found.slot_of_ssid, NULL) : ESP_ERR_NOT_FOUND;
}

esp_err_t aka_wifi_store_forget(int number)
{
    aka_wifi_port_store_lock();
    const esp_err_t err = forget(number);
    aka_wifi_port_store_unlock();
    return err;
}

esp_err_t aka_wifi_store_forget_all(void)
{
    aka_wifi_port_store_lock();
    esp_err_t result = write_last("");
    for (int slot = 0; slot < AKA_WIFI_NETWORKS_MAX; slot++) {
        const esp_err_t err = write_slot(slot, NULL);
        result = result != ESP_OK ? result : err;
    }
    aka_wifi_port_store_unlock();
    return result;
}

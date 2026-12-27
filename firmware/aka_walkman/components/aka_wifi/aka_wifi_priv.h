// Parts of aka_wifi that only this component and its tests use. The saved
// networks (aka_wifi_store.c), the decisions (aka_wifi_core.c), the hiding of
// passwords (aka_wifi_mask.c), the portal's text work (aka_wifi_form.c,
// aka_wifi_dns.c) and the console commands are plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_wifi.h"

#define AKA_WIFI_TAG "wifi"

#define AKA_WIFI_SSID_MAX 32
#define AKA_WIFI_PASS_MIN 8
#define AKA_WIFI_PASS_MAX 63
#define AKA_WIFI_AP_PASS_DIGITS 8

// ---------------- saved networks (aka_wifi_store.c) ----------------

#define AKA_WIFI_NETWORKS_MAX 8

typedef struct {
    char ssid[AKA_WIFI_SSID_MAX + 1];
    char pass[AKA_WIFI_PASS_MAX + 1]; // "" for an open network
    uint32_t used;                    // higher: used more recently
} aka_wifi_network_t;

// NULL if the pair can be saved, else what is wrong with it.
const char *aka_wifi_network_invalid(const char *ssid, const char *pass);
// Adds the network, or gives a saved one its new password; either way it is the
// most recently used one. With no slot free, the one unused longest goes.
esp_err_t aka_wifi_store_add(const char *ssid, const char *pass);
// The most recently used first; returns how many.
int aka_wifi_store_list(aka_wifi_network_t out[AKA_WIFI_NETWORKS_MAX]);
// It was joined: the most recently used one now.
void aka_wifi_store_used(const char *ssid);
// The channel on which a network was joined last, kept for that one network only,
// so that it can be joined again without a search. 0 for any other.
void aka_wifi_store_set_channel(const char *ssid, int channel);
int aka_wifi_store_channel(const char *ssid);
// `number` as in the list, from 1. ESP_ERR_NOT_FOUND: no such entry.
esp_err_t aka_wifi_store_forget(int number);
esp_err_t aka_wifi_store_forget_all(void);

// "a.b.c.d" of an address in network byte order (aka_wifi_mask.c).
void aka_wifi_ip_text(uint32_t ip4, char *out, size_t size);

// ---------------- decisions (aka_wifi_core.c) ----------------

#define AKA_WIFI_REASON_MAX 15
#define AKA_WIFI_HOLDS_MAX 8
#define AKA_WIFI_SEEN_MAX 64 // the strongest; a weak one of ours must be in it
#define AKA_WIFI_AP_SSID_BYTES 17 // "aka_walkman-XXXX"

#define AKA_WIFI_RETRY_MS 30000
#define AKA_WIFI_JOIN_TIMEOUT_MS 10000
#define AKA_WIFI_SCAN_TIMEOUT_MS 8000
#define AKA_WIFI_JOIN_NOT_FOUND 201 // WIFI_REASON_NO_AP_FOUND
#define AKA_WIFI_NO_DEADLINE UINT32_MAX

typedef enum {
    AKA_WIFI_MSG_CONNECT,  // `wifi connect`, or the settings row
    AKA_WIFI_MSG_OFF,      // `wifi off`
    AKA_WIFI_MSG_ACQUIRE,  // text: the reason
    AKA_WIFI_MSG_RELEASE,  // text: the reason
    AKA_WIFI_MSG_MODE,     // flag: the new mode is a network mode
    AKA_WIFI_MSG_SETUP_ON, // the "setup" mode starts, and stops
    AKA_WIFI_MSG_SETUP_OFF,
    AKA_WIFI_MSG_CHOSEN,   // the portal's choice: text and pass
    AKA_WIFI_MSG_SAVED,    // the saved networks changed
    AKA_WIFI_MSG_SCANNED,  // the scan is done
    AKA_WIFI_MSG_UP,       // number: the address
    AKA_WIFI_MSG_DOWN,     // number: the driver's reason; flag: it was refused
    AKA_WIFI_MSG_STREAM,   // flag: on
    AKA_WIFI_MSG_TICK,     // a deadline has passed
} aka_wifi_msg_type_t;

typedef struct {
    aka_wifi_msg_type_t type;
    bool flag;
    uint32_t number;
    char text[AKA_WIFI_SSID_MAX + 1];
    char pass[AKA_WIFI_PASS_MAX + 1];
} aka_wifi_msg_t;

typedef enum {
    AKA_WIFI_OFF,
    AKA_WIFI_CONNECTING,
    AKA_WIFI_UP,
} aka_wifi_state_t;

typedef enum {
    AKA_WIFI_FAIL_NONE,
    AKA_WIFI_FAIL_NO_NETWORKS, // nothing is saved
    AKA_WIFI_FAIL_NOT_FOUND,   // no saved network is there
    AKA_WIFI_FAIL_AUTH,        // the password was refused
    AKA_WIFI_FAIL_OTHER,
} aka_wifi_failure_t;

typedef struct {
    aka_wifi_state_t state;
    char ssid[AKA_WIFI_SSID_MAX + 1]; // joined or being joined
    uint32_t ip4;                     // network byte order
    bool ap;                          // the setup access point is up
    char ap_ssid[AKA_WIFI_AP_SSID_BYTES];
    aka_wifi_failure_t failure; // of the last round
    uint32_t rounds;            // rounds that found no way in, ever
} aka_wifi_status_t;

typedef struct {
    char ssid[AKA_WIFI_SSID_MAX + 1]; // "" for a hidden network
    int8_t rssi;
    bool open;
    uint8_t channel;
} aka_wifi_seen_t;

// Start of the program, and each host test.
void aka_wifi_core_reset(void);
// From one task only.
void aka_wifi_core_handle(const aka_wifi_msg_t *msg, uint32_t now_ms);
// When a TICK is due, or AKA_WIFI_NO_DEADLINE.
uint32_t aka_wifi_core_deadline(void);
// From any task.
aka_wifi_status_t aka_wifi_core_status(void);

// ---------------- what the core asks of the board ----------------

// The radio and its memory. Off also ends a join and the access point.
esp_err_t aka_wifi_port_radio_on(void);
void aka_wifi_port_radio_off(void);
// While on, the player does not light-sleep: a sleep would stop the radio, also
// halfway through its start, and stretch the wait before a retry, which counts
// ticks that stand still while asleep.
void aka_wifi_port_awake(bool on);
// Answered by AKA_WIFI_MSG_SCANNED. `longer`: more time on each channel.
esp_err_t aka_wifi_port_scan(bool longer);
int aka_wifi_port_seen(aka_wifi_seen_t *out, int max);
// Answered by AKA_WIFI_MSG_UP or AKA_WIFI_MSG_DOWN.
// `channel`: where the network is looked for first, 0 if that is not known.
esp_err_t aka_wifi_port_join(const char *ssid, const char *pass, int channel);
int aka_wifi_port_channel(void); // of the network joined, 0 if unknown
void aka_wifi_port_leave(void);
int aka_wifi_port_rssi(void); // 0 when not joined
// The access point with its portal.
esp_err_t aka_wifi_port_ap_on(const char *ssid, const char *pass);
void aka_wifi_port_ap_off(void);
void aka_wifi_port_power_save(bool on);
// mDNS and NTP, which need an address.
void aka_wifi_port_services(bool on);
// AKA_EVENT_WIFI_UP and AKA_EVENT_WIFI_DOWN.
void aka_wifi_port_went_up(const char *ssid, uint32_t ip4);
void aka_wifi_port_went_down(int reason);
// Shows name and password on the display; NULL, NULL takes it away.
void aka_wifi_port_setup_screen(const char *ssid, const char *pass);
void aka_wifi_port_ap_name(char out[AKA_WIFI_AP_SSID_BYTES]);
uint32_t aka_wifi_port_random(void);
// The clock, in unix seconds; true if NTP has set it since the start.
bool aka_wifi_port_time(int64_t *unix_seconds);
// A short message on the display.
void aka_wifi_port_notice(const char *text);
// Whether Wi-Fi is meant to be on, for the settings row.
void aka_wifi_port_wanted(bool on);
// The setup is done: back to the local player.
void aka_wifi_port_leave_setup(void);
void aka_wifi_port_lock(void);
void aka_wifi_port_unlock(void);
// Around a change of the saved networks; not held together with the lock above.
void aka_wifi_port_store_lock(void);
void aka_wifi_port_store_unlock(void);

// ---------------- the task (aka_wifi_task.c) ----------------

// Hands a message to the Wi-Fi task. ESP_ERR_NO_MEM: it cannot take one.
esp_err_t aka_wifi_send(const aka_wifi_msg_t *msg);
// Waits for `ms`; for the console command.
void aka_wifi_port_sleep(uint32_t ms);

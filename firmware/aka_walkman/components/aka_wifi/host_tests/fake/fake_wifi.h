// A board for aka_wifi's plain C: settings in RAM and a radio that records what
// it is asked to do.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_wifi_priv.h"

typedef struct {
    // Calls.
    int radio_on;
    int radio_off;
    int scans;
    bool scan_longer;     // the last scan
    int channel_asked;    // by the last join
    int channel;          // of the network joined
    int joins;
    int leaves;
    int ap_on;
    int ap_off;
    int went_up;
    int went_down;
    int leave_setup;
    int settings_writes;
    // Latest values.
    bool radio;
    bool ap;
    bool services;
    bool power_save;
    bool wanted;
    bool awake;          // no light sleep
    bool awake_at_start; // as it was when the radio was last asked to start
    char ssid[AKA_WIFI_SSID_MAX + 1];
    char pass[AKA_WIFI_PASS_MAX + 1];
    char ap_pass[AKA_WIFI_AP_PASS_DIGITS + 1];
    char screen[AKA_WIFI_AP_SSID_BYTES];
    char notice[64];
    // What the next calls answer.
    esp_err_t radio_result;
    aka_wifi_seen_t seen[AKA_WIFI_SEEN_MAX];
    int seen_count;
    bool synced;
} fake_wifi_t;

extern fake_wifi_t fake;

// Empty settings, a fresh radio and core, time 0.
void fake_reset(void);
// The names that the next scan finds.
void fake_in_reach(const char *first, const char *second);

// Messages to the core, at `fake_now`.
extern uint32_t fake_now;
void fake_send(aka_wifi_msg_type_t type);
void fake_reason(aka_wifi_msg_type_t type, const char *reason);
void fake_mode(bool network_mode);
void fake_scanned(void);
void fake_joined(void);        // the address arrives
void fake_refused(void);       // the password is wrong
void fake_down(int reason);    // a join or a connection ends
void fake_lost(void);          // the network goes
void fake_after(uint32_t ms);  // time passes; a due deadline ticks

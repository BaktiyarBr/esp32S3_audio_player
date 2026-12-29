// What aka_wifi_core.c and aka_wifi_join.c share: the state of the Wi-Fi task.
// No one else touches it.
#pragma once

#include "aka_wifi_priv.h"

typedef enum {
    AKA_WIFI_PHASE_IDLE, // nothing is being joined
    AKA_WIFI_PHASE_SCANNING,
    AKA_WIFI_PHASE_JOINING,
    AKA_WIFI_PHASE_UP,
    AKA_WIFI_PHASE_WAITING, // for the next round
} aka_wifi_phase_t;

typedef struct {
    char reason[AKA_WIFI_REASON_MAX + 1];
    int count;
} aka_wifi_hold_t;

typedef struct {
    // Who wants what.
    bool manual;           // `wifi connect`
    bool off;              // `wifi off`
    bool setup;            // the setup mode is on
    bool network_mode;     // a mode other than local and setup
    bool keep_after_setup; // the setup joined: stay connected
    aka_wifi_hold_t holds[AKA_WIFI_HOLDS_MAX];
    int streams;
    // What is.
    bool radio;
    bool wanted; // as last told to the port
    aka_wifi_phase_t phase;
    uint32_t now;
    uint32_t deadline;
    // The round: the saved networks in the order in which they are tried.
    aka_wifi_network_t order[AKA_WIFI_NETWORKS_MAX];
    uint8_t order_channel[AKA_WIFI_NETWORKS_MAX]; // 0: not seen in the scan
    int order_count;
    int order_at;
    aka_wifi_failure_t round_failure;
    bool direct;       // joining the last network again, before any scan
    bool looked_again; // the round's second scan
    bool retried;      // this join is its second
    int direct_channel; // of the direct join
    // What a direct join failed on, not to be tried again in this round: the
    // network on that channel, or on any if `skip_channel` is 0.
    char skip[AKA_WIFI_SSID_MAX + 1];
    int skip_channel;
    // The portal's choice, saved once it has been joined.
    bool chosen;
    aka_wifi_network_t choice;
    aka_wifi_status_t status;
} aka_wifi_core_t;

extern aka_wifi_core_t aka_wifi_core;

// ---------------- joining (aka_wifi_join.c) ----------------

// Scans, then tries the saved networks that are there.
void aka_wifi_join_round(void);
// Does not wait for the next round any longer.
void aka_wifi_join_now(void);
// Leaves the network and gives up the round.
void aka_wifi_join_stop(void);
void aka_wifi_join_chosen(const char *ssid, const char *pass);
void aka_wifi_join_saved_changed(void);
void aka_wifi_join_scanned(void);
void aka_wifi_join_up(uint32_t ip4);
void aka_wifi_join_down(int reason, bool refused);
void aka_wifi_join_timeout(void);

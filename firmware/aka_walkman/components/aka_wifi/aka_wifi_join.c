// Joining. A round first joins the most recently used network again, on the
// channel where it was last, without a search. Failing that it scans and tries
// the saved networks that are there, the most recently used first. One missed
// answer does not end a round: a scan that shows no saved network is followed by
// a longer one, and a network that is there is tried twice. A round without
// success waits 30 s for the next; a lost network starts one at once. Plain C,
// tested on the host.
#include <stdio.h>
#include <string.h>

#include "aka_wifi_state.h"
#include "esp_log.h"

#define TAG AKA_WIFI_TAG
#define IP_TEXT_BYTES 16

static void deadline_in(uint32_t ms)
{
    aka_wifi_core.deadline = aka_wifi_core.now + ms;
}

static void set_phase(aka_wifi_phase_t phase)
{
    aka_wifi_core.phase = phase;
    if (phase == AKA_WIFI_PHASE_IDLE || phase == AKA_WIFI_PHASE_UP) {
        aka_wifi_core.deadline = AKA_WIFI_NO_DEADLINE;
    }
}

static void set_ssid(const char *ssid)
{
    snprintf(aka_wifi_core.status.ssid, sizeof(aka_wifi_core.status.ssid), "%s", ssid);
}

static void round_failed(aka_wifi_failure_t failure)
{
    aka_wifi_status_t *status = &aka_wifi_core.status;
    status->failure = failure;
    status->rounds++;
    status->ssid[0] = '\0';
    set_phase(AKA_WIFI_PHASE_WAITING);
    deadline_in(AKA_WIFI_RETRY_MS);
    ESP_LOGI(TAG, "%s, again in %d s",
             failure == AKA_WIFI_FAIL_NO_NETWORKS ? "no saved network" : "not connected",
             AKA_WIFI_RETRY_MS / 1000);
}

// false if the driver would not even try.
static bool start_join(const aka_wifi_network_t *network, int channel)
{
    set_ssid(network->ssid);
    const esp_err_t err = aka_wifi_port_join(network->ssid, network->pass, channel);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "join rc=%s", esp_err_to_name(err));
        return false;
    }
    set_phase(AKA_WIFI_PHASE_JOINING);
    deadline_in(AKA_WIFI_JOIN_TIMEOUT_MS);
    return true;
}

static void start_scan(bool longer)
{
    set_ssid("");
    const esp_err_t err = aka_wifi_port_scan(longer);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "scan rc=%s", esp_err_to_name(err));
        round_failed(AKA_WIFI_FAIL_OTHER);
        return;
    }
    set_phase(AKA_WIFI_PHASE_SCANNING);
    deadline_in(AKA_WIFI_SCAN_TIMEOUT_MS);
}

void aka_wifi_join_round(void)
{
    aka_wifi_core.status.state = AKA_WIFI_CONNECTING;
    aka_wifi_core.status.ssid[0] = '\0';
    aka_wifi_core.round_failure = AKA_WIFI_FAIL_NOT_FOUND;
    aka_wifi_core.direct = false;
    aka_wifi_core.looked_again = false;
    aka_wifi_core.skip[0] = '\0';
    ESP_LOGI(TAG, "connecting");
    aka_wifi_network_t list[AKA_WIFI_NETWORKS_MAX];
    if (aka_wifi_store_list(list) == 0) {
        round_failed(AKA_WIFI_FAIL_NO_NETWORKS);
        return;
    }
    const int channel = aka_wifi_store_channel(list[0].ssid);
    if (channel != 0) {
        aka_wifi_core.direct_channel = channel;
        aka_wifi_core.direct = start_join(&list[0], channel);
        if (aka_wifi_core.direct) {
            return;
        }
    }
    start_scan(false);
}

static void try_next(void)
{
    aka_wifi_core.retried = false;
    while (aka_wifi_core.order_at < aka_wifi_core.order_count) {
        const int at = aka_wifi_core.order_at;
        if (start_join(&aka_wifi_core.order[at], aka_wifi_core.order_channel[at])) {
            return;
        }
        aka_wifi_core.order_at++;
    }
    round_failed(aka_wifi_core.round_failure);
}

// The strongest of that name that is not on channel `not_on` (0: on any), NULL if
// there is none: the list is strongest first.
static const aka_wifi_seen_t *seen_as(const aka_wifi_seen_t *seen, int count, const char *ssid,
                                      int not_on)
{
    for (int i = 0; i < count; i++) {
        if (strcmp(seen[i].ssid, ssid) == 0 && (not_on == 0 || seen[i].channel != not_on)) {
            return &seen[i];
        }
    }
    return NULL;
}

static bool skipped(const char *ssid)
{
    return strcmp(ssid, aka_wifi_core.skip) == 0;
}

static void add_to_order(const aka_wifi_network_t *network, int channel)
{
    const int at = aka_wifi_core.order_count++;
    aka_wifi_core.order[at] = *network;
    aka_wifi_core.order_channel[at] = (uint8_t)channel;
}

void aka_wifi_join_scanned(void)
{
    if (aka_wifi_core.phase != AKA_WIFI_PHASE_SCANNING) {
        return; // a scan for the portal's list
    }
    static aka_wifi_seen_t seen[AKA_WIFI_SEEN_MAX]; // one task only
    const int found = aka_wifi_port_seen(seen, AKA_WIFI_SEEN_MAX);
    aka_wifi_network_t list[AKA_WIFI_NETWORKS_MAX];
    const int saved = aka_wifi_store_list(list);
    bool any = false;
    aka_wifi_core.order_count = 0;
    for (int i = 0; i < saved; i++) {
        const aka_wifi_seen_t *there = seen_as(seen, found, list[i].ssid, 0);
        if (there == NULL) {
            continue;
        }
        any = true;
        if (skipped(list[i].ssid)) {
            // Refused: not again. Silent: another access point of that name may do.
            there = aka_wifi_core.skip_channel == 0
                        ? NULL
                        : seen_as(seen, found, list[i].ssid, aka_wifi_core.skip_channel);
        }
        if (there != NULL) {
            add_to_order(&list[i], there->channel);
        }
    }
    if (!any && !aka_wifi_core.looked_again) {
        aka_wifi_core.looked_again = true;
        start_scan(true);
        return;
    }
    // A saved network that hides its name shows as one without a name.
    const bool hidden = seen_as(seen, found, "", 0) != NULL;
    for (int i = 0; hidden && i < saved; i++) {
        if (seen_as(seen, found, list[i].ssid, 0) == NULL && !skipped(list[i].ssid)) {
            add_to_order(&list[i], 0);
        }
    }
    aka_wifi_core.order_at = 0;
    try_next();
}

void aka_wifi_join_now(void)
{
    if (aka_wifi_core.phase == AKA_WIFI_PHASE_WAITING) {
        set_phase(AKA_WIFI_PHASE_IDLE);
    }
}

// The network that was up is gone, given up or not.
static void went_down(int reason)
{
    aka_wifi_port_services(false);
    aka_wifi_core.status.ip4 = 0;
    aka_wifi_port_went_down(reason);
}

void aka_wifi_join_stop(void)
{
    if (aka_wifi_core.phase == AKA_WIFI_PHASE_IDLE) {
        return;
    }
    if (aka_wifi_core.phase == AKA_WIFI_PHASE_JOINING
        || aka_wifi_core.phase == AKA_WIFI_PHASE_UP) {
        aka_wifi_port_leave();
    }
    if (aka_wifi_core.phase == AKA_WIFI_PHASE_UP) {
        went_down(0);
    }
    aka_wifi_core.chosen = false;
    aka_wifi_core.direct = false;
    aka_wifi_core.status.state = AKA_WIFI_OFF;
    aka_wifi_core.status.ssid[0] = '\0';
    set_phase(AKA_WIFI_PHASE_IDLE);
}

void aka_wifi_join_chosen(const char *ssid, const char *pass)
{
    if (!aka_wifi_core.status.ap) {
        return;
    }
    const char *wrong = aka_wifi_network_invalid(ssid, pass);
    if (wrong != NULL) {
        ESP_LOGW(TAG, "portal: %s", wrong);
        return;
    }
    aka_wifi_join_stop();
    aka_wifi_network_t *choice = &aka_wifi_core.choice;
    snprintf(choice->ssid, sizeof(choice->ssid), "%s", ssid);
    snprintf(choice->pass, sizeof(choice->pass), "%s", pass);
    aka_wifi_core.status.state = AKA_WIFI_CONNECTING;
    ESP_LOGI(TAG, "connecting");
    aka_wifi_core.retried = false;
    if (!start_join(choice, 0)) {
        aka_wifi_core.status.state = AKA_WIFI_OFF;
        return;
    }
    aka_wifi_core.chosen = true;
}

static bool still_saved(const char *ssid)
{
    aka_wifi_network_t list[AKA_WIFI_NETWORKS_MAX];
    const int count = aka_wifi_store_list(list);
    for (int i = 0; i < count; i++) {
        if (strcmp(list[i].ssid, ssid) == 0) {
            return true;
        }
    }
    return false;
}

void aka_wifi_join_saved_changed(void)
{
    aka_wifi_join_now();
    const bool on_it = aka_wifi_core.phase == AKA_WIFI_PHASE_JOINING
                       || aka_wifi_core.phase == AKA_WIFI_PHASE_UP;
    // A forgotten network is left.
    if (on_it && !aka_wifi_core.chosen && !still_saved(aka_wifi_core.status.ssid)) {
        aka_wifi_join_stop();
    }
}

static void save_choice(void)
{
    const aka_wifi_network_t *choice = &aka_wifi_core.choice;
    const esp_err_t err = aka_wifi_store_add(choice->ssid, choice->pass);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "save rc=%s", esp_err_to_name(err));
    }
    aka_wifi_core.chosen = false;
    if (aka_wifi_core.setup) {
        aka_wifi_core.setup = false;
        aka_wifi_core.manual = true;
        aka_wifi_core.keep_after_setup = true;
        aka_wifi_port_leave_setup();
    }
}

void aka_wifi_join_up(uint32_t ip4)
{
    aka_wifi_status_t *status = &aka_wifi_core.status;
    if (aka_wifi_core.phase == AKA_WIFI_PHASE_UP) {
        status->ip4 = ip4; // the address changed
        return;
    }
    if (aka_wifi_core.phase != AKA_WIFI_PHASE_JOINING) {
        return;
    }
    set_phase(AKA_WIFI_PHASE_UP);
    aka_wifi_core.direct = false;
    status->state = AKA_WIFI_UP;
    status->failure = AKA_WIFI_FAIL_NONE;
    status->ip4 = ip4;
    if (aka_wifi_core.chosen) {
        save_choice();
    } else {
        aka_wifi_store_used(status->ssid);
    }
    aka_wifi_store_set_channel(status->ssid, aka_wifi_port_channel());
    aka_wifi_port_power_save(aka_wifi_core.streams == 0);
    aka_wifi_port_services(true);
    aka_wifi_port_went_up(status->ssid, ip4);
    char ip[IP_TEXT_BYTES];
    aka_wifi_ip_text(ip4, ip, sizeof(ip));
    ESP_LOGI(TAG, "state=up ssid=%s ip=%s rssi=%d", status->ssid, ip, aka_wifi_port_rssi());
}

void aka_wifi_join_down(int reason, bool refused)
{
    if (aka_wifi_core.phase == AKA_WIFI_PHASE_UP) {
        ESP_LOGW(TAG, "lost ssid=%s reason=%d", aka_wifi_core.status.ssid, reason);
        went_down(reason);
        aka_wifi_core.status.state = AKA_WIFI_CONNECTING;
        set_phase(AKA_WIFI_PHASE_IDLE); // a new round at once
        return;
    }
    if (aka_wifi_core.phase != AKA_WIFI_PHASE_JOINING) {
        return;
    }
    // Not found: a saved network tried by name because one nearby hides its own.
    const aka_wifi_failure_t failure = refused ? AKA_WIFI_FAIL_AUTH
                                       : reason == AKA_WIFI_JOIN_NOT_FOUND
                                           ? AKA_WIFI_FAIL_NOT_FOUND
                                           : AKA_WIFI_FAIL_OTHER;
    if (refused) {
        ESP_LOGW(TAG, "auth failed");
    } else {
        ESP_LOGW(TAG, "join failed reason=%d", reason);
    }
    if (aka_wifi_core.chosen) { // the portal stays for another try
        if (!refused && reason == AKA_WIFI_JOIN_NOT_FOUND && !aka_wifi_core.retried) {
            aka_wifi_core.retried = true;
            if (start_join(&aka_wifi_core.choice, 0)) {
                return;
            }
        }
        aka_wifi_core.chosen = false;
        aka_wifi_core.status.failure = failure;
        aka_wifi_core.status.rounds++;
        aka_wifi_core.status.state = AKA_WIFI_OFF;
        set_phase(AKA_WIFI_PHASE_IDLE);
        return;
    }
    if (aka_wifi_core.direct) { // whatever it was, the scan decides what now
        aka_wifi_core.direct = false;
        // Refused, or given up after the full time: not again in this round. After
        // a silence another access point of that name, on another channel, is.
        if (refused || reason == 0) {
            aka_wifi_core.skip_channel = refused ? 0 : aka_wifi_core.direct_channel;
            aka_wifi_core.round_failure = failure;
            snprintf(aka_wifi_core.skip, sizeof(aka_wifi_core.skip), "%s",
                     aka_wifi_core.status.ssid);
        }
        start_scan(false);
        return;
    }
    // A network that the scan showed is there: one miss does not give it up.
    const int at = aka_wifi_core.order_at;
    if (!refused && !aka_wifi_core.retried && aka_wifi_core.order_channel[at] != 0) {
        aka_wifi_core.retried = true;
        if (start_join(&aka_wifi_core.order[at], 0)) { // on all channels
            return;
        }
    }
    // A refused password says the most, then any other failure.
    if (aka_wifi_core.round_failure != AKA_WIFI_FAIL_AUTH && failure != AKA_WIFI_FAIL_NOT_FOUND) {
        aka_wifi_core.round_failure = failure;
    }
    aka_wifi_core.order_at++;
    try_next();
}

void aka_wifi_join_timeout(void)
{
    aka_wifi_core.deadline = AKA_WIFI_NO_DEADLINE;
    switch (aka_wifi_core.phase) {
    case AKA_WIFI_PHASE_SCANNING:
        aka_wifi_join_scanned();
        break;
    case AKA_WIFI_PHASE_JOINING:
        aka_wifi_port_leave();
        aka_wifi_core.retried = true; // it took long enough
        aka_wifi_join_down(0, false);
        break;
    case AKA_WIFI_PHASE_WAITING:
        set_phase(AKA_WIFI_PHASE_IDLE);
        break;
    default:
        break; // the access point or the radio is tried again
    }
}

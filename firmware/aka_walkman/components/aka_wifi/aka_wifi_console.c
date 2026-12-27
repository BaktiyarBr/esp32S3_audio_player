// The `wifi` and `time` commands. No password is ever printed. Plain C, tested
// on the host.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "aka_console.h"
#include "aka_wifi_priv.h"

#define WIFI_USAGE "usage: wifi add <ssid> [pass]|list|forget <n|all>|connect|off|status"
#define CONNECT_WAIT_MS 30000
#define SYNC_WAIT_MS 3000
#define POLL_MS 100
#define IP_TEXT_BYTES 16
#define TIME_TEXT_BYTES 32

static esp_err_t send(aka_wifi_msg_type_t type)
{
    const aka_wifi_msg_t msg = {.type = type};
    return aka_wifi_send(&msg);
}

static esp_err_t add(const char *ssid, const char *pass)
{
    const char *wrong = aka_wifi_network_invalid(ssid, pass);
    if (wrong != NULL) {
        return aka_console_fail("%s", wrong);
    }
    const esp_err_t err = aka_wifi_store_add(ssid, pass);
    if (err != ESP_OK) {
        return aka_console_fail("not saved: %s", esp_err_to_name(err));
    }
    printf("wifi: saved ssid=%s\n", ssid);
    return send(AKA_WIFI_MSG_SAVED);
}

static esp_err_t list(void)
{
    aka_wifi_network_t networks[AKA_WIFI_NETWORKS_MAX];
    const int count = aka_wifi_store_list(networks);
    for (int i = 0; i < count; i++) {
        printf("wifi: net=%d ssid=%s\n", i + 1, networks[i].ssid);
    }
    if (count == 0) {
        printf("wifi: no saved network\n");
    }
    return ESP_OK;
}

static esp_err_t forget(const char *which)
{
    esp_err_t err;
    if (strcmp(which, "all") == 0) {
        err = aka_wifi_store_forget_all();
    } else {
        char *end = NULL;
        const long number = strtol(which, &end, 10);
        const bool sound = end != which && *end == '\0' && number >= 1
                           && number <= AKA_WIFI_NETWORKS_MAX;
        err = sound ? aka_wifi_store_forget((int)number) : ESP_ERR_NOT_FOUND;
    }
    if (err != ESP_OK) {
        return aka_console_fail(err == ESP_ERR_NOT_FOUND ? "no such network" : "not forgotten");
    }
    return send(AKA_WIFI_MSG_SAVED);
}

static const char *why(aka_wifi_failure_t failure)
{
    switch (failure) {
    case AKA_WIFI_FAIL_NO_NETWORKS:
        return "no saved network";
    case AKA_WIFI_FAIL_NOT_FOUND:
        return "no saved network in reach";
    case AKA_WIFI_FAIL_AUTH:
        return "auth failed";
    default:
        return "not connected";
    }
}

static bool synced(void)
{
    int64_t seconds = 0;
    return aka_wifi_port_time(&seconds);
}

// Waits for the first round, and for the clock behind it: a script that goes on
// with `wifi status` and `time` finds both. Trying goes on after a failure.
static esp_err_t connect_and_wait(void)
{
    const aka_wifi_status_t before = aka_wifi_core_status();
    esp_err_t err = send(AKA_WIFI_MSG_CONNECT);
    if (err != ESP_OK) {
        return err;
    }
    for (uint32_t waited = 0; waited < CONNECT_WAIT_MS; waited += POLL_MS) {
        const aka_wifi_status_t now = aka_wifi_core_status();
        if (now.ap) {
            return aka_console_fail("setup is open");
        }
        if (now.state == AKA_WIFI_UP) {
            for (uint32_t more = 0; more < SYNC_WAIT_MS && !synced(); more += POLL_MS) {
                aka_wifi_port_sleep(POLL_MS);
            }
            return ESP_OK;
        }
        if (now.rounds != before.rounds) {
            return aka_console_fail("%s", why(now.failure));
        }
        aka_wifi_port_sleep(POLL_MS);
    }
    return aka_console_fail("not connected yet");
}

static esp_err_t status(void)
{
    static const char *const STATES[] = {"off", "connecting", "up"};
    const aka_wifi_status_t now = aka_wifi_core_status();
    const bool up = now.state == AKA_WIFI_UP;
    char ip[IP_TEXT_BYTES];
    aka_wifi_ip_text(up ? now.ip4 : 0, ip, sizeof(ip));
    printf("wifi: state=%s ssid=%s ip=%s rssi=%d\n", STATES[now.state], now.ssid, ip,
           up ? aka_wifi_port_rssi() : 0);
    if (now.ap) {
        printf("wifi: ap ssid=%s\n", now.ap_ssid);
    }
    return ESP_OK;
}

static esp_err_t cmd_wifi(int argc, char **argv)
{
    const char *verb = argc >= 2 ? argv[1] : "";
    if (strcmp(verb, "add") == 0 && (argc == 3 || argc == 4)) {
        return add(argv[2], argc == 4 ? argv[3] : "");
    }
    if (strcmp(verb, "forget") == 0 && argc == 3) {
        return forget(argv[2]);
    }
    if (argc == 2 && strcmp(verb, "list") == 0) {
        return list();
    }
    if (argc == 2 && strcmp(verb, "connect") == 0) {
        return connect_and_wait();
    }
    if (argc == 2 && strcmp(verb, "off") == 0) {
        return send(AKA_WIFI_MSG_OFF);
    }
    if (argc == 2 && strcmp(verb, "status") == 0) {
        return status();
    }
    return aka_console_fail(WIFI_USAGE);
}

static esp_err_t cmd_time(int argc, char **argv)
{
    (void)argv;
    if (argc != 1) {
        return aka_console_fail("usage: time");
    }
    int64_t seconds = 0;
    const bool is_synced = aka_wifi_port_time(&seconds);
    const time_t at = (time_t)seconds;
    struct tm utc = {0};
    char text[TIME_TEXT_BYTES] = "";
    if (gmtime_r(&at, &utc) != NULL) {
        strftime(text, sizeof(text), "%Y-%m-%dT%H:%M:%SZ", &utc);
    }
    printf("time: %s synced=%d\n", text, is_synced);
    return ESP_OK;
}

AKA_CONSOLE_CMD(wifi, "saved networks, connect, status", cmd_wifi);
AKA_CONSOLE_CMD(time, "show the clock (UTC)", cmd_time);

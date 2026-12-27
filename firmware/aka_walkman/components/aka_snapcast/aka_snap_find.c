// Where the server is: the setting snapcast_server, or mDNS. Nothing here holds
// the task for long, so that it sees the end of the mode in time.
#include <stdint.h>
#include <stdio.h>

#include "aka_settings.h"
#include "aka_snap_idf.h"
#include "aka_wifi.h"
#include "esp_log.h"
#include "freertos/task.h"
#include "lwip/dns.h"
#include "lwip/tcpip.h"
#include "mdns.h"

#define TAG AKA_SNAP_TAG
#define SERVICE "_snapcast"
#define WAIT_MS 100
#define MDNS_TIMEOUT_MS 2000
#define MDNS_POLL_MS 10
#define MDNS_WAIT_MS 3000 // a search that has not said it ended by then never will
#define MDNS_RESULTS 4
#define DNS_WAIT_MS 4000

// ---------------- mDNS ----------------

static atomic_uintptr_t search_done; // the search that ended

// In the mDNS task.
static void on_search_done(mdns_search_once_t *search)
{
    atomic_store(&search_done, (uintptr_t)search);
}

// Only a search that said it ended is touched again. When Wi-Fi goes, aka_wifi
// stops mDNS, which frees a running search without a word; waiting on it would
// then never end, as in mdns_query_ptr().
static bool search_ended(const mdns_search_once_t *search)
{
    for (int waited = 0; waited < MDNS_WAIT_MS; waited += MDNS_POLL_MS) {
        if (atomic_load(&search_done) == (uintptr_t)search) {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(MDNS_POLL_MS));
    }
    return false;
}

static bool first_address(const mdns_result_t *results, aka_snap_server_t *server)
{
    for (const mdns_result_t *result = results; result != NULL; result = result->next) {
        for (const mdns_ip_addr_t *at = result->addr; at != NULL; at = at->next) {
            if (at->addr.type == ESP_IPADDR_TYPE_V4) {
                snprintf(server->ip, sizeof(server->ip), IPSTR, IP2STR(&at->addr.u_addr.ip4));
                server->port = result->port;
                return true;
            }
        }
    }
    return false;
}

// aka_wifi stops mDNS when the link drops, some ms after the event that says
// so; calling mDNS then asserts. Its "not up" comes only after the stop, too late
// to go by. After the event, what the search holds is left behind.
static bool discover(aka_snap_inbox_t *inbox, aka_snap_server_t *server)
{
    atomic_store(&inbox->link_lost, false);
    atomic_store(&search_done, 0);
    mdns_search_once_t *search = mdns_query_async_new(
        NULL, SERVICE, "_tcp", MDNS_TYPE_PTR, MDNS_TIMEOUT_MS, MDNS_RESULTS, on_search_done);
    if (search == NULL || !search_ended(search) || atomic_load(&inbox->link_lost)
        || !aka_wifi_is_up()) {
        return false;
    }
    mdns_result_t *results = NULL;
    // Waits until the mDNS task has let go of the search, too.
    if (!mdns_query_async_get_results(search, WAIT_MS, &results, NULL)) {
        return false;
    }
    const bool found = first_address(results, server);
    if (results != NULL) {
        mdns_query_results_free(results);
    }
    (void)mdns_query_async_delete(search);
    return found;
}

// ---------------- a name ----------------

// getaddrinfo() cannot be given up and may take longer than a mode may take to
// stop. lwIP's own call answers later, into these, which are never freed.
static struct {
    atomic_uint asked;
    atomic_uint answered;
    bool found;
    ip4_addr_t address;
    char host[AKA_SNAP_HOST_MAX];
} lookup;

// In the TCP/IP task.
static void on_address(const char *name, const ip_addr_t *address, void *arg)
{
    (void)name;
    const unsigned question = (unsigned)(uintptr_t)arg;
    if (question != atomic_load(&lookup.asked)) {
        return; // one that was given up
    }
    lookup.found = address != NULL;
    if (address != NULL) {
        lookup.address = *ip_2_ip4(address);
    }
    atomic_store(&lookup.answered, question);
}

// In the TCP/IP task, where lwIP's DNS client may be called.
static void ask(void *arg)
{
    ip_addr_t address;
    const err_t err = dns_gethostbyname_addrtype(lookup.host, &address, on_address, arg,
                                                 LWIP_DNS_ADDRTYPE_IPV4);
    if (err != ERR_INPROGRESS) { // known at once, or not to be asked
        on_address(lookup.host, err == ERR_OK ? &address : NULL, arg);
    }
}

static bool resolve(const atomic_bool *stop, aka_snap_server_t *server)
{
    const unsigned question = atomic_fetch_add(&lookup.asked, 1) + 1;
    snprintf(lookup.host, sizeof(lookup.host), "%s", server->host);
    if (tcpip_callback(ask, (void *)(uintptr_t)question) != ERR_OK) {
        return false;
    }
    for (int waited = 0; atomic_load(&lookup.answered) != question; waited += WAIT_MS) {
        if (waited >= DNS_WAIT_MS || atomic_load(stop)) {
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(WAIT_MS));
    }
    return lookup.found
           && ip4addr_ntoa_r(&lookup.address, server->ip, sizeof(server->ip)) != NULL;
}

// The setting is read before every attempt, so a change needs no restart of the
// mode; the mode's start has read it once, so this is from RAM.
bool aka_snap_find_server(aka_snap_inbox_t *inbox, aka_snap_server_t *server)
{
    char text[AKA_SNAP_HOST_MAX] = "";
    if (aka_settings_get_str(AKA_SNAP_SERVER_SETTING, text, sizeof(text)) != ESP_OK
        || aka_snap_parse_server(text, server->host, sizeof(server->host), &server->port)
               != ESP_OK) {
        ESP_LOGE(TAG, "ERR no server: bad %s", AKA_SNAP_SERVER_SETTING);
        return false;
    }
    return server->host[0] == '\0' ? discover(inbox, server) : resolve(&inbox->stop, server);
}

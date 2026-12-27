// Host stand-in for the query of espressif/mdns, answered by avahi-browse.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define ESP_IPADDR_TYPE_V4 0
#define IPSTR "%u.%u.%u.%u"
#define IP2STR(ip) (ip)->part[0], (ip)->part[1], (ip)->part[2], (ip)->part[3]

typedef struct {
    uint8_t part[4];
} mdns_ip4_t;

typedef struct mdns_ip_addr {
    struct {
        int type;
        union {
            mdns_ip4_t ip4;
        } u_addr;
    } addr;
    struct mdns_ip_addr *next;
} mdns_ip_addr_t;

typedef struct mdns_result {
    mdns_ip_addr_t *addr;
    uint16_t port;
    struct mdns_result *next;
} mdns_result_t;

#define MDNS_TYPE_PTR 0x000C

typedef struct mdns_search_once {
    mdns_result_t *results;
} mdns_search_once_t;

typedef void (*mdns_query_notify_t)(mdns_search_once_t *search);

// The search is over when this returns, and `notifier` has been called.
mdns_search_once_t *mdns_query_async_new(const char *name, const char *service,
                                         const char *proto, uint16_t type, uint32_t timeout_ms,
                                         size_t max, mdns_query_notify_t notifier);
bool mdns_query_async_get_results(mdns_search_once_t *search, uint32_t timeout_ms,
                                  mdns_result_t **results, uint8_t *count);
esp_err_t mdns_query_async_delete(mdns_search_once_t *search);
void mdns_query_results_free(mdns_result_t *results);

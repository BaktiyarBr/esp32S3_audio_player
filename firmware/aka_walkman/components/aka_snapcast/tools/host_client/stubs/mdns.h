// Host stand-in for the query of espressif/mdns, answered by avahi-browse.
#pragma once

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

esp_err_t mdns_query_ptr(const char *service, const char *proto, uint32_t timeout_ms,
                         size_t max, mdns_result_t **results);
void mdns_query_results_free(mdns_result_t *results);

#include "aka_web_net.h"

#include <stdint.h>
#include <string.h>

#include "esp_netif.h"
#include "lwip/sockets.h"

// The address of an interface that is up.
static bool interface(const char *key, esp_netif_ip_info_t *out)
{
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey(key);
    return netif != NULL && esp_netif_is_netif_up(netif)
           && esp_netif_get_ip_info(netif, out) == ESP_OK && out->ip.addr != 0;
}

static void text_of(const char *key, char out[AKA_WEB_IP_BYTES])
{
    esp_netif_ip_info_t info;
    out[0] = '\0';
    if (interface(key, &info)) {
        (void)esp_ip4addr_ntoa(&info.ip, out, AKA_WEB_IP_BYTES);
    }
}

void aka_web_net_read(aka_web_net_t *out)
{
    text_of("WIFI_STA_DEF", out->station);
    text_of("WIFI_AP_DEF", out->access_point);
}

// The IPv4 address of one end, in network byte order. The server's sockets are
// IPv6 ones that carry IPv4 as ::ffff:a.b.c.d.
static bool end_of(int socket, bool peer, uint32_t *out)
{
    struct sockaddr_storage address;
    socklen_t length = sizeof(address);
    struct sockaddr *generic = (struct sockaddr *)&address;
    const int got = peer ? getpeername(socket, generic, &length)
                         : getsockname(socket, generic, &length);
    if (got != 0) {
        return false;
    }
    if (address.ss_family == AF_INET) {
        *out = ((const struct sockaddr_in *)generic)->sin_addr.s_addr;
        return true;
    }
#if LWIP_IPV6
    if (address.ss_family == AF_INET6) {
        const uint8_t *bytes = ((const struct sockaddr_in6 *)generic)->sin6_addr.s6_addr;
        static const uint8_t MAPPED[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff};
        if (memcmp(bytes, MAPPED, sizeof(MAPPED)) == 0) {
            memcpy(out, bytes + sizeof(MAPPED), sizeof(*out));
            return true;
        }
    }
#endif
    return false;
}

bool aka_web_net_from_access_point(int socket)
{
    esp_netif_ip_info_t ap;
    esp_netif_ip_info_t station;
    uint32_t local = 0;
    uint32_t peer = 0;
    if (!interface("WIFI_AP_DEF", &ap) || !end_of(socket, false, &local)
        || !end_of(socket, true, &peer)) {
        return false;
    }
    if (local != ap.ip.addr || (peer & ap.netmask.addr) != (ap.ip.addr & ap.netmask.addr)) {
        return false;
    }
    if (interface("WIFI_STA_DEF", &station)) {
        const uint32_t mask = ap.netmask.addr & station.netmask.addr;
        return (station.ip.addr & mask) != (ap.ip.addr & mask);
    }
    return true;
}

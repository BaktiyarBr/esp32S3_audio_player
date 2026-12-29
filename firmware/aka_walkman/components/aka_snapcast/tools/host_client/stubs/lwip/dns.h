// Host stand-in for lwIP's DNS call: answered at once, by the computer.
#pragma once

#include <arpa/inet.h>
#include <netdb.h>
#include <stdint.h>
#include <string.h>
#include <sys/socket.h>

typedef int err_t;

#define ERR_OK 0
#define ERR_INPROGRESS (-5)
#define ERR_ARG (-16)
#define LWIP_DNS_ADDRTYPE_IPV4 0

typedef struct {
    uint32_t addr;
} ip4_addr_t;

typedef struct {
    ip4_addr_t ip4;
} ip_addr_t;

#define ip_2_ip4(address) (&(address)->ip4)
#define ip4addr_ntoa_r(address, out, size) inet_ntop(AF_INET, &(address)->addr, (out), (size))

typedef void (*dns_found_callback)(const char *name, const ip_addr_t *address, void *arg);

static inline err_t dns_gethostbyname_addrtype(const char *host, ip_addr_t *address,
                                               dns_found_callback found, void *arg, int type)
{
    (void)found;
    (void)arg;
    (void)type;
    const struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_STREAM};
    struct addrinfo *info = NULL;
    if (getaddrinfo(host, NULL, &hints, &info) != 0 || info == NULL) {
        return ERR_ARG;
    }
    address->ip4.addr = ((const struct sockaddr_in *)info->ai_addr)->sin_addr.s_addr;
    freeaddrinfo(info);
    return ERR_OK;
}

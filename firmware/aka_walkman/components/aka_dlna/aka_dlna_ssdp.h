// SSDP: what a search datagram asks for, and the replies and notices that are
// sent. Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define AKA_DLNA_SSDP_GROUP "239.255.255.250"
#define AKA_DLNA_SSDP_PORT 1900
// The root device, its UUID, its type and the three services.
#define AKA_DLNA_SSDP_TARGETS 6
#define AKA_DLNA_SSDP_MAX_AGE_S 1800
#define AKA_DLNA_SSDP_MX_MAX 3  // seconds: a longer wait is not asked of us
#define AKA_DLNA_SSDP_BYTES 512 // room for any message below

// The targets a datagram searches for, one bit each; 0 if it is no search that
// we answer. `udn` is "uuid:...". *mx_s gets the time to spread replies over.
unsigned aka_dlna_ssdp_search(const char *data, size_t len, const char *udn, unsigned *mx_s);

// The reply for target `target` (0..TARGETS-1); its length, 0 if it did not fit.
size_t aka_dlna_ssdp_reply(char *out, size_t size, unsigned target, const char *udn,
                           const char *location);
// "ssdp:alive", or with !alive "ssdp:byebye".
size_t aka_dlna_ssdp_notify(char *out, size_t size, unsigned target, const char *udn,
                            const char *location, bool alive);

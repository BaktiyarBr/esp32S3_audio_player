// The player's addresses, and which way a connection came.
#pragma once

#include <stdbool.h>

#define AKA_WEB_IP_BYTES 16 // "255.255.255.255"

typedef struct {
    char station[AKA_WEB_IP_BYTES];      // on the joined network, "" if none
    char access_point[AKA_WEB_IP_BYTES]; // of the setup network, "" if none
} aka_web_net_t;

void aka_web_net_read(aka_web_net_t *out);

// Whether the connection on `socket` runs over the setup access point, whose
// password is only on the player's display: both ends are on that network, and
// the joined network is a different one.
bool aka_web_net_from_access_point(int socket);

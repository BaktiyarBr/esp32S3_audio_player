// Questions to the server outside the SlimProto connection. Finding it and
// resolving its name are declared in lyrion_net.h.
#pragma once

#include <stdbool.h>

#include "lyrion_net.h"

// What the server is playing for the player with this MAC address, over its
// JSON interface. false if it does not say (no such port, a password). The
// reply is read into `scratch`; what does not fit is left out.
bool lyrion_query_meta(const lyrion_server_t *server, const uint8_t mac[LYRION_MAC_BYTES],
                       lyrion_meta_t *out, char *scratch, size_t size);

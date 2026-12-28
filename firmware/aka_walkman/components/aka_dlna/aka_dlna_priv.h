// The renderer on the board: what its own files share.
#pragma once

#include <stdbool.h>

#define AKA_DLNA_MODE "dlna"
#define AKA_DLNA_NAME_DEFAULT "aka_walkman"

// The name control points show (setting device_name), as of the last time the
// service started.
const char *aka_dlna_name(void);

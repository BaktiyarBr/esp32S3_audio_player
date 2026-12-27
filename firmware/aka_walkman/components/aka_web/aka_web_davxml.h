// The text work of WebDAV. Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "aka_web_path.h"

#define AKA_WEB_DATE_BYTES 32

typedef struct {
    const char *path;  // made by aka_web_path_make()
    bool folder;
    uint32_t bytes;    // of a file
    time_t modified;
    bool quota;        // add how much room there is
    uint64_t used;
    uint64_t unused;
} aka_web_dav_item_t;

// One <D:response> of a PROPFIND answer. Returns false if it does not fit.
bool aka_web_dav_response(const aka_web_dav_item_t *item, char *out, size_t size);

// Text for inside an XML element. false if it does not fit.
bool aka_web_xml_escape(const char *text, char *out, size_t size);

// The card path that a Destination header names: "/dav/x" or
// "http://<host>/dav/x", with `host` the request's own. false for another
// server, another part of this one or a broken escape; a path that is not sound
// is told by `*made`.
bool aka_web_dav_destination(const char *header, const char *host, char path[AKA_WEB_PATH_MAX],
                             aka_web_path_t *made);

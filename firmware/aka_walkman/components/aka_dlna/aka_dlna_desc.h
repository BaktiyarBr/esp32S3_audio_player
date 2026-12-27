// The documents a control point reads: the device description and the three
// service descriptions. They list the actions that aka_dlna_av.c answers.
// Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define AKA_DLNA_DESC_PATH "/dlna/desc.xml"
#define AKA_DLNA_DEVICE_BYTES 2048 // room for the device description

typedef enum {
    AKA_DLNA_AVT, // AVTransport
    AKA_DLNA_RC,  // RenderingControl
    AKA_DLNA_CM,  // ConnectionManager
    AKA_DLNA_SERVICES,
} aka_dlna_service_t;

// "urn:schemas-upnp-org:service:AVTransport:1", ...
const char *aka_dlna_service_type(aka_dlna_service_t service);
// Of a service's description, its control URL and its event URL.
const char *aka_dlna_scpd_path(aka_dlna_service_t service);
const char *aka_dlna_control_path(aka_dlna_service_t service);
const char *aka_dlna_event_path(aka_dlna_service_t service);
// The service description.
const char *aka_dlna_scpd(aka_dlna_service_t service);

// The device description with the name (escaped here) and the UDN "uuid:...".
// Its length, 0 if it did not fit.
size_t aka_dlna_device_xml(char *out, size_t size, const char *name, const char *udn);

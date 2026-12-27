// What the player offers as a USB Audio Class 2 sound card, and what a host asks
// of it: the formats, the descriptors and the control requests. Plain C, tested
// on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AKA_UAC_CHANNELS 2
#define AKA_UAC_ALTS 2 // streaming alternate settings 1 (16 bit) and 2 (24 bit)

#define AKA_UAC_ITF_CONTROL 0
#define AKA_UAC_ITF_STREAM 1
#define AKA_UAC_EP_OUT 0x01
#define AKA_UAC_EP_FEEDBACK 0x81
#define AKA_UAC_FEEDBACK_BYTES 4 // the endpoint's size; 3 or 4 are sent

// Entity IDs of the control interface.
#define AKA_UAC_ID_INPUT 0x01
#define AKA_UAC_ID_FEATURE 0x02
#define AKA_UAC_ID_OUTPUT 0x03
#define AKA_UAC_ID_CLOCK 0x04

// The host's volume, in 1/256 dB below the player's own volume.
#define AKA_UAC_VOLUME_MIN (-60 * 256)
#define AKA_UAC_VOLUME_MAX 0
#define AKA_UAC_VOLUME_RES 128 // 0.5 dB, one step of the DAC

#define AKA_UAC_DEVICE_DESC_BYTES 18
#define AKA_UAC_CONFIG_DESC_MAX 256
#define AKA_UAC_CONTROL_MAX 80 // the longest answer: six sample rates

// ---------------- formats (aka_uac_formats.c) ----------------

typedef struct {
    uint8_t bits;
    uint8_t subslot; // bytes of a sample on the bus
    uint32_t max_rate;
} aka_uac_alt_t;

typedef struct {
    const uint32_t *rates; // what the clock offers, ascending
    size_t rate_count;
    aka_uac_alt_t alt[AKA_UAC_ALTS]; // alt[0] is alternate setting 1
} aka_uac_formats_t;

// `hires`: the formats that need a receive FIFO sized for one packet. Without,
// only what TinyUSB's own two-packet sizing holds.
const aka_uac_formats_t *aka_uac_formats(bool hires);
// The largest packet of an alternate setting: one frame more than the nominal
// number of its highest rate per millisecond.
uint16_t aka_uac_packet_bytes(const aka_uac_alt_t *alt);
// Whether the clock may be at `rate` with alternate setting `alt` (0: none).
bool aka_uac_rate_ok(const aka_uac_formats_t *formats, uint16_t alt, uint32_t rate);

// ---------------- descriptors (aka_uac_desc.c) ----------------

extern const uint8_t aka_uac_device_desc[AKA_UAC_DEVICE_DESC_BYTES];

// The whole configuration descriptor; its length, or 0 if `cap` is too small.
size_t aka_uac_config_desc(const aka_uac_formats_t *formats, uint8_t *out, size_t cap);

// ---------------- control requests (aka_uac_ctrl.c) ----------------

typedef struct {
    uint32_t rate; // of the clock
    uint8_t alt;   // of the streaming interface, 0: no stream
    bool mute;
    int16_t volume; // AKA_UAC_VOLUME_MIN..MAX
} aka_uac_host_t;

aka_uac_host_t aka_uac_host_default(void);

// The fields of a class request to an entity of the control interface.
typedef struct {
    uint8_t request; // bRequest: CUR or RANGE
    uint16_t value;  // control selector and channel
    uint16_t index;  // entity ID and interface
} aka_uac_req_t;

// The answer to a GET request; returns its length, 0 to refuse it.
size_t aka_uac_ctrl_get(const aka_uac_formats_t *formats, aka_uac_host_t host, aka_uac_req_t req,
                        uint8_t *out, size_t cap);
// The state after a SET request. False to refuse it; `*next` is then unchanged.
bool aka_uac_ctrl_set(const aka_uac_formats_t *formats, aka_uac_host_t host, aka_uac_req_t req,
                      const uint8_t *data, size_t len, aka_uac_host_t *next);
// Likewise for SET_INTERFACE of the streaming interface.
bool aka_uac_ctrl_alt(aka_uac_host_t host, uint16_t alt, aka_uac_host_t *next);

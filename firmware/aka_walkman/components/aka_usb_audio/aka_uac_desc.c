// The USB descriptors of a UAC2 sound card with one stereo playback stream: a
// programmable clock, a feature unit for mute and volume, two formats and an
// explicit feedback endpoint (USB Audio Class 2.0, sections 4.7 to 4.10).
#include <string.h>

#include "aka_uac_priv.h"

#define U16(v) (uint8_t)((v) & 0xFF), (uint8_t)(((v) >> 8) & 0xFF)
#define U32(v) U16((v) & 0xFFFF), U16((uint32_t)(v) >> 16)

#define DT_DEVICE 0x01
#define DT_CONFIG 0x02
#define DT_INTERFACE 0x04
#define DT_ENDPOINT 0x05
#define DT_IAD 0x0B
#define DT_CS_INTERFACE 0x24
#define DT_CS_ENDPOINT 0x25

#define CLASS_AUDIO 0x01
#define SUBCLASS_CONTROL 0x01
#define SUBCLASS_STREAMING 0x02
#define PROTOCOL_UAC2 0x20

#define AC_HEADER 0x01
#define AC_INPUT_TERMINAL 0x02
#define AC_OUTPUT_TERMINAL 0x03
#define AC_FEATURE_UNIT 0x06
#define AC_CLOCK_SOURCE 0x0A
#define AS_GENERAL 0x01
#define AS_FORMAT_TYPE 0x02
#define EP_GENERAL 0x01

#define CATEGORY_CONVERTER 0x06
#define TERMINAL_USB_STREAMING 0x0101
#define TERMINAL_HEADPHONES 0x0302
#define CLOCK_PROGRAMMABLE 0x03
#define CLOCK_CONTROLS 0x07   // frequency read and write, validity read
#define FEATURE_CONTROLS 0x0F // mute and volume, read and write
#define FRONT_LEFT_RIGHT 0x00000003
#define FORMAT_TYPE_I 0x01
#define FORMAT_PCM 0x00000001
#define EP_ISO_ASYNC_DATA 0x05
#define EP_ISO_FEEDBACK 0x11
#define EVERY_FRAME 1

#define SELF_POWERED 0xC0
#define MAX_POWER_2MA 50 // 100 mA; the charger is not USB's business

#define CONFIG_HEADER_BYTES 9
#define CS_CONTROL_BYTES (9 + 8 + 17 + 18 + 12) // header, clock, input, feature, output
#define STRING_MANUFACTURER 1
#define STRING_PRODUCT 2
#define STRING_SERIAL 3

// Espressif's vendor ID; 0x4010 is TinyUSB's product ID for an audio device.
const uint8_t aka_uac_device_desc[AKA_UAC_DEVICE_DESC_BYTES] = {
    AKA_UAC_DEVICE_DESC_BYTES,
    DT_DEVICE,
    U16(0x0200),
    0xEF,
    0x02,
    0x01, // an interface association follows
    64,               // endpoint 0
    U16(0x303A),
    U16(0x4010),
    U16(0x0100),
    STRING_MANUFACTURER,
    STRING_PRODUCT,
    STRING_SERIAL,
    1, // configuration
};

typedef struct {
    uint8_t *out;
    size_t cap;
    size_t len; // of everything put, whether it fitted or not
} writer_t;

static void put(writer_t *w, const uint8_t *bytes, size_t n)
{
    if (w->len + n <= w->cap) {
        memcpy(&w->out[w->len], bytes, n);
    }
    w->len += n;
}

#define PUT(w, ...)                            \
    do {                                       \
        const uint8_t bytes_[] = {__VA_ARGS__}; \
        put((w), bytes_, sizeof(bytes_));      \
    } while (0)

static void control_interface(writer_t *w)
{
    PUT(w, 9, DT_INTERFACE, AKA_UAC_ITF_CONTROL, 0, 0, CLASS_AUDIO, SUBCLASS_CONTROL, PROTOCOL_UAC2,
        0);
    PUT(w, 9, DT_CS_INTERFACE, AC_HEADER, U16(0x0200), CATEGORY_CONVERTER, U16(CS_CONTROL_BYTES),
        0);
    PUT(w, 8, DT_CS_INTERFACE, AC_CLOCK_SOURCE, AKA_UAC_ID_CLOCK, CLOCK_PROGRAMMABLE,
        CLOCK_CONTROLS, 0, 0);
    PUT(w, 17, DT_CS_INTERFACE, AC_INPUT_TERMINAL, AKA_UAC_ID_INPUT, U16(TERMINAL_USB_STREAMING), 0,
        AKA_UAC_ID_CLOCK, AKA_UAC_CHANNELS, U32(FRONT_LEFT_RIGHT), 0, U16(0), 0);
    // Mute and volume on the master channel only.
    PUT(w, 18, DT_CS_INTERFACE, AC_FEATURE_UNIT, AKA_UAC_ID_FEATURE, AKA_UAC_ID_INPUT,
        U32(FEATURE_CONTROLS), U32(0), U32(0), 0);
    PUT(w, 12, DT_CS_INTERFACE, AC_OUTPUT_TERMINAL, AKA_UAC_ID_OUTPUT, U16(TERMINAL_HEADPHONES), 0,
        AKA_UAC_ID_FEATURE, AKA_UAC_ID_CLOCK, U16(0), 0);
}

static void streaming_alt(writer_t *w, uint8_t number, const aka_uac_alt_t *alt)
{
    PUT(w, 9, DT_INTERFACE, AKA_UAC_ITF_STREAM, number, 2, CLASS_AUDIO, SUBCLASS_STREAMING,
        PROTOCOL_UAC2, 0);
    PUT(w, 16, DT_CS_INTERFACE, AS_GENERAL, AKA_UAC_ID_INPUT, 0, FORMAT_TYPE_I, U32(FORMAT_PCM),
        AKA_UAC_CHANNELS, U32(FRONT_LEFT_RIGHT), 0);
    PUT(w, 6, DT_CS_INTERFACE, AS_FORMAT_TYPE, FORMAT_TYPE_I, alt->subslot, alt->bits);
    PUT(w, 7, DT_ENDPOINT, AKA_UAC_EP_OUT, EP_ISO_ASYNC_DATA, U16(aka_uac_packet_bytes(alt)),
        EVERY_FRAME);
    PUT(w, 8, DT_CS_ENDPOINT, EP_GENERAL, 0, 0, 0, U16(0));
    PUT(w, 7, DT_ENDPOINT, AKA_UAC_EP_FEEDBACK, EP_ISO_FEEDBACK, U16(AKA_UAC_FEEDBACK_BYTES),
        EVERY_FRAME);
}

static void body(writer_t *w, const aka_uac_formats_t *formats)
{
    PUT(w, 8, DT_IAD, AKA_UAC_ITF_CONTROL, 2, CLASS_AUDIO, 0, PROTOCOL_UAC2, 0);
    control_interface(w);
    // Alternate setting 0: no bandwidth, what a host selects when it stops.
    PUT(w, 9, DT_INTERFACE, AKA_UAC_ITF_STREAM, 0, 0, CLASS_AUDIO, SUBCLASS_STREAMING,
        PROTOCOL_UAC2, 0);
    for (uint8_t i = 0; i < AKA_UAC_ALTS; i++) {
        streaming_alt(w, (uint8_t)(i + 1), &formats->alt[i]);
    }
}

size_t aka_uac_config_desc(const aka_uac_formats_t *formats, uint8_t *out, size_t cap)
{
    writer_t size = {.out = out, .cap = 0};
    body(&size, formats);
    const size_t total = CONFIG_HEADER_BYTES + size.len;
    if (total > cap) {
        return 0;
    }
    writer_t w = {.out = out, .cap = cap};
    PUT(&w, CONFIG_HEADER_BYTES, DT_CONFIG, U16(total), 2 /* interfaces */, 1, 0, SELF_POWERED,
        MAX_POWER_2MA);
    body(&w, formats);
    return w.len;
}

// The class requests of USB Audio Class 2.0, section 5.2: the clock's rate and
// the feature unit's mute and volume. What a host sends is checked here.
#include "aka_uac_priv.h"

#define REQUEST_CUR 0x01
#define REQUEST_RANGE 0x02

#define CLOCK_RATE 0x01
#define CLOCK_VALID 0x02
#define FEATURE_MUTE 0x01
#define FEATURE_VOLUME 0x02

#define RATE_BYTES 4
#define VOLUME_BYTES 2
#define MUTE_BYTES 1
#define RANGE_HEADER 2 // wNumSubRanges

typedef struct {
    uint8_t entity;
    uint8_t selector;
    uint8_t channel;
} target_t;

static target_t target(aka_uac_req_t req)
{
    return (target_t){.entity = (uint8_t)(req.index >> 8),
                      .selector = (uint8_t)(req.value >> 8),
                      .channel = (uint8_t)req.value};
}

aka_uac_host_t aka_uac_host_default(void)
{
    return (aka_uac_host_t){.rate = 48000, .volume = AKA_UAC_VOLUME_MAX};
}

static void put_le(uint8_t *out, uint32_t value, size_t bytes)
{
    for (size_t i = 0; i < bytes; i++) {
        out[i] = (uint8_t)(value >> (8 * i));
    }
}

static size_t answer(uint8_t *out, size_t cap, uint32_t value, size_t bytes)
{
    if (cap < bytes) {
        return 0;
    }
    put_le(out, value, bytes);
    return bytes;
}

static size_t rate_range(const aka_uac_formats_t *formats, uint8_t *out, size_t cap)
{
    const size_t len = RANGE_HEADER + formats->rate_count * 3 * RATE_BYTES;
    if (cap < len) {
        return 0;
    }
    put_le(out, (uint32_t)formats->rate_count, RANGE_HEADER);
    uint8_t *at = out + RANGE_HEADER;
    for (size_t i = 0; i < formats->rate_count; i++) {
        put_le(at, formats->rates[i], RATE_BYTES); // min
        put_le(at + RATE_BYTES, formats->rates[i], RATE_BYTES); // max
        put_le(at + 2 * RATE_BYTES, 0, RATE_BYTES); // resolution
        at += 3 * RATE_BYTES;
    }
    return len;
}

static size_t volume_range(uint8_t *out, size_t cap)
{
    const size_t len = RANGE_HEADER + 3 * VOLUME_BYTES;
    if (cap < len) {
        return 0;
    }
    put_le(out, 1, RANGE_HEADER);
    put_le(out + 2, (uint16_t)AKA_UAC_VOLUME_MIN, VOLUME_BYTES);
    put_le(out + 4, (uint16_t)AKA_UAC_VOLUME_MAX, VOLUME_BYTES);
    put_le(out + 6, AKA_UAC_VOLUME_RES, VOLUME_BYTES);
    return len;
}

static size_t clock_get(const aka_uac_formats_t *formats, aka_uac_host_t host, uint8_t request,
                        uint8_t selector, uint8_t *out, size_t cap)
{
    if (selector == CLOCK_RATE && request == REQUEST_CUR) {
        return answer(out, cap, host.rate, RATE_BYTES);
    }
    if (selector == CLOCK_RATE && request == REQUEST_RANGE) {
        return rate_range(formats, out, cap);
    }
    if (selector == CLOCK_VALID && request == REQUEST_CUR) {
        return answer(out, cap, 1, 1);
    }
    return 0;
}

static size_t feature_get(aka_uac_host_t host, uint8_t request, uint8_t selector, uint8_t *out,
                          size_t cap)
{
    if (selector == FEATURE_MUTE && request == REQUEST_CUR) {
        return answer(out, cap, host.mute, MUTE_BYTES);
    }
    if (selector == FEATURE_VOLUME && request == REQUEST_CUR) {
        return answer(out, cap, (uint16_t)host.volume, VOLUME_BYTES);
    }
    if (selector == FEATURE_VOLUME && request == REQUEST_RANGE) {
        return volume_range(out, cap);
    }
    return 0;
}

size_t aka_uac_ctrl_get(const aka_uac_formats_t *formats, aka_uac_host_t host, aka_uac_req_t req,
                        uint8_t *out, size_t cap)
{
    const target_t at = target(req);
    if (at.channel != 0) {
        return 0; // only the master channel has controls
    }
    if (at.entity == AKA_UAC_ID_CLOCK) {
        return clock_get(formats, host, req.request, at.selector, out, cap);
    }
    if (at.entity == AKA_UAC_ID_FEATURE) {
        return feature_get(host, req.request, at.selector, out, cap);
    }
    return 0;
}

static int16_t clamp_volume(int16_t volume)
{
    if (volume < AKA_UAC_VOLUME_MIN) {
        return AKA_UAC_VOLUME_MIN; // 0x8000, "silence", too
    }
    return volume > AKA_UAC_VOLUME_MAX ? AKA_UAC_VOLUME_MAX : volume;
}

static bool clock_set(const aka_uac_formats_t *formats, const uint8_t *data, size_t len,
                      aka_uac_host_t *next)
{
    if (len != RATE_BYTES) {
        return false;
    }
    const uint32_t rate = (uint32_t)data[0] | (uint32_t)data[1] << 8 | (uint32_t)data[2] << 16
                          | (uint32_t)data[3] << 24;
    if (!aka_uac_rate_ok(formats, next->alt, rate)) {
        return false;
    }
    next->rate = rate;
    return true;
}

static bool feature_set(uint8_t selector, const uint8_t *data, size_t len, aka_uac_host_t *next)
{
    if (selector == FEATURE_MUTE && len == MUTE_BYTES) {
        next->mute = data[0] != 0;
        return true;
    }
    if (selector == FEATURE_VOLUME && len == VOLUME_BYTES) {
        next->volume = clamp_volume((int16_t)(uint16_t)(data[0] | data[1] << 8));
        return true;
    }
    return false;
}

bool aka_uac_ctrl_set(const aka_uac_formats_t *formats, aka_uac_host_t host, aka_uac_req_t req,
                      const uint8_t *data, size_t len, aka_uac_host_t *next)
{
    const target_t at = target(req);
    if (at.channel != 0 || req.request != REQUEST_CUR) {
        return false;
    }
    aka_uac_host_t changed = host;
    bool ok = false;
    if (at.entity == AKA_UAC_ID_CLOCK && at.selector == CLOCK_RATE) {
        ok = clock_set(formats, data, len, &changed);
    } else if (at.entity == AKA_UAC_ID_FEATURE) {
        ok = feature_set(at.selector, data, len, &changed);
    }
    if (ok) {
        *next = changed;
    }
    return ok;
}

bool aka_uac_ctrl_alt(aka_uac_host_t host, uint16_t alt, aka_uac_host_t *next)
{
    // A format that the clock's rate does not fit is taken all the same: a host
    // may set the rate afterwards. It is not played until the two fit.
    if (alt > AKA_UAC_ALTS) {
        return false;
    }
    aka_uac_host_t changed = host;
    changed.alt = (uint8_t)alt;
    *next = changed;
    return true;
}

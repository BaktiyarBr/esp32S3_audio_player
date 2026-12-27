// The descriptors (rate and format rules) and the control requests.
#include <string.h>

#include "aka_uac_priv.h"
#include "unity.h"

#define DT_INTERFACE 0x04
#define DT_ENDPOINT 0x05
#define DT_CS_INTERFACE 0x24
#define EP_OUT AKA_UAC_EP_OUT

static uint8_t desc[AKA_UAC_CONFIG_DESC_MAX];
static size_t desc_len;

void setUp(void)
{
    desc_len = aka_uac_config_desc(aka_uac_formats(true), desc, sizeof(desc));
}

void tearDown(void) {}

typedef struct {
    int alts;      // streaming alternate settings with an endpoint
    int bits[4];   // by alternate setting
    int subslot[4];
    int packet[4];
    int largest;
} streams_t;

static streams_t parse(const uint8_t *d, size_t len)
{
    streams_t s = {0};
    int alt = 0;
    int itf = -1;
    for (size_t at = 0; at < len; at += d[at]) {
        TEST_ASSERT_TRUE(d[at] >= 2 && at + d[at] <= len);
        if (d[at + 1] == DT_INTERFACE) {
            itf = d[at + 2];
            alt = d[at + 3];
        } else if (d[at + 1] == DT_CS_INTERFACE && itf == AKA_UAC_ITF_STREAM && d[at + 2] == 0x02) {
            s.subslot[alt] = d[at + 4];
            s.bits[alt] = d[at + 5];
        } else if (d[at + 1] == DT_ENDPOINT) {
            const int size = d[at + 4] | d[at + 5] << 8;
            s.largest = size > s.largest ? size : s.largest;
            if (d[at + 2] == EP_OUT) {
                s.packet[alt] = size;
                s.alts++;
            }
        }
    }
    return s;
}

static void test_lengths_add_up(void)
{
    TEST_ASSERT_TRUE(desc_len > 9);
    TEST_ASSERT_EQUAL_UINT(desc_len, desc[2] | desc[3] << 8);
    TEST_ASSERT_EQUAL_UINT8(2, desc[4]); // interfaces
    TEST_ASSERT_EQUAL_UINT8(0xC0, desc[7]); // self-powered
    TEST_ASSERT_EQUAL_UINT(0, aka_uac_config_desc(aka_uac_formats(true), desc, desc_len - 1));
}

static void test_class_specific_control_length(void)
{
    size_t total = 0;
    size_t announced = 0;
    int itf = -1;
    for (size_t at = 0; at < desc_len; at += desc[at]) {
        if (desc[at + 1] == DT_INTERFACE) {
            itf = desc[at + 2];
        } else if (desc[at + 1] == DT_CS_INTERFACE && itf == AKA_UAC_ITF_CONTROL) {
            total += desc[at];
            if (desc[at + 2] == 0x01) {
                announced = (size_t)(desc[at + 6] | desc[at + 7] << 8);
            }
        }
    }
    TEST_ASSERT_EQUAL_UINT(total, announced);
}

static void test_formats_are_16_and_24_bit(void)
{
    const streams_t s = parse(desc, desc_len);
    TEST_ASSERT_EQUAL_INT(2, s.alts);
    TEST_ASSERT_EQUAL_INT(16, s.bits[1]);
    TEST_ASSERT_EQUAL_INT(2, s.subslot[1]);
    TEST_ASSERT_EQUAL_INT(24, s.bits[2]);
    TEST_ASSERT_EQUAL_INT(3, s.subslot[2]);
}

static void test_packets_fit_full_speed(void)
{
    const streams_t s = parse(desc, desc_len);
    TEST_ASSERT_TRUE(s.largest <= 1023);
    TEST_ASSERT_EQUAL_INT(772, s.packet[1]); // 192 kHz, one frame spare
    TEST_ASSERT_EQUAL_INT(582, s.packet[2]); // 96 kHz
}

static void test_24_bit_ends_at_96_khz(void)
{
    const aka_uac_formats_t *f = aka_uac_formats(true);
    TEST_ASSERT_EQUAL_UINT(6, f->rate_count);
    const uint32_t rates[] = {44100, 48000, 88200, 96000, 176400, 192000};
    TEST_ASSERT_EQUAL_UINT32_ARRAY(rates, f->rates, 6);
    for (size_t i = 0; i < f->rate_count; i++) {
        TEST_ASSERT_TRUE(aka_uac_rate_ok(f, 1, f->rates[i]));
        TEST_ASSERT_EQUAL(f->rates[i] <= 96000, aka_uac_rate_ok(f, 2, f->rates[i]));
    }
    TEST_ASSERT_FALSE(aka_uac_rate_ok(f, 1, 32000));
    TEST_ASSERT_FALSE(aka_uac_rate_ok(f, 3, 48000));
}

static void test_narrow_formats_fit_the_two_packet_fifo(void)
{
    const aka_uac_formats_t *f = aka_uac_formats(false);
    desc_len = aka_uac_config_desc(f, desc, sizeof(desc));
    const streams_t s = parse(desc, desc_len);
    TEST_ASSERT_TRUE(s.largest <= 388);
    TEST_ASSERT_EQUAL_UINT32(96000, f->rates[f->rate_count - 1]);
    TEST_ASSERT_FALSE(aka_uac_rate_ok(f, 2, 96000));
}

static aka_uac_req_t request(uint8_t req, uint8_t entity, uint8_t selector, uint8_t channel)
{
    return (aka_uac_req_t){.request = req,
                           .value = (uint16_t)(selector << 8 | channel),
                           .index = (uint16_t)(entity << 8)};
}

#define CUR 1
#define RANGE 2

static void test_get_rate_and_ranges(void)
{
    const aka_uac_formats_t *f = aka_uac_formats(true);
    uint8_t out[AKA_UAC_CONTROL_MAX];
    const aka_uac_host_t host = aka_uac_host_default();
    TEST_ASSERT_EQUAL_UINT(
        4, aka_uac_ctrl_get(f, host, request(CUR, AKA_UAC_ID_CLOCK, 1, 0), out, sizeof(out)));
    const uint8_t rate48[] = {0x80, 0xBB, 0x00, 0x00};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(rate48, out, 4);
    TEST_ASSERT_EQUAL_UINT(
        74, aka_uac_ctrl_get(f, host, request(RANGE, AKA_UAC_ID_CLOCK, 1, 0), out, sizeof(out)));
    TEST_ASSERT_EQUAL_UINT8(6, out[0]);
    TEST_ASSERT_EQUAL_UINT(
        8, aka_uac_ctrl_get(f, host, request(RANGE, AKA_UAC_ID_FEATURE, 2, 0), out, sizeof(out)));
    const uint8_t volume[] = {1, 0, 0x00, 0xC4, 0x00, 0x00, 0x80, 0x00};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(volume, out, 8);
    TEST_ASSERT_EQUAL_UINT(
        1, aka_uac_ctrl_get(f, host, request(CUR, AKA_UAC_ID_CLOCK, 2, 0), out, sizeof(out)));
}

static void test_unknown_requests_are_refused(void)
{
    const aka_uac_formats_t *f = aka_uac_formats(true);
    uint8_t out[AKA_UAC_CONTROL_MAX];
    const aka_uac_host_t host = aka_uac_host_default();
    TEST_ASSERT_EQUAL_UINT(
        0, aka_uac_ctrl_get(f, host, request(CUR, AKA_UAC_ID_FEATURE, 2, 1), out, sizeof(out)));
    TEST_ASSERT_EQUAL_UINT(
        0, aka_uac_ctrl_get(f, host, request(CUR, 9, 1, 0), out, sizeof(out)));
    TEST_ASSERT_EQUAL_UINT(
        0, aka_uac_ctrl_get(f, host, request(RANGE, AKA_UAC_ID_CLOCK, 1, 0), out, 8));
}

static void test_set_rate(void)
{
    const aka_uac_formats_t *f = aka_uac_formats(true);
    aka_uac_host_t host = aka_uac_host_default();
    aka_uac_host_t next = host;
    const uint8_t rate192[] = {0x00, 0xEE, 0x02, 0x00};
    const uint8_t rate32[] = {0x00, 0x7D, 0x00, 0x00};
    const aka_uac_req_t set = request(CUR, AKA_UAC_ID_CLOCK, 1, 0);
    TEST_ASSERT_TRUE(aka_uac_ctrl_set(f, host, set, rate192, 4, &next));
    TEST_ASSERT_EQUAL_UINT32(192000, next.rate);
    TEST_ASSERT_FALSE(aka_uac_ctrl_set(f, host, set, rate32, 4, &next));
    TEST_ASSERT_FALSE(aka_uac_ctrl_set(f, host, set, rate192, 3, &next));
    host.alt = 2; // 24 bit selected: no 192 kHz
    TEST_ASSERT_FALSE(aka_uac_ctrl_set(f, host, set, rate192, 4, &next));
}

static void test_set_mute_and_volume(void)
{
    const aka_uac_formats_t *f = aka_uac_formats(true);
    const aka_uac_host_t host = aka_uac_host_default();
    aka_uac_host_t next = host;
    const uint8_t on = 1;
    TEST_ASSERT_TRUE(
        aka_uac_ctrl_set(f, host, request(CUR, AKA_UAC_ID_FEATURE, 1, 0), &on, 1, &next));
    TEST_ASSERT_TRUE(next.mute);
    const aka_uac_req_t volume = request(CUR, AKA_UAC_ID_FEATURE, 2, 0);
    const uint8_t loud[] = {0x00, 0x7F};    // +127 dB
    const uint8_t silence[] = {0x00, 0x80}; // "minus infinity"
    TEST_ASSERT_TRUE(aka_uac_ctrl_set(f, host, volume, loud, 2, &next));
    TEST_ASSERT_EQUAL_INT16(0, next.volume);
    TEST_ASSERT_TRUE(aka_uac_ctrl_set(f, host, volume, silence, 2, &next));
    TEST_ASSERT_EQUAL_INT16(AKA_UAC_VOLUME_MIN, next.volume);
}

static void test_alternate_settings(void)
{
    aka_uac_host_t next = aka_uac_host_default();
    TEST_ASSERT_TRUE(aka_uac_ctrl_alt(next, 2, &next));
    TEST_ASSERT_EQUAL_UINT8(2, next.alt);
    TEST_ASSERT_FALSE(aka_uac_ctrl_alt(next, 3, &next));
    TEST_ASSERT_EQUAL_UINT8(2, next.alt);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_lengths_add_up);
    RUN_TEST(test_class_specific_control_length);
    RUN_TEST(test_formats_are_16_and_24_bit);
    RUN_TEST(test_packets_fit_full_speed);
    RUN_TEST(test_24_bit_ends_at_96_khz);
    RUN_TEST(test_narrow_formats_fit_the_two_packet_fifo);
    RUN_TEST(test_get_rate_and_ranges);
    RUN_TEST(test_unknown_requests_are_refused);
    RUN_TEST(test_set_rate);
    RUN_TEST(test_set_mute_and_volume);
    RUN_TEST(test_alternate_settings);
    return UNITY_END();
}

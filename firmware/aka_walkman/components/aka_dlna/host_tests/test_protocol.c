// The text the renderer reads and writes (ticket 040, FR-1, FR-4).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_dlna_desc.h"
#include "aka_dlna_gena.h"
#include "aka_dlna_http.h"
#include "aka_dlna_ssdp.h"
#include "aka_dlna_volume.h"
#include "aka_dlna_xml.h"
#include "unity.h"

#define UDN "uuid:616b6100-646c-4e61-8000-000000000001"

static const unsigned char PEER[4] = {192, 0, 2, 7};

void setUp(void) {}
void tearDown(void) {}

static aka_xml_span_t span(const char *text)
{
    return (aka_xml_span_t){.at = text, .len = strlen(text)};
}

static const char *text_of(const char *doc, const char *name)
{
    static char out[128];
    aka_xml_span_t inner;
    out[0] = '?';
    out[1] = '\0';
    if (aka_xml_find(span(doc), name, &inner, NULL)) {
        (void)aka_xml_text(inner, out, sizeof(out));
    }
    return out;
}

static void test_xml_finds_by_local_name_and_resolves_references(void)
{
    const char *doc = "<?xml version=\"1.0\"?><s:Body><!-- <Speed>9</Speed> -->"
                      "<u:Play x=\"a>b\"><InstanceID>0</InstanceID><Speed>1</Speed></u:Play>"
                      "<t:title>A &amp; B &lt;&#x41;&#233;&unknown;<![CDATA[<x>]]></t:title>"
                      "<empty/></s:Body>";
    TEST_ASSERT_EQUAL_STRING("1", text_of(doc, "Speed"));
    TEST_ASSERT_EQUAL_STRING("0", text_of(doc, "InstanceID"));
    TEST_ASSERT_EQUAL_STRING("A & B <A\xc3\xa9&unknown;<x>", text_of(doc, "title"));
    TEST_ASSERT_EQUAL_STRING("", text_of(doc, "empty"));
    TEST_ASSERT_EQUAL_STRING("?", text_of(doc, "missing"));
}

static void test_xml_survives_broken_documents(void)
{
    static const char *const BROKEN[] = {"<a>", "<a", "<", "<a><a></a>", "</a>", "<!--",
                                         "<![CDATA[", "<a x=\"", "<a>&#", "<a>&#xfffffffff;"};
    for (size_t i = 0; i < sizeof(BROKEN) / sizeof(BROKEN[0]); i++) {
        // Exactly sized, so that a read past the end is found.
        const size_t len = strlen(BROKEN[i]);
        char *copy = malloc(len);
        memcpy(copy, BROKEN[i], len);
        aka_xml_span_t inner;
        char out[16];
        if (aka_xml_find((aka_xml_span_t){copy, len}, "a", &inner, NULL)) {
            (void)aka_xml_text(inner, out, sizeof(out));
        }
        free(copy);
    }
    TEST_ASSERT_FALSE(aka_xml_safe("<!DOCTYPE x []>", 15));
    TEST_ASSERT_FALSE(aka_xml_safe("<a><!ENTITY b></a>", 18));
    TEST_ASSERT_TRUE(aka_xml_safe("<a/>", 4));
}

static void test_xml_text_is_cut_at_a_whole_character(void)
{
    char out[4];
    TEST_ASSERT_FALSE(aka_xml_text(span("ab\xc3\xa9"), out, sizeof(out)));
    TEST_ASSERT_EQUAL_STRING("ab", out);
    char escaped[16] = "x";
    TEST_ASSERT_TRUE(aka_xml_append_escaped(escaped, sizeof(escaped), "<&\x01"));
    TEST_ASSERT_EQUAL_STRING("x&lt;&amp;", escaped);
    TEST_ASSERT_FALSE(aka_xml_append_escaped(escaped, sizeof(escaped), "<<<<"));
    TEST_ASSERT_EQUAL_STRING("x&lt;&amp;", escaped);
}

static void test_attributes(void)
{
    aka_xml_span_t inner;
    aka_xml_span_t tag;
    char out[64];
    const char *doc = "<res size=\"1\" protocolInfo=\"http-get:*:audio/flac:a=b\">u</res>";
    TEST_ASSERT_TRUE(aka_xml_find(span(doc), "res", &inner, &tag));
    TEST_ASSERT_TRUE(aka_xml_attribute(tag, "protocolInfo", out, sizeof(out)));
    TEST_ASSERT_EQUAL_STRING("http-get:*:audio/flac:a=b", out);
    TEST_ASSERT_FALSE(aka_xml_attribute(tag, "duration", out, sizeof(out)));
    TEST_ASSERT_FALSE(aka_xml_attribute(tag, "a", out, sizeof(out))); // inside a value
}

static int parse(const char *text, aka_dlna_request_t *out)
{
    return aka_dlna_request_parse(text, strlen(text), out);
}

static void test_a_whole_request(void)
{
    aka_dlna_request_t request;
    const char *text = "POST /dlna/ctl/avt HTTP/1.1\r\nHost: 192.0.2.1:49152\r\n"
                       "SOAPAction: \"urn:x#Play\"\r\nContent-Length: 4\r\n\r\nbody";
    TEST_ASSERT_EQUAL(200, parse(text, &request));
    TEST_ASSERT_EQUAL(AKA_DLNA_POST, request.method);
    TEST_ASSERT_EQUAL_STRING("/dlna/ctl/avt", request.path);
    TEST_ASSERT_EQUAL_STRING("\"urn:x#Play\"", request.soap_action);
    TEST_ASSERT_EQUAL(4, request.body_len);
    TEST_ASSERT_EQUAL(strlen(text) - 4, request.head_len);
    for (size_t len = 0; len < strlen(text); len++) { // not all there yet
        TEST_ASSERT_EQUAL(0, aka_dlna_request_parse(text, len, &request));
    }
}

static void test_requests_that_are_refused(void)
{
    static const struct {
        const char *text;
        int status;
    } CASES[] = {
        {"PUT / HTTP/1.1\r\n\r\n", 501},
        {"GET / HTTP/2.0\r\n\r\n", 505},
        {"GET x HTTP/1.1\r\n\r\n", 400},
        {"GET\r\n\r\n", 400},
        {"\r\n\r\n", 400},
        {"POST /a HTTP/1.1\r\n\r\n", 411},
        {"POST /a HTTP/1.1\r\nContent-Length: 999999999\r\n\r\n", 413},
        {"POST /a HTTP/1.1\r\nContent-Length: -1\r\n\r\n", 400},
        {"POST /a HTTP/1.1\r\nContent-Length: 1\r\nContent-Length: 2\r\n\r\n", 400},
        {"POST /a HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n", 501},
        {"GET /a HTTP/1.1\r\nNoColon\r\n\r\n", 400},
        {"GET /a HTTP/1.1\r\nX: a\001b\r\n\r\n", 400},
        {"GET /a HTTP/1.1\r\nX: a\rb\r\n\r\n", 400},
        {"GET /aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
         " HTTP/1.1\r\n\r\n",
         404},
        {"SUBSCRIBE /a HTTP/1.1\r\nNT: aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\r\n\r\n",
         400},
    };
    aka_dlna_request_t request;
    for (size_t i = 0; i < sizeof(CASES) / sizeof(CASES[0]); i++) {
        TEST_ASSERT_EQUAL_MESSAGE(CASES[i].status, parse(CASES[i].text, &request),
                                  CASES[i].text);
    }
    static char endless[AKA_DLNA_HEAD_MAX + 8];
    memset(endless, 'a', sizeof(endless));
    TEST_ASSERT_EQUAL(431, aka_dlna_request_parse(endless, sizeof(endless), &request));
}

static void test_ipv4(void)
{
    unsigned char ip[4];
    TEST_ASSERT_TRUE(aka_dlna_ipv4("192.0.2.7", 9, ip));
    TEST_ASSERT_EQUAL_MEMORY(PEER, ip, 4);
    TEST_ASSERT_FALSE(aka_dlna_ipv4("192.0.2", 7, NULL));
    TEST_ASSERT_FALSE(aka_dlna_ipv4("192.0.2.256", 11, NULL));
    TEST_ASSERT_FALSE(aka_dlna_ipv4("192.0.2.7.1", 11, NULL));
    TEST_ASSERT_FALSE(aka_dlna_ipv4("nas.local", 9, NULL));
}

static unsigned search(const char *st, unsigned *mx)
{
    char message[256];
    snprintf(message, sizeof(message),
             "M-SEARCH * HTTP/1.1\r\nHOST:239.255.255.250:1900\r\nMAN:\"ssdp:discover\"\r\n"
             "MX:2\r\nST:%s\r\n\r\n",
             st);
    return aka_dlna_ssdp_search(message, strlen(message), UDN, mx);
}

static void test_ssdp(void)
{
    unsigned mx = 0;
    TEST_ASSERT_EQUAL(1u << 2, search("urn:schemas-upnp-org:device:MediaRenderer:1", &mx));
    TEST_ASSERT_EQUAL(2, mx);
    TEST_ASSERT_EQUAL(63, search("ssdp:all", &mx));
    TEST_ASSERT_EQUAL(1u << 1, search(UDN, &mx));
    TEST_ASSERT_EQUAL(0, search("urn:schemas-upnp-org:device:MediaServer:1", &mx));
    const char *notify = "NOTIFY * HTTP/1.1\r\nNT: ssdp:all\r\n\r\n";
    TEST_ASSERT_EQUAL(0, aka_dlna_ssdp_search(notify, strlen(notify), UDN, &mx));

    char out[AKA_DLNA_SSDP_BYTES];
    TEST_ASSERT_TRUE(aka_dlna_ssdp_reply(out, sizeof(out), 2, UDN,
                                         "http://192.0.2.1:49152/dlna/desc.xml") > 0);
    TEST_ASSERT_NOT_NULL(strstr(out, "LOCATION: http://192.0.2.1:49152/dlna/desc.xml\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(out, "ST: urn:schemas-upnp-org:device:MediaRenderer:1\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(out, "USN: " UDN "::urn:schemas-upnp-org:device:Media"));
    TEST_ASSERT_TRUE(aka_dlna_ssdp_notify(out, sizeof(out), 1, UDN, "x", false) > 0);
    TEST_ASSERT_NOT_NULL(strstr(out, "NTS: ssdp:byebye\r\nUSN: " UDN "\r\n"));
}

static void test_the_descriptions_name_the_services_and_the_player(void)
{
    char xml[AKA_DLNA_DEVICE_BYTES];
    TEST_ASSERT_TRUE(aka_dlna_device_xml(xml, sizeof(xml), "Kitchen <&>", UDN) > 0);
    TEST_ASSERT_NOT_NULL(strstr(xml, "device:MediaRenderer:1</deviceType>"));
    TEST_ASSERT_NOT_NULL(strstr(xml, "<friendlyName>Kitchen &lt;&amp;&gt;</friendlyName>"));
    TEST_ASSERT_NOT_NULL(strstr(xml, "service:AVTransport:1"));
    TEST_ASSERT_NOT_NULL(strstr(xml, "service:RenderingControl:1"));
    TEST_ASSERT_NOT_NULL(strstr(xml, "service:ConnectionManager:1"));
    TEST_ASSERT_NOT_NULL(strstr(aka_dlna_scpd(AKA_DLNA_AVT), "<name>Seek</name>"));
    TEST_ASSERT_NOT_NULL(strstr(aka_dlna_scpd(AKA_DLNA_RC), "<name>SetMute</name>"));
    TEST_ASSERT_NOT_NULL(strstr(aka_dlna_scpd(AKA_DLNA_CM), "<name>GetProtocolInfo</name>"));
}

// ---------------- subscriptions ----------------

static int subscribe(aka_dlna_gena_t *gena, const char *callback, const char *sid,
                     uint32_t now, char *extra)
{
    aka_dlna_request_t request = {.method = AKA_DLNA_SUBSCRIBE};
    snprintf(request.callback, sizeof(request.callback), "%s", callback);
    snprintf(request.sid, sizeof(request.sid), "%s", sid);
    snprintf(request.nt, sizeof(request.nt), "%s", sid[0] == '\0' ? "upnp:event" : "");
    extra[0] = '\0';
    return aka_dlna_gena_subscribe(gena, AKA_DLNA_AVT, &request, PEER, now, 7, extra, 128);
}

static void test_callbacks_may_only_name_the_subscriber_itself(void)
{
    static const char *const REFUSED[] = {
        "",
        "http://192.0.2.7/x",            // no angle brackets
        "<http://192.0.2.8:80/x>",       // another host
        "<http://nas.local/x>",          // a name
        "<http://127.0.0.1/x>",          // the player itself
        "<https://192.0.2.7/x>",         // not plain http
        "<http://192.0.2.7:0/x>",        // no port
        "<http://192.0.2.7:70000/x>",    // nor this
        "<http://192.0.2.7@10.0.0.1/x>", // a user name
        "<http://192.0.2.7/a b>",
    };
    static aka_dlna_gena_t gena;
    char extra[128];
    for (size_t i = 0; i < sizeof(REFUSED) / sizeof(REFUSED[0]); i++) {
        TEST_ASSERT_EQUAL_MESSAGE(412, subscribe(&gena, REFUSED[i], "", 0, extra), REFUSED[i]);
    }
    TEST_ASSERT_EQUAL(0, aka_dlna_gena_count(&gena));
}

static void test_a_subscription_lives_and_ends(void)
{
    aka_dlna_gena_t gena = {0};
    char extra[128];
    TEST_ASSERT_EQUAL(200, subscribe(&gena, "<http://192.0.2.7:5000/cb?a=1>", "", 0, extra));
    TEST_ASSERT_NOT_NULL(strstr(extra, "TIMEOUT: Second-1800"));
    char sid[AKA_DLNA_SID_MAX];
    TEST_ASSERT_EQUAL(1, sscanf(extra, "SID: %47s", sid));

    char out[512];
    TEST_ASSERT_EQUAL(0, aka_dlna_gena_next(&gena, 1)); // the first event is due
    TEST_ASSERT_TRUE(aka_dlna_gena_notify(&gena, 0, "<b/>", 4, out, sizeof(out)) > 0);
    TEST_ASSERT_NOT_NULL(strstr(out, "NOTIFY /cb?a=1 HTTP/1.1\r\nHOST: 192.0.2.7:5000\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(out, "SEQ: 0\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(out, "NTS: upnp:propchange\r\n"));
    aka_dlna_gena_changed(&gena, AKA_DLNA_AVT);
    TEST_ASSERT_EQUAL(-1, aka_dlna_gena_next(&gena, 2)); // one at a time
    aka_dlna_gena_done(&gena, 0, sid, true);
    TEST_ASSERT_EQUAL(0, aka_dlna_gena_next(&gena, 3));

    // The same callback again takes the same place.
    TEST_ASSERT_EQUAL(200, subscribe(&gena, "<http://192.0.2.7:5000/cb?a=1>", "", 4, extra));
    TEST_ASSERT_EQUAL(1, aka_dlna_gena_count(&gena));
    TEST_ASSERT_EQUAL(1, sscanf(extra, "SID: %47s", sid));
    TEST_ASSERT_EQUAL(200, subscribe(&gena, "", sid, 1000, extra)); // renewal
    TEST_ASSERT_EQUAL(412, subscribe(&gena, "", "uuid:none", 1000, extra));
    TEST_ASSERT_EQUAL(-1, aka_dlna_gena_next(&gena, 1000 + 1800u * 1000u)); // run out
    TEST_ASSERT_EQUAL(0, aka_dlna_gena_count(&gena));
}

static void test_the_table_is_bounded_and_the_silent_are_dropped(void)
{
    static aka_dlna_gena_t gena;
    char extra[128];
    char callback[64];
    for (int i = 0; i < AKA_DLNA_SUBS_MAX; i++) {
        snprintf(callback, sizeof(callback), "<http://192.0.2.7:%d/>", 4000 + i);
        TEST_ASSERT_EQUAL(200, subscribe(&gena, callback, "", 0, extra));
    }
    TEST_ASSERT_EQUAL(503, subscribe(&gena, "<http://192.0.2.7:9000/>", "", 0, extra));
    char sid[AKA_DLNA_SID_MAX];
    snprintf(sid, sizeof(sid), "%s", gena.subs[0].sid);
    char out[512];
    for (int i = 0; i < AKA_DLNA_NOTIFY_FAILURES; i++) {
        aka_dlna_gena_changed(&gena, AKA_DLNA_AVT);
        TEST_ASSERT_TRUE(aka_dlna_gena_notify(&gena, 0, "", 0, out, sizeof(out)) > 0);
        aka_dlna_gena_done(&gena, 0, sid, false);
    }
    TEST_ASSERT_EQUAL(AKA_DLNA_SUBS_MAX - 1, aka_dlna_gena_count(&gena));
}

// ---------------- the volume ----------------

// Steps for `ms` and returns the player's volume after.
static int run(aka_dlna_volume_t *volume, int now, uint32_t *at, uint32_t ms, bool heard)
{
    for (uint32_t end = *at + ms; *at < end;) {
        *at += 50;
        int next = -1;
        *volume = aka_dlna_volume_step(*volume, now, *at, heard, &next);
        now = next >= 0 ? next : now;
    }
    return now;
}

static void test_volume_goes_up_slowly_and_only_while_heard(void)
{
    uint32_t at = 0;
    aka_dlna_volume_t volume = aka_dlna_volume_start(30);
    volume = aka_dlna_volume_request(volume, 100, 30, at);
    TEST_ASSERT_EQUAL(100, aka_dlna_volume_report(volume, 30));
    int now = run(&volume, 30, &at, 10000, false); // nothing plays: it waits
    TEST_ASSERT_EQUAL(30, now);
    now = run(&volume, now, &at, 1000, true);
    TEST_ASSERT_INT_WITHIN(2, 50, now);
    now = run(&volume, now, &at, 5000, true);
    TEST_ASSERT_EQUAL(100, now);
}

static void test_volume_up_waits_out_the_start_and_down_is_at_once(void)
{
    uint32_t at = 100;
    aka_dlna_volume_t volume = aka_dlna_volume_guard(aka_dlna_volume_start(30), at);
    volume = aka_dlna_volume_request(volume, 60, 30, at);
    int now = run(&volume, 30, &at, AKA_DLNA_VOLUME_GUARD_MS - 100, true);
    TEST_ASSERT_EQUAL(30, now);
    now = run(&volume, now, &at, 3000, true);
    TEST_ASSERT_EQUAL(60, now);
    volume = aka_dlna_volume_request(volume, 5, now, at);
    now = run(&volume, now, &at, 50, false);
    TEST_ASSERT_EQUAL(5, now);
}

static void test_the_user_wins_and_gets_the_volume_back(void)
{
    uint32_t at = 0;
    aka_dlna_volume_t volume = aka_dlna_volume_start(30);
    volume = aka_dlna_volume_request(volume, 90, 30, at);
    int now = run(&volume, 30, &at, 1000, true);
    TEST_ASSERT_EQUAL(30, aka_dlna_volume_leave(volume, now)); // louder: back
    now = run(&volume, 20, &at, 1000, true); // a knob on the player
    TEST_ASSERT_EQUAL(20, now);
    TEST_ASSERT_EQUAL(-1, aka_dlna_volume_leave(volume, now));
    volume = aka_dlna_volume_request(volume, 10, now, at);
    now = run(&volume, now, &at, 100, true);
    TEST_ASSERT_EQUAL(-1, aka_dlna_volume_leave(volume, now)); // quieter: kept
}

static void test_mute_keeps_the_level(void)
{
    uint32_t at = 0;
    aka_dlna_volume_t volume = aka_dlna_volume_start(30);
    volume = aka_dlna_volume_mute(volume, true, 30, at);
    TEST_ASSERT_TRUE(aka_dlna_volume_muted(volume, 30));
    int now = run(&volume, 30, &at, 100, true);
    TEST_ASSERT_EQUAL(0, now);
    TEST_ASSERT_EQUAL(30, aka_dlna_volume_report(volume, now));
    TEST_ASSERT_EQUAL(30, aka_dlna_volume_leave(volume, now));
    volume = aka_dlna_volume_request(volume, 40, now, at); // while muted
    TEST_ASSERT_EQUAL(40, aka_dlna_volume_report(volume, now));
    TEST_ASSERT_EQUAL(0, run(&volume, now, &at, 1000, true));
    volume = aka_dlna_volume_mute(volume, false, 0, at);
    TEST_ASSERT_EQUAL(40, run(&volume, 0, &at, 3000, true));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_xml_finds_by_local_name_and_resolves_references);
    RUN_TEST(test_xml_survives_broken_documents);
    RUN_TEST(test_xml_text_is_cut_at_a_whole_character);
    RUN_TEST(test_attributes);
    RUN_TEST(test_a_whole_request);
    RUN_TEST(test_requests_that_are_refused);
    RUN_TEST(test_ipv4);
    RUN_TEST(test_ssdp);
    RUN_TEST(test_the_descriptions_name_the_services_and_the_player);
    RUN_TEST(test_callbacks_may_only_name_the_subscriber_itself);
    RUN_TEST(test_a_subscription_lives_and_ends);
    RUN_TEST(test_the_table_is_bounded_and_the_silent_are_dropped);
    RUN_TEST(test_volume_goes_up_slowly_and_only_while_heard);
    RUN_TEST(test_volume_up_waits_out_the_start_and_down_is_at_once);
    RUN_TEST(test_the_user_wins_and_gets_the_volume_back);
    RUN_TEST(test_mute_keeps_the_level);
    return UNITY_END();
}

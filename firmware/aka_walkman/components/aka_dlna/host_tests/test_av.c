// The renderer's actions as a control point sends them (ticket 040, FR-2,
// FR-3, FR-4).
#include <stdio.h>
#include <string.h>

#include "aka_dlna_av.h"
#include "unity.h"

static aka_dlna_av_t av;
static char reply[AKA_DLNA_REPLY_MAX];
static aka_dlna_todo_t todo;
static char body[4096];

void setUp(void) { aka_dlna_av_init(&av, 30); }
void tearDown(void) {}

static int act_at(aka_dlna_service_t service, const char *name, const char *args,
                  uint32_t now_ms)
{
    char header[128];
    snprintf(header, sizeof(header), "\"%s#%s\"", aka_dlna_service_type(service), name);
    snprintf(body, sizeof(body),
             "<?xml version=\"1.0\"?><s:Envelope><s:Body><u:%s><InstanceID>0</InstanceID>%s"
             "</u:%s></s:Body></s:Envelope>",
             name, args, name);
    return aka_dlna_av_action(&av, service, header, (aka_xml_span_t){body, strlen(body)}, 30,
                              now_ms, reply, &todo);
}

static int act(const char *name, const char *args)
{
    return act_at(AKA_DLNA_AVT, name, args, 1000);
}

#define HAS(text) TEST_ASSERT_NOT_NULL_MESSAGE(strstr(reply, text), reply)

static const char *const SET_FLAC =
    "<CurrentURI>http://192.0.2.7:8000/a.flac</CurrentURI><CurrentURIMetaData>"
    "&lt;DIDL-Lite&gt;&lt;item&gt;&lt;dc:title&gt;Song &amp;amp; more&lt;/dc:title&gt;"
    "&lt;upnp:artist&gt;Band&lt;/upnp:artist&gt;&lt;upnp:album&gt;LP&lt;/upnp:album&gt;"
    "&lt;res duration=\"0:00:09\" protocolInfo=\"http-get:*:audio/x-other:*\"&gt;x&lt;/res&gt;"
    "&lt;res duration=\"0:01:05.500\" protocolInfo=\"http-get:*:audio/flac:*\"&gt;"
    "http://192.0.2.7:8000/a.flac&lt;/res&gt;&lt;/item&gt;&lt;/DIDL-Lite&gt;"
    "</CurrentURIMetaData>";

static void play_it(void)
{
    TEST_ASSERT_EQUAL(200, act("SetAVTransportURI", SET_FLAC));
    TEST_ASSERT_EQUAL(200, act("Play", "<Speed>1</Speed>"));
    TEST_ASSERT_TRUE(aka_dlna_av_opened(&av, av.play_id, 0, 0));
}

static void test_set_uri_reads_the_metadata(void)
{
    TEST_ASSERT_EQUAL(200, act("SetAVTransportURI", SET_FLAC));
    TEST_ASSERT_EQUAL(AKA_DLNA_STOPPED, av.state);
    TEST_ASSERT_EQUAL_STRING("Song & more", av.title);
    TEST_ASSERT_EQUAL_STRING("Band", av.artist);
    TEST_ASSERT_EQUAL_STRING("LP", av.album);
    TEST_ASSERT_EQUAL_STRING("audio/flac", av.mime);
    TEST_ASSERT_EQUAL(65500, av.duration_ms);
    HAS("<u:SetAVTransportURIResponse");
}

static void test_play_waits_for_the_player_and_reports_the_state(void)
{
    TEST_ASSERT_EQUAL(500, act("Play", ""));
    HAS("<errorCode>702</errorCode>");
    TEST_ASSERT_EQUAL(200, act("SetAVTransportURI", SET_FLAC));
    TEST_ASSERT_EQUAL(500, act("Play", "<Speed>2</Speed>"));
    HAS("<errorCode>717</errorCode>");
    TEST_ASSERT_EQUAL(200, act("Play", "<Speed>1</Speed>"));
    TEST_ASSERT_EQUAL(AKA_DLNA_DO_OPEN, todo.act);
    TEST_ASSERT_TRUE(todo.later);
    TEST_ASSERT_EQUAL(AKA_DLNA_TRANSITIONING, av.state);
    TEST_ASSERT_FALSE(aka_dlna_av_opened(&av, av.play_id - 1, 0, 0)); // stale
    TEST_ASSERT_TRUE(aka_dlna_av_opened(&av, av.play_id, 0, 70000));
    TEST_ASSERT_EQUAL(200, act("GetTransportInfo", ""));
    HAS("<CurrentTransportState>PLAYING</CurrentTransportState>");
    aka_dlna_av_position(&av, 5400, 0);
    TEST_ASSERT_EQUAL(200, act("GetPositionInfo", ""));
    HAS("<TrackDuration>0:01:10</TrackDuration>");
    HAS("<RelTime>0:00:05</RelTime>");
    HAS("<TrackURI>http://192.0.2.7:8000/a.flac</TrackURI>");
    HAS("&lt;DIDL-Lite&gt;");
}

static void test_pause_resume_seek_stop(void)
{
    TEST_ASSERT_EQUAL(500, act("Pause", ""));
    HAS("<errorCode>701</errorCode>");
    play_it();
    TEST_ASSERT_EQUAL(200, act("Pause", ""));
    TEST_ASSERT_EQUAL(AKA_DLNA_DO_PAUSE, todo.act);
    TEST_ASSERT_EQUAL(AKA_DLNA_PAUSED, av.state);
    TEST_ASSERT_EQUAL(200, act("Play", "<Speed>1</Speed>"));
    TEST_ASSERT_EQUAL(AKA_DLNA_DO_RESUME, todo.act);
    TEST_ASSERT_EQUAL(200, act("Seek", "<Unit>REL_TIME</Unit><Target>00:00:05</Target>"));
    TEST_ASSERT_EQUAL(AKA_DLNA_DO_SEEK, todo.act);
    TEST_ASSERT_TRUE(todo.later);
    TEST_ASSERT_EQUAL(5000, av.seek_ms);
    TEST_ASSERT_EQUAL(500, act("Seek", "<Unit>TRACK_NR</Unit><Target>1</Target>"));
    HAS("<errorCode>710</errorCode>");
    TEST_ASSERT_EQUAL(500, act("Seek", "<Unit>REL_TIME</Unit><Target>9:00:00</Target>"));
    HAS("<errorCode>711</errorCode>");
    TEST_ASSERT_EQUAL(200, act("Stop", ""));
    TEST_ASSERT_EQUAL(AKA_DLNA_DO_STOP, todo.act);
    TEST_ASSERT_EQUAL(AKA_DLNA_STOPPED, av.state);
}

// Ticket 040, edge cases.
static void test_unsupported_and_unreachable_addresses(void)
{
    TEST_ASSERT_EQUAL(500, act("SetAVTransportURI",
                               "<CurrentURI>http://x/a.wma</CurrentURI><CurrentURIMetaData>"
                               "&lt;res protocolInfo=\"http-get:*:audio/x-ms-wma:*\"&gt;"
                               "http://x/a.wma&lt;/res&gt;</CurrentURIMetaData>"));
    HAS("<errorCode>714</errorCode>");
    TEST_ASSERT_EQUAL(AKA_DLNA_NO_MEDIA, av.state);
    static const char *const BAD[] = {"file:///sdcard/a.flac", "ftp://x/a", "http://x/a b",
                                      "http://x/a&#13;&#10;Host: y",
                                      "http://user:pw@x/a"};
    for (size_t i = 0; i < sizeof(BAD) / sizeof(BAD[0]); i++) {
        char args[128];
        snprintf(args, sizeof(args), "<CurrentURI>%s</CurrentURI>", BAD[i]);
        TEST_ASSERT_EQUAL_MESSAGE(500, act("SetAVTransportURI", args), BAD[i]);
        HAS("<errorCode>716</errorCode>");
    }
    TEST_ASSERT_EQUAL(200, act("SetAVTransportURI",
                               "<CurrentURI>http://127.0.0.1:1/x.flac</CurrentURI>"));
    TEST_ASSERT_EQUAL(200, act("Play", ""));
    TEST_ASSERT_TRUE(aka_dlna_av_opened(&av, av.play_id, AKA_DLNA_ERR_NOT_FOUND, 0));
    TEST_ASSERT_EQUAL(200, act("GetTransportInfo", ""));
    HAS("<CurrentTransportState>STOPPED</CurrentTransportState>");
    HAS("ERROR_OCCURRED");
}

static void test_the_end_of_the_music_and_keys_on_the_player(void)
{
    play_it();
    aka_dlna_av_paused(&av, true);
    TEST_ASSERT_EQUAL(AKA_DLNA_PAUSED, av.state);
    aka_dlna_av_paused(&av, false);
    TEST_ASSERT_EQUAL(AKA_DLNA_PLAYING, av.state);
    aka_dlna_av_closed(&av, av.play_id - 1);
    TEST_ASSERT_EQUAL(AKA_DLNA_PLAYING, av.state);
    aka_dlna_av_closed(&av, av.play_id);
    TEST_ASSERT_EQUAL(AKA_DLNA_STOPPED, av.state);
}

static void test_volume_and_mute(void)
{
    TEST_ASSERT_EQUAL(200, act_at(AKA_DLNA_RC, "SetVolume",
                                  "<Channel>Master</Channel><DesiredVolume>40</DesiredVolume>",
                                  0));
    TEST_ASSERT_EQUAL(200, act_at(AKA_DLNA_RC, "GetVolume", "<Channel>Master</Channel>", 0));
    HAS("<CurrentVolume>40</CurrentVolume>");
    TEST_ASSERT_EQUAL(500, act_at(AKA_DLNA_RC, "SetVolume",
                                  "<Channel>Master</Channel><DesiredVolume>101</DesiredVolume>",
                                  0));
    TEST_ASSERT_EQUAL(500, act_at(AKA_DLNA_RC, "SetVolume",
                                  "<Channel>LF</Channel><DesiredVolume>1</DesiredVolume>", 0));
    TEST_ASSERT_EQUAL(200, act_at(AKA_DLNA_RC, "SetMute",
                                  "<Channel>Master</Channel><DesiredMute>1</DesiredMute>", 0));
    TEST_ASSERT_EQUAL(200, act_at(AKA_DLNA_RC, "GetMute", "<Channel>Master</Channel>", 0));
    HAS("<CurrentMute>1</CurrentMute>");
}

static void test_the_formats_it_takes(void)
{
    TEST_ASSERT_EQUAL(200, act_at(AKA_DLNA_CM, "GetProtocolInfo", "", 0));
    static const char *const TYPES[] = {"audio/flac", "audio/mpeg", "audio/mp4", "audio/L16",
                                        "audio/wav", "audio/ogg"};
    for (size_t i = 0; i < sizeof(TYPES) / sizeof(TYPES[0]); i++) {
        HAS(TYPES[i]);
    }
}

static void test_bad_actions(void)
{
    TEST_ASSERT_EQUAL(500, act("Record", ""));
    HAS("<errorCode>401</errorCode>");
    const aka_xml_span_t dtd = {"<!DOCTYPE a><a/>", 16};
    char header[128];
    snprintf(header, sizeof(header), "\"%s#Stop\"", aka_dlna_service_type(AKA_DLNA_AVT));
    TEST_ASSERT_EQUAL(500, aka_dlna_av_action(&av, AKA_DLNA_AVT, header, dtd, 30, 0, reply,
                                              &todo));
    HAS("<errorCode>402</errorCode>");
    TEST_ASSERT_EQUAL(500, aka_dlna_av_action(&av, AKA_DLNA_AVT, "", dtd, 30, 0, reply, &todo));
    char other[] = "<a><InstanceID>1</InstanceID></a>";
    TEST_ASSERT_EQUAL(500, aka_dlna_av_action(&av, AKA_DLNA_AVT, header,
                                              (aka_xml_span_t){other, strlen(other)}, 30, 0,
                                              reply, &todo));
    HAS("<errorCode>718</errorCode>");
}

// Ticket 040, eval E-5 (the event's text).
static void test_the_event_carries_the_transport_state(void)
{
    static char event[AKA_DLNA_REPLY_MAX];
    play_it();
    TEST_ASSERT_TRUE(aka_dlna_av_event(&av, AKA_DLNA_AVT, 30, event, sizeof(event)) > 0);
    TEST_ASSERT_NOT_NULL(strstr(event, "<LastChange>"));
    TEST_ASSERT_NOT_NULL(strstr(event, "&lt;TransportState val=&quot;PLAYING&quot;/&gt;"));
    TEST_ASSERT_TRUE(aka_dlna_av_event(&av, AKA_DLNA_RC, 30, event, sizeof(event)) > 0);
    TEST_ASSERT_NOT_NULL(strstr(event, "Volume channel=&quot;Master&quot; val=&quot;30"));
    TEST_ASSERT_TRUE(aka_dlna_av_event(&av, AKA_DLNA_CM, 30, event, sizeof(event)) > 0);
    TEST_ASSERT_EQUAL(0, aka_dlna_av_event(&av, AKA_DLNA_AVT, 30, event, 64));
}

static void test_log_address_and_time(void)
{
    char out[64];
    aka_dlna_log_url("http://user:pw@192.168.1.20:8200/m/a.flac?token=1", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("***/m/a.flac", out);
    aka_dlna_log_url("https://music.example.org/a%20b.mp3#x", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("music.example.org/a%20b.mp3", out);
    aka_dlna_log_url("http://[fe80::1]:80/a", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("***/a", out);
    uint32_t ms = 0;
    TEST_ASSERT_TRUE(aka_dlna_time_parse("1:02:03.25", &ms));
    TEST_ASSERT_EQUAL(3723250, ms);
    TEST_ASSERT_FALSE(aka_dlna_time_parse("NOT_IMPLEMENTED", &ms));
    TEST_ASSERT_FALSE(aka_dlna_time_parse("1:99:00", &ms));
    TEST_ASSERT_TRUE(aka_dlna_mime_playable("audio/L16;rate=44100;channels=2"));
    TEST_ASSERT_FALSE(aka_dlna_mime_playable("video/mp4"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_set_uri_reads_the_metadata);
    RUN_TEST(test_play_waits_for_the_player_and_reports_the_state);
    RUN_TEST(test_pause_resume_seek_stop);
    RUN_TEST(test_unsupported_and_unreachable_addresses);
    RUN_TEST(test_the_end_of_the_music_and_keys_on_the_player);
    RUN_TEST(test_volume_and_mute);
    RUN_TEST(test_the_formats_it_takes);
    RUN_TEST(test_bad_actions);
    RUN_TEST(test_the_event_carries_the_transport_state);
    RUN_TEST(test_log_address_and_time);
    return UNITY_END();
}

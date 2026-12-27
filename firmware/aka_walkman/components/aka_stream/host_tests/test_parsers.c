// Addresses, HTTP and ICY replies, chunked coding, the ICY metadata of a
// stream, playlists and the station list (ticket 041, E-6).
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "aka_radio.h"
#include "aka_stream_http.h"
#include "aka_stream_icy.h"
#include "aka_stream_playlist.h"
#include "aka_stream_url.h"
#include "unity.h"

#define LIST "./card/.aka/stations.m3u"

void setUp(void)
{
    unlink(LIST);
    mkdir("./card", 0775);
}

void tearDown(void) {}

// ---------------- addresses ----------------

static void test_url_parts(void)
{
    aka_url_t url;
    TEST_ASSERT_TRUE(aka_url_parse("http://radio.example:8000/live.mp3?a=1#frag", &url));
    TEST_ASSERT_FALSE(url.tls);
    TEST_ASSERT_EQUAL_STRING("radio.example", url.host);
    TEST_ASSERT_EQUAL(8000, url.port);
    TEST_ASSERT_EQUAL_STRING("/live.mp3?a=1", url.path);
    TEST_ASSERT_TRUE(aka_url_parse("HTTPS://radio.example", &url));
    TEST_ASSERT_TRUE(url.tls);
    TEST_ASSERT_EQUAL(443, url.port);
    TEST_ASSERT_EQUAL_STRING("/", url.path);
}

static void test_url_refused(void)
{
    aka_url_t url;
    TEST_ASSERT_FALSE(aka_url_parse("ftp://host/x", &url));
    TEST_ASSERT_FALSE(aka_url_parse("http://user:secret@host/x", &url));
    TEST_ASSERT_FALSE(aka_url_parse("http://host/a b", &url));
    TEST_ASSERT_FALSE(aka_url_parse("http://host/a\r\nX: y", &url));
    TEST_ASSERT_FALSE(aka_url_parse("http://:80/", &url));
    TEST_ASSERT_FALSE(aka_url_parse("http://host:0/", &url));
    TEST_ASSERT_FALSE(aka_url_parse("http://host:70000/", &url));
}

static void resolves(const char *base, const char *reference, const char *expected)
{
    char out[AKA_STREAM_URL_MAX];
    TEST_ASSERT_TRUE(aka_url_resolve(base, reference, out, sizeof(out)));
    TEST_ASSERT_EQUAL_STRING(expected, out);
}

static void test_url_resolve(void)
{
    const char *base = "http://host:8000/dir/list.m3u?x=/y";
    resolves(base, "https://other/s", "https://other/s");
    resolves(base, "//other/s", "http://other/s");
    resolves(base, "/s", "http://host:8000/s");
    resolves(base, "s.mp3", "http://host:8000/dir/s.mp3");
    resolves(base, "/live?u=http://x/y", "http://host:8000/live?u=http://x/y");
    resolves(base, "s?u=http://x", "http://host:8000/dir/s?u=http://x");
    char out[AKA_STREAM_URL_MAX];
    TEST_ASSERT_FALSE(aka_url_resolve(base, "mms://other/s", out, sizeof(out)));
}

// ---------------- replies ----------------

static bool parse(const char *text, aka_http_head_t *head)
{
    const size_t end = aka_http_head_end((const uint8_t *)text, strlen(text));
    return end > 0 && aka_http_head_parse((const uint8_t *)text, end, head);
}

static void test_shoutcast_reply(void)
{
    aka_http_head_t head;
    TEST_ASSERT_TRUE(parse("ICY 200 OK\r\nicy-name:Test FM\r\nicy-br:128\r\n"
                           "content-type: Audio/MPEG; x=1\r\nicy-metaint:16000\r\n\r\nabc",
                           &head));
    TEST_ASSERT_EQUAL(200, head.status);
    TEST_ASSERT_TRUE(head.icy);
    TEST_ASSERT_EQUAL_STRING("audio/mpeg", head.content_type);
    TEST_ASSERT_EQUAL_STRING("Test FM", head.name);
    TEST_ASSERT_EQUAL(128, head.bitrate_kbps);
    TEST_ASSERT_EQUAL(16000, head.metaint);
    TEST_ASSERT_EQUAL(-1, head.content_length);
}

static void test_http_reply(void)
{
    aka_http_head_t head;
    TEST_ASSERT_TRUE(parse("HTTP/1.1 302 Found\nLocation: /next\nContent-Length: 12\n"
                           "Transfer-Encoding: chunked\nContent-Range: bytes 100-199/200\n\n",
                           &head));
    TEST_ASSERT_EQUAL(302, head.status);
    TEST_ASSERT_FALSE(head.icy);
    TEST_ASSERT_TRUE(head.chunked);
    TEST_ASSERT_EQUAL_STRING("/next", head.location);
    TEST_ASSERT_EQUAL(12, head.content_length);
    TEST_ASSERT_EQUAL(100, head.range_start);
    TEST_ASSERT_FALSE(parse("SMTP 200 hello\r\n\r\n", &head));
    TEST_ASSERT_EQUAL(0, aka_http_head_end((const uint8_t *)"HTTP/1.1 200 OK\r\n", 17));
}

static void test_chunked_in_pieces(void)
{
    const char *coded = "5\r\nhello\r\n7;x=y\r\n, world\r\n0\r\n\r\n";
    for (size_t piece = 1; piece <= strlen(coded); piece += 3) {
        aka_chunked_t chunked;
        aka_chunked_reset(&chunked);
        char out[64] = "";
        size_t used = 0;
        for (size_t at = 0; at < strlen(coded); at += piece) {
            uint8_t part[64];
            const size_t len = strlen(coded) - at < piece ? strlen(coded) - at : piece;
            memcpy(part, coded + at, len);
            const size_t got = aka_chunked_decode(&chunked, part, len);
            memcpy(out + used, part, got);
            used += got;
        }
        TEST_ASSERT_EQUAL_STRING_LEN("hello, world", out, 12);
        TEST_ASSERT_EQUAL(12, used);
        TEST_ASSERT_TRUE(chunked.done);
        TEST_ASSERT_FALSE(chunked.failed);
    }
}

static void test_chunked_broken(void)
{
    aka_chunked_t chunked;
    aka_chunked_reset(&chunked);
    uint8_t data[] = "not a size\r\nx";
    TEST_ASSERT_EQUAL(0, aka_chunked_decode(&chunked, data, sizeof(data) - 1));
    TEST_ASSERT_TRUE(chunked.failed);
}

// ---------------- ICY metadata ----------------

#define METAINT 16000
#define BLOCKS 3

static struct {
    size_t audio;
    bool audio_wrong;
    int titles;
    char title[BLOCKS][AKA_STREAM_TEXT_MAX];
} heard;

static void on_audio(void *ctx, const uint8_t *data, size_t len)
{
    (void)ctx;
    for (size_t i = 0; i < len; i++) {
        heard.audio_wrong |= data[i] != (uint8_t)((heard.audio + i) * 7);
    }
    heard.audio += len;
}

static void on_title(void *ctx, const char *title)
{
    (void)ctx;
    if (heard.titles < BLOCKS) {
        snprintf(heard.title[heard.titles], AKA_STREAM_TEXT_MAX, "%s", title);
    }
    heard.titles++;
}

static size_t put_block(uint8_t *out, const char *text)
{
    const size_t blocks = (strlen(text) + 15) / 16;
    out[0] = (uint8_t)blocks;
    memset(out + 1, 0, blocks * 16);
    memcpy(out + 1, text, strlen(text));
    return 1 + blocks * 16;
}

static void test_icy_three_blocks(void)
{
    static const char *const BLOCK[BLOCKS] = {
        "StreamTitle='One - First';StreamUrl='';",
        "StreamTitle='It's a \"test\"';",
        "StreamTitle='Caf\xe9 ;)';",
    };
    static uint8_t stream[BLOCKS * (METAINT + 256) + 100];
    size_t len = 0;
    size_t audio = 0;
    for (int b = 0; b < BLOCKS; b++) {
        for (int i = 0; i < METAINT; i++) {
            stream[len++] = (uint8_t)(audio++ * 7);
        }
        len += put_block(stream + len, BLOCK[b]);
    }
    for (int i = 0; i < 100; i++) {
        stream[len++] = (uint8_t)(audio++ * 7);
    }
    static const size_t PIECES[] = {1, 7, 4096, sizeof(stream)};
    const aka_icy_sink_t sink = {.audio = on_audio, .title = on_title};
    for (size_t p = 0; p < sizeof(PIECES) / sizeof(PIECES[0]); p++) {
        static aka_icy_t icy;
        aka_icy_reset(&icy, METAINT);
        memset(&heard, 0, sizeof(heard));
        for (size_t at = 0; at < len; at += PIECES[p]) {
            aka_icy_feed(&icy, stream + at, len - at < PIECES[p] ? len - at : PIECES[p], &sink);
        }
        TEST_ASSERT_EQUAL(audio, heard.audio);
        TEST_ASSERT_FALSE(heard.audio_wrong);
        TEST_ASSERT_EQUAL(BLOCKS, heard.titles);
        TEST_ASSERT_EQUAL_STRING("One - First", heard.title[0]);
        TEST_ASSERT_EQUAL_STRING("It's a \"test\"", heard.title[1]);
        TEST_ASSERT_EQUAL_STRING("Caf\xc3\xa9 ;)", heard.title[2]); // from Latin-1
    }
}

static void test_icy_empty_blocks_and_none(void)
{
    static aka_icy_t icy;
    const aka_icy_sink_t sink = {.audio = on_audio, .title = on_title};
    const uint8_t stream[] = {0, 7, 14, 21, 0 /* empty block */, 28, 35, 42, 49};
    aka_icy_reset(&icy, 4);
    memset(&heard, 0, sizeof(heard));
    aka_icy_feed(&icy, stream, sizeof(stream), &sink);
    TEST_ASSERT_EQUAL(8, heard.audio);
    TEST_ASSERT_FALSE(heard.audio_wrong);
    TEST_ASSERT_EQUAL(0, heard.titles);
    char title[8];
    TEST_ASSERT_FALSE(aka_icy_title("StreamUrl='x';", title, sizeof(title)));
    // Cut at a whole character.
    TEST_ASSERT_TRUE(aka_icy_title("StreamTitle='abcdef\xc3\xa9g';", title, sizeof(title)));
    TEST_ASSERT_EQUAL_STRING("abcdef", title);
}

// ---------------- playlists ----------------

static void first_is(const char *text, const char *expected)
{
    char url[AKA_STREAM_URL_MAX] = "";
    TEST_ASSERT_TRUE(aka_playlist_first(text, "http://host/a/list", url, sizeof(url)));
    TEST_ASSERT_EQUAL_STRING(expected, url);
}

static void test_playlists(void)
{
    first_is("#EXTM3U\r\n#EXTINF:-1,x\r\nhttp://s1:8000/a\r\nhttp://s2/b\r\n",
             "http://s1:8000/a");
    first_is("[playlist]\nNumberOfEntries=2\nFile1=http://s1/a?k=v\nTitle1=x\n",
             "http://s1/a?k=v");
    first_is("\xef\xbb\xbfstream.mp3 \n", "http://host:80/a/stream.mp3");
    char url[AKA_STREAM_URL_MAX];
    TEST_ASSERT_FALSE(aka_playlist_first("#EXTM3U\n#EXT-X-VERSION:3\nseg.ts\n",
                                         "http://host/x", url, sizeof(url)));
    TEST_ASSERT_FALSE(aka_playlist_first("<html>\n</html>\n", "http://host/x", url,
                                         sizeof(url)));
    aka_url_t at;
    TEST_ASSERT_TRUE(aka_url_parse("http://h/x.PLS?y", &at));
    TEST_ASSERT_TRUE(aka_playlist_is("", &at));
    TEST_ASSERT_TRUE(aka_playlist_is("audio/x-scpls", &at));
    TEST_ASSERT_FALSE(aka_playlist_is("audio/mpeg", &at));
}

// ---------------- the station list ----------------

static aka_station_t stations[AKA_RADIO_STATIONS_MAX];

static size_t load(void)
{
    return aka_stations_load(LIST, stations, AKA_RADIO_STATIONS_MAX);
}

static void write_list(const char *text)
{
    mkdir("./card/.aka", 0775);
    FILE *file = fopen(LIST, "w");
    TEST_ASSERT_NOT_NULL(file);
    fputs(text, file);
    fclose(file);
}

static void assert_list(const char *expected)
{
    char text[1024] = "";
    FILE *file = fopen(LIST, "r");
    TEST_ASSERT_NOT_NULL(file);
    const size_t got = fread(text, 1, sizeof(text) - 1, file);
    fclose(file);
    text[got] = '\0';
    TEST_ASSERT_EQUAL_STRING(expected, text);
}

static void test_m3u_with_extinf(void)
{
    write_list("\xef\xbb\xbf#EXTM3U\r\n#EXTINF:-1,First FM\r\nhttp://one/live\r\n"
               "\r\n# mine\r\n#EXTINF:-1,Second, the\r\n#AKA:FAV\r\nhttps://two/s\r\n"
               "http://three/unnamed\r\nnot a url\r\n");
    TEST_ASSERT_EQUAL(3, load());
    TEST_ASSERT_EQUAL_STRING("First FM", stations[0].name);
    TEST_ASSERT_EQUAL_STRING("http://one/live", stations[0].url);
    TEST_ASSERT_FALSE(stations[0].favourite);
    TEST_ASSERT_EQUAL_STRING("Second, the", stations[1].name);
    TEST_ASSERT_TRUE(stations[1].favourite);
    TEST_ASSERT_EQUAL_STRING("three", stations[2].name);
}

static void test_add_makes_the_list(void)
{
    TEST_ASSERT_EQUAL(0, load());
    TEST_ASSERT_EQUAL(ESP_OK, aka_stations_add(LIST, "test", "http://h:8000/stream"));
    assert_list("#EXTM3U\n#EXTINF:-1,test\nhttp://h:8000/stream\n");
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_stations_add(LIST, "x", "file:///etc"));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_stations_add(LIST, "a\nb", "http://h/"));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_stations_add(LIST, "", "http://h/"));
    TEST_ASSERT_EQUAL(1, load());
}

static void test_add_after_an_open_line(void)
{
    write_list("http://one/a");
    TEST_ASSERT_EQUAL(ESP_OK, aka_stations_add(LIST, "two", "http://two/b"));
    assert_list("http://one/a\n#EXTINF:-1,two\nhttp://two/b\n");
}

static void test_favourite_keeps_other_lines(void)
{
    write_list("#EXTM3U\n# mine\n#EXTINF:-1,a\nhttp://a/\n#EXTINF:-1,b\nhttp://b/\n");
    TEST_ASSERT_EQUAL(ESP_OK, aka_stations_set_favourite(LIST, 1, true));
    TEST_ASSERT_EQUAL(ESP_OK, aka_stations_set_favourite(LIST, 1, true));
    assert_list("#EXTM3U\n# mine\n#EXTINF:-1,a\nhttp://a/\n#EXTINF:-1,b\n#AKA:FAV\nhttp://b/\n");
    TEST_ASSERT_EQUAL(ESP_OK, aka_stations_set_favourite(LIST, 1, false));
    assert_list("#EXTM3U\n# mine\n#EXTINF:-1,a\nhttp://a/\n#EXTINF:-1,b\nhttp://b/\n");
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, aka_stations_set_favourite(LIST, 2, true));
}

static void test_a_long_line_is_left_as_it_is(void)
{
    static char list[1600];
    static char expected[1600];
    char note[700];
    memset(note, 'n', sizeof(note) - 1);
    note[0] = '#';
    note[sizeof(note) - 1] = '\0';
    snprintf(list, sizeof(list), "#EXTINF:-1,a\nhttp://a/\n%s\n#EXTINF:-1,b\nhttp://b/\n",
             note);
    write_list(list);
    TEST_ASSERT_EQUAL(2, load());
    TEST_ASSERT_EQUAL(ESP_OK, aka_stations_set_favourite(LIST, 1, true));
    snprintf(expected, sizeof(expected),
             "#EXTINF:-1,a\nhttp://a/\n%s\n#EXTINF:-1,b\n#AKA:FAV\nhttp://b/\n", note);
    char text[1600] = "";
    FILE *file = fopen(LIST, "r");
    TEST_ASSERT_NOT_NULL(file);
    text[fread(text, 1, sizeof(text) - 1, file)] = '\0';
    fclose(file);
    TEST_ASSERT_EQUAL_STRING(expected, text);
}

static void test_remove(void)
{
    write_list("#EXTM3U\n#EXTINF:-1,a\nhttp://a/\n#EXTINF:-1,b\nhttp://b/\n");
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, aka_stations_remove(LIST, 2));
    TEST_ASSERT_EQUAL(ESP_OK, aka_stations_remove(LIST, 0));
    assert_list("#EXTM3U\n#EXTINF:-1,b\nhttp://b/\n");
    TEST_ASSERT_EQUAL(ESP_OK, aka_stations_remove(LIST, 0));
    TEST_ASSERT_NOT_EQUAL(0, access(LIST, F_OK)); // the last one takes the file
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, aka_stations_remove(LIST, 0));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_url_parts);
    RUN_TEST(test_url_refused);
    RUN_TEST(test_url_resolve);
    RUN_TEST(test_shoutcast_reply);
    RUN_TEST(test_http_reply);
    RUN_TEST(test_chunked_in_pieces);
    RUN_TEST(test_chunked_broken);
    RUN_TEST(test_icy_three_blocks);
    RUN_TEST(test_icy_empty_blocks_and_none);
    RUN_TEST(test_playlists);
    RUN_TEST(test_m3u_with_extinf);
    RUN_TEST(test_add_makes_the_list);
    RUN_TEST(test_add_after_an_open_line);
    RUN_TEST(test_favourite_keeps_other_lines);
    RUN_TEST(test_remove);
    RUN_TEST(test_a_long_line_is_left_as_it_is);
    return UNITY_END();
}

// The badge and its two parts, the times and the look into MP4 and Ogg files.
#include <stdio.h>
#include <string.h>

#include "aka_np_priv.h"
#include "unity.h"

void setUp(void) {}

void tearDown(void) {}

static void assert_badge(const char *expected, const char *format, aka_np_kind_t kind)
{
    char badge[AKA_SESSION_FORMAT_MAX];
    aka_np_badge(badge, sizeof(badge), format, kind);
    TEST_ASSERT_EQUAL_STRING(expected, badge);
}

static void test_badges_of_the_ticket(void)
{
    assert_badge("FLAC 16/44", "FLAC 16/44.1", AKA_NP_KIND_UNKNOWN);
    assert_badge("FLAC 24/192", "FLAC 24/192", AKA_NP_KIND_UNKNOWN);
    assert_badge("DSD64", "DSF 1/176.4", AKA_NP_KIND_UNKNOWN);
    assert_badge("MP3", "MP3 16/44.1", AKA_NP_KIND_UNKNOWN);
    assert_badge("AAC", "AAC 16/44.1", AKA_NP_KIND_UNKNOWN);
}

static void test_badges_of_other_files(void)
{
    assert_badge("DSD128", "DFF 1/352.8", AKA_NP_KIND_UNKNOWN);
    assert_badge("WAV 24/96", "WAV 24/96", AKA_NP_KIND_UNKNOWN);
    assert_badge("AIFF 16/48", "AIF 16/48", AKA_NP_KIND_UNKNOWN);
    assert_badge("APE 16/44", "APE 16/44.1", AKA_NP_KIND_UNKNOWN);
    assert_badge("WV 24/88", "WV 24/88.2", AKA_NP_KIND_UNKNOWN);
    assert_badge("WMA", "WMA 16/44.1", AKA_NP_KIND_UNKNOWN);
}

static void test_badges_that_need_a_look_into_the_file(void)
{
    assert_badge("M4A", "M4A 16/44.1", AKA_NP_KIND_UNKNOWN);
    assert_badge("AAC", "M4A 16/44.1", AKA_NP_KIND_AAC);
    assert_badge("ALAC 24/96", "M4A 24/96", AKA_NP_KIND_ALAC);
    assert_badge("OGG", "OGG 16/44.1", AKA_NP_KIND_UNKNOWN);
    assert_badge("OPUS", "OGG 16/48", AKA_NP_KIND_OPUS);
    assert_badge("OPUS", "OPUS 16/48", AKA_NP_KIND_UNKNOWN);
    assert_badge("VORBIS", "OGG 16/44.1", AKA_NP_KIND_VORBIS);
    assert_badge("FLAC 16/44", "OGG 16/44.1", AKA_NP_KIND_FLAC);
    assert_badge("OGA", "OGA 16/48", AKA_NP_KIND_UNKNOWN);
    assert_badge("OPUS", "OGA 16/48", AKA_NP_KIND_OPUS);
    assert_badge("MKA", "MKA 16/48", AKA_NP_KIND_UNKNOWN);
    assert_badge("OPUS", "MKA 16/48", AKA_NP_KIND_OPUS);
    assert_badge("FLAC 24/96", "MKA 24/96", AKA_NP_KIND_FLAC);
}

static void test_a_format_of_another_shape_is_kept(void)
{
    assert_badge("", "", AKA_NP_KIND_UNKNOWN);
    assert_badge("AirPlay", "AirPlay", AKA_NP_KIND_UNKNOWN);
    assert_badge("Lossless stream", "Lossless stream", AKA_NP_KIND_UNKNOWN);
    assert_badge("FLAC 24/", "FLAC 24/", AKA_NP_KIND_UNKNOWN);
    assert_badge("16/44", "16/44.1", AKA_NP_KIND_UNKNOWN); // a stream without a name
}

static void test_times(void)
{
    char text[AKA_NP_TIME_BYTES];
    aka_np_time(text, sizeof(text), 0);
    TEST_ASSERT_EQUAL_STRING("0:00", text);
    aka_np_time(text, sizeof(text), 92);
    TEST_ASSERT_EQUAL_STRING("1:32", text);
    aka_np_time(text, sizeof(text), 3599);
    TEST_ASSERT_EQUAL_STRING("59:59", text);
    aka_np_time(text, sizeof(text), 3600);
    TEST_ASSERT_EQUAL_STRING("1:00:00", text);
    aka_np_time(text, sizeof(text), 3723);
    TEST_ASSERT_EQUAL_STRING("1:02:03", text);
    aka_np_time(text, sizeof(text), UINT32_MAX);
    TEST_ASSERT_EQUAL_STRING("1193046:28:15", text);
}

static void assert_parts(const char *badge, const char *codec, const char *bits)
{
    char first[AKA_SESSION_FORMAT_MAX];
    char second[AKA_SESSION_FORMAT_MAX];
    aka_np_split_badge(badge, first, second, sizeof(first));
    TEST_ASSERT_EQUAL_STRING_MESSAGE(codec, first, badge);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(bits, second, badge);
}

static void test_the_parts_of_a_badge(void)
{
    assert_parts("FLAC 24/96", "FLAC", "24/96");
    assert_parts("DSD64", "DSD64", "");
    assert_parts("MP3", "MP3", "");
    assert_parts("16/44", "", "16/44");
    assert_parts("Lossless stream", "Lossless stream", "");
    assert_parts("", "", "");
}

// Files for the sniffer are built here: boxes of an MP4, the head of an Ogg.
static uint8_t file_bytes[512];
static size_t file_size;

static void put(const void *bytes, size_t size)
{
    TEST_ASSERT_TRUE(file_size + size <= sizeof(file_bytes));
    memcpy(file_bytes + file_size, bytes, size);
    file_size += size;
}

static void put32(uint32_t value)
{
    const uint8_t bytes[] = {(uint8_t)(value >> 24), (uint8_t)(value >> 16), (uint8_t)(value >> 8),
                             (uint8_t)value};
    put(bytes, sizeof(bytes));
}

static size_t open_box(const char *type)
{
    const size_t at = file_size;
    put32(0);
    put(type, 4);
    return at;
}

static void close_box(size_t at)
{
    const uint32_t size = (uint32_t)(file_size - at);
    const size_t end = file_size;
    file_size = at;
    put32(size);
    file_size = end;
}

static void put_track(const char *codec)
{
    const size_t trak = open_box("trak");
    const size_t mdia = open_box("mdia");
    const size_t minf = open_box("minf");
    const size_t stbl = open_box("stbl");
    const size_t stsd = open_box("stsd");
    put32(0); // version and flags
    put32(1); // entries
    const size_t entry = open_box(codec);
    put32(0);
    close_box(entry);
    close_box(stsd);
    close_box(stbl);
    close_box(minf);
    close_box(mdia);
    close_box(trak);
}

static aka_np_kind_t sniff_built(const char *name)
{
    FILE *file = fopen(name, "wb");
    TEST_ASSERT_NOT_NULL(file);
    TEST_ASSERT_EQUAL(file_size, fwrite(file_bytes, 1, file_size, file));
    fclose(file);
    const aka_np_kind_t kind = aka_np_sniff(name);
    remove(name);
    return kind;
}

// ftyp, the sound data, then moov with a picture track before the sound.
static void build_mp4(const char *codec)
{
    file_size = 0;
    const size_t ftyp = open_box("ftyp");
    put("M4A ", 4);
    close_box(ftyp);
    const size_t mdat = open_box("mdat");
    put("sound", 5);
    close_box(mdat);
    const size_t moov = open_box("moov");
    put_track("jpeg");
    put_track(codec);
    close_box(moov);
}

static void test_sniff_mp4(void)
{
    build_mp4("alac");
    TEST_ASSERT_EQUAL(AKA_NP_KIND_ALAC, sniff_built("np_alac.m4a"));
    build_mp4("mp4a");
    TEST_ASSERT_EQUAL(AKA_NP_KIND_AAC, sniff_built("np_aac.M4A"));
    build_mp4("samr");
    TEST_ASSERT_EQUAL(AKA_NP_KIND_UNKNOWN, sniff_built("np_other.mp4"));
}

static void test_sniff_broken_mp4(void)
{
    build_mp4("alac");
    file_size /= 2;
    TEST_ASSERT_EQUAL(AKA_NP_KIND_UNKNOWN, sniff_built("np_short.m4a"));

    file_size = 0;
    put32(4); // smaller than its own header
    put("moov", 4);
    TEST_ASSERT_EQUAL(AKA_NP_KIND_UNKNOWN, sniff_built("np_bad.m4a"));

    file_size = 0;
    TEST_ASSERT_EQUAL(AKA_NP_KIND_UNKNOWN, sniff_built("np_empty.m4a"));
}

static aka_np_kind_t sniff_ogg(const char *first_packet, size_t length)
{
    static const char page[28] = "OggS";
    file_size = 0;
    put(page, sizeof(page));
    put(first_packet, length);
    return sniff_built("np_test.ogg");
}

static void test_sniff_ogg(void)
{
    TEST_ASSERT_EQUAL(AKA_NP_KIND_OPUS, sniff_ogg("OpusHead", 8));
    TEST_ASSERT_EQUAL(AKA_NP_KIND_VORBIS, sniff_ogg("\x01vorbis", 7));
    TEST_ASSERT_EQUAL(AKA_NP_KIND_FLAC, sniff_ogg("\x7f"
                                                  "FLAC",
                                                  5));
    TEST_ASSERT_EQUAL(AKA_NP_KIND_UNKNOWN, sniff_ogg("Speex   ", 8));
}

// The id `before` bytes into the file, so that it can lie across two reads.
static aka_np_kind_t sniff_mka(const char *id, size_t before)
{
    static const uint8_t zeros[sizeof(file_bytes)];
    file_size = 0;
    put(zeros, before);
    put(id, strlen(id));
    return sniff_built("np_test.mka");
}

static void test_sniff_mka(void)
{
    TEST_ASSERT_EQUAL(AKA_NP_KIND_OPUS, sniff_mka("A_OPUS", 40));
    TEST_ASSERT_EQUAL(AKA_NP_KIND_VORBIS, sniff_mka("A_VORBIS", 253));
    TEST_ASSERT_EQUAL(AKA_NP_KIND_FLAC, sniff_mka("A_FLAC", 300));
    TEST_ASSERT_EQUAL(AKA_NP_KIND_UNKNOWN, sniff_mka("A_AC3", 40));
}

static void test_sniff_opens_only_what_it_can_read(void)
{
    TEST_ASSERT_EQUAL(AKA_NP_KIND_UNKNOWN, aka_np_sniff("no/such.m4a"));
    TEST_ASSERT_EQUAL(AKA_NP_KIND_UNKNOWN, aka_np_sniff("song.flac"));
    TEST_ASSERT_EQUAL(AKA_NP_KIND_UNKNOWN, aka_np_sniff("noextension"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_badges_of_the_ticket);
    RUN_TEST(test_badges_of_other_files);
    RUN_TEST(test_badges_that_need_a_look_into_the_file);
    RUN_TEST(test_a_format_of_another_shape_is_kept);
    RUN_TEST(test_times);
    RUN_TEST(test_the_parts_of_a_badge);
    RUN_TEST(test_sniff_mp4);
    RUN_TEST(test_sniff_broken_mp4);
    RUN_TEST(test_sniff_ogg);
    RUN_TEST(test_sniff_mka);
    RUN_TEST(test_sniff_opens_only_what_it_can_read);
    return UNITY_END();
}

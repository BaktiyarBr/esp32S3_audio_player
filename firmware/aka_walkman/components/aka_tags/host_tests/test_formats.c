// Every tag format, the fields of each, and which tag wins.
#include <string.h>

#include "aka_tags.h"
#include "tag_files.h"
#include "unity.h"

static blob_t frames;
static blob_t block;
static blob_t file;
static aka_tags_t tags;

void setUp(void)
{
    frames.len = 0;
    block.len = 0;
    file.len = 0;
}

void tearDown(void) {}

static void read_file(const char *name)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_tags_read(save(name, &file), &tags));
    TEST_ASSERT_FALSE(tags.corrupt);
}

static void assert_common_fields(void)
{
    TEST_ASSERT_EQUAL_STRING("Test Title", tags.title);
    TEST_ASSERT_EQUAL_STRING("Test Artist", tags.artist);
    TEST_ASSERT_EQUAL_STRING("Test Album", tags.album);
    TEST_ASSERT_EQUAL_STRING("Band", tags.album_artist);
    TEST_ASSERT_EQUAL_UINT16(3, tags.track);
    TEST_ASSERT_EQUAL_UINT16(9, tags.track_total);
    TEST_ASSERT_EQUAL_UINT16(1, tags.disc);
    TEST_ASSERT_EQUAL_UINT16(2, tags.disc_total);
    TEST_ASSERT_EQUAL_UINT16(1999, tags.year);
    TEST_ASSERT_EQUAL_STRING("Jazz", tags.genre);
    TEST_ASSERT_TRUE(tags.track_gain.has_gain);
    TEST_ASSERT_EQUAL_FLOAT(-6.5f, tags.track_gain.gain_db);
    TEST_ASSERT_EQUAL_FLOAT(0.988f, tags.track_gain.peak);
    TEST_ASSERT_EQUAL_FLOAT(-7.0f, tags.album_gain.gain_db);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, tags.album_gain.peak);
}

static const char *const comments[] = {
    "title=Test Title",
    "ARTIST=Test Artist",
    "Album=Test Album",
    "ALBUMARTIST=Band",
    "TRACKNUMBER=3",
    "TRACKTOTAL=9",
    "DISCNUMBER=1/2",
    "DATE=1999-05-04",
    "GENRE=Jazz",
    "REPLAYGAIN_TRACK_GAIN=-6.50 dB",
    "REPLAYGAIN_TRACK_PEAK=0.988",
    "REPLAYGAIN_ALBUM_GAIN=-7.00 dB",
    "REPLAYGAIN_ALBUM_PEAK=1.0",
};
#define COMMENTS ((int)(sizeof(comments) / sizeof(comments[0])))

static const char *const ape_items[][2] = {
    {"Title", "Test Title"},
    {"Artist", "Test Artist"},
    {"Album", "Test Album"},
    {"Album Artist", "Band"},
    {"Track", "3/9"},
    {"Disc", "1/2"},
    {"Year", "1999"},
    {"Genre", "Jazz"},
    {"replaygain_track_gain", "-6.50 dB"},
    {"replaygain_track_peak", "0.988"},
    {"replaygain_album_gain", "-7.00 dB"},
    {"replaygain_album_peak", "1.0"},
};
#define APE_ITEMS ((int)(sizeof(ape_items) / sizeof(ape_items[0])))

static void put_common_frames(int version)
{
    put_string(&frames, version, "TIT2", "Test Title");
    put_string(&frames, version, "TPE1", "Test Artist");
    put_string(&frames, version, "TALB", "Test Album");
    put_string(&frames, version, "TPE2", "Band");
    put_string(&frames, version, "TRCK", "3/9");
    put_string(&frames, version, "TPOS", "1/2");
    put_string(&frames, version, version == 3 ? "TYER" : "TDRC", "1999");
    put_string(&frames, version, "TCON", "(8)");
    const char *const gains[] = {"replaygain_track_gain\0-6.50 dB",
                                 "replaygain_track_peak\0000.988",
                                 "replaygain_album_gain\0-7.00 dB", "replaygain_album_peak\0001.0"};
    for (int i = 0; i < 4; i++) {
        const size_t name = strlen(gains[i]) + 1;
        put_text(&frames, version, "TXXX", 0, gains[i], name + strlen(gains[i] + name));
    }
}

static void test_id3v23(void)
{
    put_common_frames(3);
    put_id3v2(&file, 3, 0, &frames);

    read_file("t.mp3");

    assert_common_fields();
}

static void test_id3v24(void)
{
    put_common_frames(4);
    put_id3v2(&file, 4, 0, &frames);

    read_file("t.mp3");

    assert_common_fields();
}

static void test_id3_genre_forms(void)
{
    const char *const forms[][2] = {{"17", "Rock"},
                                    {"(17)Surf", "Surf"},
                                    {"(8)", "Jazz"},
                                    {"2 Step", "2 Step"},
                                    {"Pop", "Pop"}};
    for (size_t i = 0; i < sizeof(forms) / sizeof(forms[0]); i++) {
        frames.len = 0;
        file.len = 0;
        put_string(&frames, 3, "TCON", forms[i][0]);
        put_id3v2(&file, 3, 0, &frames);

        read_file("t.mp3");

        TEST_ASSERT_EQUAL_STRING(forms[i][1], tags.genre);
    }
}

static void test_id3_picture_reference_prefers_the_front_cover(void)
{
    put_apic(&frames, 3, 0, "other", 5);
    put_apic(&frames, 3, 3, "front!", 6);
    put_id3v2(&file, 3, 0, &frames);

    read_file("t.mp3");

    TEST_ASSERT_EQUAL_UINT32(6, tags.picture.length);
    TEST_ASSERT_EQUAL_MEMORY("front!", file.data + tags.picture.offset, 6);
}

static void test_id3_unsynchronisation(void)
{
    // 2.3 unsynchronises the whole tag: a zero after each 0xFF.
    const uint8_t title[] = {0x00, 0xff, 0x00, 'a'};
    put_frame(&frames, 3, "TIT2", 0, title, sizeof(title), 3);
    put_string(&frames, 3, "TPE1", "after");
    put_id3v2(&file, 3, 0x80, &frames);

    read_file("t.mp3");

    TEST_ASSERT_EQUAL_STRING("\xc3\xbf"
                             "a",
                             tags.title);
    TEST_ASSERT_EQUAL_STRING("after", tags.artist);
}

static void test_id3v1(void)
{
    uint8_t tag[128] = "TAGTest Title";
    memcpy(tag + 33, "Test Artist", 11);
    memcpy(tag + 63, "Test Album", 10);
    memcpy(tag + 93, "1999", 4);
    tag[126] = 3;
    tag[127] = 8;
    put(&file, "\xff\xfb audio", 8);
    put(&file, tag, sizeof(tag));

    read_file("t.mp3");

    TEST_ASSERT_EQUAL_STRING("Test Title", tags.title);
    TEST_ASSERT_EQUAL_STRING("Test Artist", tags.artist);
    TEST_ASSERT_EQUAL_STRING("Test Album", tags.album);
    TEST_ASSERT_EQUAL_UINT16(3, tags.track);
    TEST_ASSERT_EQUAL_UINT16(1999, tags.year);
    TEST_ASSERT_EQUAL_STRING("Jazz", tags.genre);
}

static void test_ape_before_id3v1(void)
{
    const uint8_t id3v1[128] = "TAGOld Title";
    put(&file, "wvpk audio", 10);
    put_ape(&file, ape_items, APE_ITEMS);
    put(&file, id3v1, sizeof(id3v1));

    read_file("t.wv");

    assert_common_fields();
}

static void test_id3v2_wins_over_ape_and_id3v1_fills_gaps(void)
{
    const char *const ape[][2] = {{"Title", "from APE"}, {"Album", "from APE"}};
    uint8_t id3v1[128] = "TAGfrom ID3v1";
    memcpy(id3v1 + 33, "from ID3v1", 10);
    id3v1[127] = 0xff;
    put_string(&frames, 3, "TIT2", "from ID3v2");
    put_id3v2(&file, 3, 0, &frames);
    put_ape(&file, ape, 2);
    put(&file, id3v1, sizeof(id3v1));

    read_file("t.mp3");

    TEST_ASSERT_EQUAL_STRING("from ID3v2", tags.title);
    TEST_ASSERT_EQUAL_STRING("from APE", tags.album);
    TEST_ASSERT_EQUAL_STRING("from ID3v1", tags.artist);
}

static void put_flac(void)
{
    put(&file, "fLaC", 4);
    put_flac_block(&file, 0, false, 34);
    static const uint8_t streaminfo[34];
    put(&file, streaminfo, sizeof(streaminfo));
    put_comments(&block, comments, COMMENTS);
    put_flac_block(&file, 4, false, (uint32_t)block.len);
    put(&file, block.data, block.len);
    block.len = 0;
    put_flac_picture(&block, "picture", 7, 7);
    put_flac_block(&file, 6, true, (uint32_t)block.len);
    put(&file, block.data, block.len);
}

static void test_flac(void)
{
    put_flac();

    read_file("t.flac");

    assert_common_fields();
    TEST_ASSERT_EQUAL_UINT32(7, tags.picture.length);
    TEST_ASSERT_EQUAL_MEMORY("picture", file.data + tags.picture.offset, 7);
}

static void test_flac_comments_win_over_an_id3_tag_in_front(void)
{
    put_string(&frames, 3, "TIT2", "from ID3");
    put_string(&frames, 3, "TCOM", "composer");
    put_id3v2(&file, 3, 0, &frames);
    put_flac();

    read_file("t.flac");

    assert_common_fields();
}

static void put_ogg(const char *head, size_t head_len, const char *marker, size_t marker_len)
{
    put_ogg_packet(&file, 7, head, head_len, 255);
    put(&block, marker, marker_len);
    put_comments(&block, comments, COMMENTS);
    // Two lacing values a page, so the comments run over several pages.
    put_ogg_packet(&file, 7, block.data, block.len, 1);
}

static void test_ogg_vorbis_over_several_pages(void)
{
    put_ogg("\x01vorbis-identification", 22, "\x03vorbis", 7);

    read_file("t.ogg");

    assert_common_fields();
}

static void test_opus(void)
{
    put_ogg("OpusHead-and-more", 17, "OpusTags", 8);

    read_file("t.opus");

    assert_common_fields();
}

static void test_mp4_atoms(void)
{
    static blob_t ilst;
    static blob_t freeform;
    ilst.len = 0;
    put_item(&ilst, "\251nam", 1, "Test Title", 10);
    put_item(&ilst, "\251ART", 1, "Test Artist", 11);
    put_item(&ilst, "\251alb", 1, "Test Album", 10);
    put_item(&ilst, "aART", 1, "Band", 4);
    put_item(&ilst, "\251day", 1, "1999-05-04", 10);
    put_item(&ilst, "trkn", 0, "\0\0\0\3\0\x9\0\0", 8);
    put_item(&ilst, "disk", 0, "\0\0\0\1\0\2", 6);
    put_item(&ilst, "gnre", 0, "\0\x9", 2); // one more than the ID3v1 number
    const char *const gains[][2] = {{"replaygain_track_gain", "-6.50 dB"},
                                    {"replaygain_track_peak", "0.988"},
                                    {"replaygain_album_gain", "-7.00 dB"},
                                    {"replaygain_album_peak", "1.0"}};
    for (int i = 0; i < 4; i++) {
        freeform.len = 0;
        block.len = 0;
        put_be(&block, 0, 4);
        put(&block, gains[i][0], strlen(gains[i][0]));
        put_atom(&freeform, "name", block.data, block.len);
        block.len = 0;
        put_be(&block, 1, 4);
        put_be(&block, 0, 4);
        put(&block, gains[i][1], strlen(gains[i][1]));
        put_atom(&freeform, "data", block.data, block.len);
        put_atom(&ilst, "----", freeform.data, freeform.len);
    }
    put_item(&ilst, "covr", 13, "picture", 7);
    put_mp4(&file, &ilst);

    read_file("t.m4a");

    assert_common_fields();
    TEST_ASSERT_EQUAL_UINT32(7, tags.picture.length);
    TEST_ASSERT_EQUAL_MEMORY("picture", file.data + tags.picture.offset, 7);
}

static void test_wav_with_id3_in_front(void)
{
    static blob_t wav;
    static const int16_t samples[8000];
    make_wav(&wav, 1, 8000, 16, samples, sizeof(samples));
    put_string(&frames, 3, "TIT2", "Wave");
    put_id3v2(&file, 3, 0, &frames);
    put(&file, wav.data, wav.len);

    read_file("t.wav");

    TEST_ASSERT_EQUAL_STRING("Wave", tags.title);
}

static void test_duration_comes_from_the_decoder(void)
{
    static const int16_t samples[12000];
    make_wav(&file, 1, 8000, 16, samples, sizeof(samples));

    read_file("t.wav");

    TEST_ASSERT_EQUAL_UINT32(1500, tags.duration_ms);
    TEST_ASSERT_EQUAL_STRING("", tags.title);
}

static void test_missing_file_and_folder(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, aka_tags_read("./no-such-file", &tags));
    TEST_ASSERT_EQUAL_INT(ESP_FAIL, aka_tags_read(".", &tags));
}

static void test_empty_and_untagged_files(void)
{
    read_file("empty.mp3");
    TEST_ASSERT_EQUAL_STRING("", tags.title);
    put(&file, "no tags here", 12);
    read_file("plain.mp3");
    TEST_ASSERT_EQUAL_UINT16(0, tags.track);
}

int main(void)
{
    enter_folder("aka_tags_formats");
    UNITY_BEGIN();
    RUN_TEST(test_id3v23);
    RUN_TEST(test_id3v24);
    RUN_TEST(test_id3_genre_forms);
    RUN_TEST(test_id3_picture_reference_prefers_the_front_cover);
    RUN_TEST(test_id3_unsynchronisation);
    RUN_TEST(test_id3v1);
    RUN_TEST(test_ape_before_id3v1);
    RUN_TEST(test_id3v2_wins_over_ape_and_id3v1_fills_gaps);
    RUN_TEST(test_flac);
    RUN_TEST(test_flac_comments_win_over_an_id3_tag_in_front);
    RUN_TEST(test_ogg_vorbis_over_several_pages);
    RUN_TEST(test_opus);
    RUN_TEST(test_mp4_atoms);
    RUN_TEST(test_wav_with_id3_in_front);
    RUN_TEST(test_duration_comes_from_the_decoder);
    RUN_TEST(test_missing_file_and_folder);
    RUN_TEST(test_empty_and_untagged_files);
    return UNITY_END();
}

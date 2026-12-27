// Chapters (E-5): M4B chapter track, Nero list, MP3 CHAP frames, CUE sheet.
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "spk_chapters.h"
#include "unity.h"

static uint8_t data[8192];
static size_t used;
static spk_chapter_t found[16];

void setUp(void)
{
    used = 0;
    memset(found, 0, sizeof(found));
    (void)remove("a.cue");
    (void)remove("a.mp3.cue");
    (void)remove("a.mp3");
}

void tearDown(void)
{
}

static void bytes(const void *p, size_t n)
{
    memcpy(data + used, p, n);
    used += n;
}

static void u8(uint8_t v)
{
    bytes(&v, 1);
}

static void u16(uint16_t v)
{
    u8((uint8_t)(v >> 8));
    u8((uint8_t)v);
}

static void u32(uint32_t v)
{
    u16((uint16_t)(v >> 16));
    u16((uint16_t)v);
}

static void zeros(size_t n)
{
    while (n-- > 0) {
        u8(0);
    }
}

static void save(const char *name)
{
    FILE *file = fopen(name, "wb");
    TEST_ASSERT_NOT_NULL(file);
    TEST_ASSERT_EQUAL_UINT32(used, fwrite(data, 1, used, file));
    fclose(file);
}

// ---------------- MP4 ----------------

static size_t open_box(const char *type)
{
    const size_t at = used;
    u32(0);
    bytes(type, 4);
    return at;
}

static void close_box(size_t at)
{
    const size_t end = used;
    used = at;
    u32((uint32_t)(end - at));
    used = end;
}

static void tkhd(uint32_t id)
{
    const size_t box = open_box("tkhd");
    u32(0);
    zeros(8);
    u32(id);
    zeros(68);
    close_box(box);
}

// An audio track that names track 2 as its chapters, and a text track with
// `n` titles, one per chunk, starting at the times of `ms`.
static void m4b(const char *const *titles, const uint32_t *ms, size_t n)
{
    uint32_t offsets[8];
    const size_t ftyp = open_box("ftyp");
    bytes("M4B ", 4);
    close_box(ftyp);
    const size_t mdat = open_box("mdat");
    for (size_t i = 0; i < n; i++) {
        offsets[i] = (uint32_t)used;
        u16((uint16_t)strlen(titles[i]));
        bytes(titles[i], strlen(titles[i]));
    }
    close_box(mdat);
    const size_t moov = open_box("moov");
    const size_t audio = open_box("trak");
    tkhd(1);
    const size_t tref = open_box("tref");
    const size_t chap = open_box("chap");
    u32(2);
    close_box(chap);
    close_box(tref);
    close_box(audio);
    const size_t trak = open_box("trak");
    tkhd(2);
    const size_t mdia = open_box("mdia");
    const size_t mdhd = open_box("mdhd");
    u32(0);
    zeros(8);
    u32(1000); // timescale
    zeros(8);
    close_box(mdhd);
    const size_t minf = open_box("minf");
    const size_t stbl = open_box("stbl");
    const size_t stts = open_box("stts");
    u32(0);
    u32((uint32_t)n);
    for (size_t i = 0; i < n; i++) {
        u32(1);
        u32(i + 1 < n ? ms[i + 1] - ms[i] : 1000);
    }
    close_box(stts);
    const size_t stsz = open_box("stsz");
    u32(0);
    u32(0);
    u32((uint32_t)n);
    for (size_t i = 0; i < n; i++) {
        u32((uint32_t)(2 + strlen(titles[i])));
    }
    close_box(stsz);
    const size_t stsc = open_box("stsc");
    u32(0);
    u32(1);
    u32(1);
    u32(1);
    u32(1);
    close_box(stsc);
    const size_t stco = open_box("stco");
    u32(0);
    u32((uint32_t)n);
    for (size_t i = 0; i < n; i++) {
        u32(offsets[i]);
    }
    close_box(stco);
    close_box(stbl);
    close_box(minf);
    close_box(mdia);
    close_box(trak);
    close_box(moov);
}

static void test_the_chapter_track_of_an_m4b(void)
{
    static const char *const titles[] = {"Opening", "Gr\xc3\xbc\xc3\x9f", "The end"};
    static const uint32_t ms[] = {0, 61000, 3600000};
    m4b(titles, ms, 3);
    save("a.m4b");
    TEST_ASSERT_EQUAL_UINT32(3, spk_chapters_read("a.m4b", found, 16));
    for (int i = 0; i < 3; i++) {
        TEST_ASSERT_EQUAL_UINT32(ms[i], found[i].start_ms);
        TEST_ASSERT_EQUAL_STRING(titles[i], found[i].title);
    }
    TEST_ASSERT_EQUAL_UINT32(2, spk_chapters_read("a.m4b", found, 2));
}

static void test_a_nero_chapter_list(void)
{
    const size_t moov = open_box("moov");
    const size_t udta = open_box("udta");
    const size_t chpl = open_box("chpl");
    u8(1);
    zeros(3);
    zeros(4);
    u8(2);
    u32(0);
    u32(0);
    u8(3);
    bytes("One", 3);
    u32(0);
    u32(900000000); // 90 s in 100 ns
    u8(3);
    bytes("Two", 3);
    close_box(chpl);
    close_box(udta);
    close_box(moov);
    save("n.m4b");
    TEST_ASSERT_EQUAL_UINT32(2, spk_chapters_read("n.m4b", found, 16));
    TEST_ASSERT_EQUAL_UINT32(90000, found[1].start_ms);
    TEST_ASSERT_EQUAL_STRING("Two", found[1].title);
}

static void test_a_damaged_mp4_has_no_chapters(void)
{
    static const char *const titles[] = {"Opening"};
    static const uint32_t ms[] = {0};
    m4b(titles, ms, 1);
    used -= 40; // cut off inside moov
    save("cut.m4b");
    TEST_ASSERT_EQUAL_UINT32(0, spk_chapters_read("cut.m4b", found, 16));
}

// ---------------- ID3 ----------------

static void syncsafe(uint32_t v)
{
    u8((uint8_t)(v >> 21 & 0x7f));
    u8((uint8_t)(v >> 14 & 0x7f));
    u8((uint8_t)(v >> 7 & 0x7f));
    u8((uint8_t)(v & 0x7f));
}

// A CHAP frame with a TIT2 inside. `title` in the given ID3 text encoding.
static void chap(int version, const char *id, uint32_t ms, uint8_t encoding, const void *title,
                 size_t length)
{
    const size_t sub = 10 + 1 + length;
    const size_t size = strlen(id) + 1 + 16 + sub;
    bytes("CHAP", 4);
    version == 4 ? syncsafe((uint32_t)size) : u32((uint32_t)size);
    u16(0);
    bytes(id, strlen(id) + 1);
    u32(ms);
    u32(ms + 1000);
    u32(UINT32_MAX);
    u32(UINT32_MAX);
    bytes("TIT2", 4);
    version == 4 ? syncsafe((uint32_t)(1 + length)) : u32((uint32_t)(1 + length));
    u16(0);
    u8(encoding);
    bytes(title, length);
}

static void tag(int version, uint8_t flags)
{
    bytes("ID3", 3);
    u8((uint8_t)version);
    u8(0);
    u8(flags);
    zeros(4);
}

static void end_tag(void)
{
    const size_t end = used;
    used = 6;
    syncsafe((uint32_t)(end - 10));
    used = end;
}

static void mp3_chapters(int version)
{
    tag(version, 0);
    bytes("TIT2", 4);
    version == 4 ? syncsafe(3) : u32(3);
    u16(0);
    u8(0);
    bytes("ab", 2);
    // Out of order, as some tools write them.
    chap(version, "c2", 120000, 0, "Caf\xe9", 4);
    static const uint8_t wide[] = {0xff, 0xfe, 'H', 0, 'i', 0};
    chap(version, "c1", 0, 1, wide, sizeof(wide));
    end_tag();
    save("a.mp3");
    TEST_ASSERT_EQUAL_UINT32(2, spk_chapters_read("a.mp3", found, 16));
    TEST_ASSERT_EQUAL_UINT32(0, found[0].start_ms);
    TEST_ASSERT_EQUAL_STRING("Hi", found[0].title);
    TEST_ASSERT_EQUAL_UINT32(120000, found[1].start_ms);
    TEST_ASSERT_EQUAL_STRING("Caf\xc3\xa9", found[1].title);
}

static void test_chap_frames_of_id3v2_3(void)
{
    mp3_chapters(3);
}

static void test_chap_frames_of_id3v2_4(void)
{
    mp3_chapters(4);
}

// 2.3 with the whole tag unsynchronised: a start time that holds 0xff.
static void test_chap_frames_in_an_unsynchronised_tag(void)
{
    tag(3, 0x80);
    const size_t from = used;
    chap(3, "c1", 0x00ff00, 3, "x", 1);
    // Put a zero behind every 0xff, as unsynchronisation does.
    for (size_t i = from; i < used; i++) {
        if (data[i] == 0xff) {
            memmove(data + i + 2, data + i + 1, used - i - 1);
            data[i + 1] = 0;
            used++;
        }
    }
    end_tag();
    save("u.mp3");
    TEST_ASSERT_EQUAL_UINT32(1, spk_chapters_read("u.mp3", found, 16));
    TEST_ASSERT_EQUAL_UINT32(0x00ff00, found[0].start_ms);
    TEST_ASSERT_EQUAL_STRING("x", found[0].title);
}

// Sizes over 2 GB: a signed 32-bit offset would go backwards, for ever on one.
static void test_a_frame_of_an_impossible_size_ends_the_tag(void)
{
    static const uint32_t sizes[] = {0x80000000u, 0xfffffff6u, UINT32_MAX};
    for (int i = 0; i < 3; i++) {
        used = 0;
        tag(3, 0);
        bytes("XXXX", 4);
        u32(sizes[i]);
        u16(0);
        chap(3, "c1", 0, 0, "x", 1);
        end_tag();
        save("big.mp3");
        TEST_ASSERT_EQUAL_UINT32(0, spk_chapters_read("big.mp3", found, 16));
    }
}

static void test_a_file_without_chapters(void)
{
    u32(0x12345678);
    save("plain.mp3");
    TEST_ASSERT_EQUAL_UINT32(0, spk_chapters_read("plain.mp3", found, 16));
    TEST_ASSERT_EQUAL_UINT32(0, spk_chapters_read("missing.m4b", found, 16));
    tag(4, 0);
    end_tag();
    save("empty.mp3");
    TEST_ASSERT_EQUAL_UINT32(0, spk_chapters_read("empty.mp3", found, 16));
}

// ---------------- CUE ----------------

static void text(const char *name, const char *content)
{
    used = 0;
    bytes(content, strlen(content));
    save(name);
}

static void test_a_cue_sheet_beside_the_file(void)
{
    text("a.cue", "\xef\xbb\xbfREM x\r\nTITLE \"Book\"\r\nFILE \"other name.wav\" WAVE\r\n"
                  "  TRACK 01 AUDIO\r\n    TITLE \"First part\"\r\n    INDEX 01 00:00:00\r\n"
                  "  TRACK 02 AUDIO\r\n    TITLE \"Second\"\r\n    INDEX 00 01:00:00\r\n"
                  "    INDEX 01 01:02:37\r\n");
    TEST_ASSERT_EQUAL_UINT32(2, spk_chapters_read("a.flac", found, 16));
    TEST_ASSERT_EQUAL_UINT32(0, found[0].start_ms);
    TEST_ASSERT_EQUAL_STRING("First part", found[0].title);
    TEST_ASSERT_EQUAL_UINT32(62493, found[1].start_ms);
    TEST_ASSERT_EQUAL_STRING("Second", found[1].title);
}

static void test_a_sheet_of_several_files_gives_those_of_this_one(void)
{
    text("a.mp3.cue", "FILE \"b.mp3\" MP3\nTRACK 01 AUDIO\nINDEX 01 00:00:00\n"
                      "FILE \"A.mp3\" MP3\nTRACK 02 AUDIO\nINDEX 01 00:05:00\n");
    TEST_ASSERT_EQUAL_UINT32(1, spk_chapters_read("a.mp3", found, 16));
    TEST_ASSERT_EQUAL_UINT32(5000, found[0].start_ms);
}

// ---------------- moving between chapters ----------------

static void test_the_chapter_at_a_position_and_the_steps(void)
{
    static const spk_chapter_t list[] = {{.start_ms = 1000}, {.start_ms = 60000},
                                         {.start_ms = 120000}};
    TEST_ASSERT_EQUAL_INT(-1, spk_chapter_at(list, 3, 0));
    TEST_ASSERT_EQUAL_INT(1, spk_chapter_at(list, 3, 60000));
    TEST_ASSERT_EQUAL_INT(0, spk_chapter_step(list, 3, 0, 1));
    TEST_ASSERT_EQUAL_INT(2, spk_chapter_step(list, 3, 70000, 1));
    TEST_ASSERT_EQUAL_INT(-1, spk_chapter_step(list, 3, 130000, 1));
    TEST_ASSERT_EQUAL_INT(1, spk_chapter_step(list, 3, 70000, -1)); // restart it
    TEST_ASSERT_EQUAL_INT(0, spk_chapter_step(list, 3, 62000, -1)); // just begun
    TEST_ASSERT_EQUAL_INT(0, spk_chapter_step(list, 3, 2000, -1));
    TEST_ASSERT_EQUAL_INT(-1, spk_chapter_step(list, 3, 500, -1));
    TEST_ASSERT_EQUAL_INT(-1, spk_chapter_step(NULL, 0, 5000, 1));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_chapter_track_of_an_m4b);
    RUN_TEST(test_a_nero_chapter_list);
    RUN_TEST(test_a_damaged_mp4_has_no_chapters);
    RUN_TEST(test_chap_frames_of_id3v2_3);
    RUN_TEST(test_chap_frames_of_id3v2_4);
    RUN_TEST(test_chap_frames_in_an_unsynchronised_tag);
    RUN_TEST(test_a_frame_of_an_impossible_size_ends_the_tag);
    RUN_TEST(test_a_file_without_chapters);
    RUN_TEST(test_a_cue_sheet_beside_the_file);
    RUN_TEST(test_a_sheet_of_several_files_gives_those_of_this_one);
    RUN_TEST(test_the_chapter_at_a_position_and_the_steps);
    return UNITY_END();
}

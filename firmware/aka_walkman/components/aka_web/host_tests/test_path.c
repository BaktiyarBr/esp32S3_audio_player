// Card paths from clients: decoding, ".." and the names FAT has not.
#include <string.h>

#include "aka_web_path.h"
#include "unity.h"

static char made[AKA_WEB_PATH_MAX];

void setUp(void) {}
void tearDown(void) {}

static aka_web_path_t make(const char *rel)
{
    return aka_web_path_make(rel, made, sizeof(made));
}

static void expect(const char *rel, const char *full)
{
    TEST_ASSERT_EQUAL_INT_MESSAGE(AKA_WEB_PATH_OK, make(rel), rel);
    TEST_ASSERT_EQUAL_STRING(full, made);
}

static void refused(const char *rel)
{
    TEST_ASSERT_EQUAL_INT_MESSAGE(AKA_WEB_PATH_BAD, make(rel), rel);
    TEST_ASSERT_EQUAL_STRING("", made);
}

static void test_makes_card_paths(void)
{
    expect("", "/sdcard");
    expect("/", "/sdcard");
    expect("a.flac", "/sdcard/a.flac");
    expect("//Music///a b.flac/", "/sdcard/Music/a b.flac");
    expect("Músiques/Ωmega (1).mp3", "/sdcard/Músiques/Ωmega (1).mp3");
    expect(".hidden", "/sdcard/.hidden");
    expect("..a", "/sdcard/..a");
}

static void test_refuses_climbing_out(void)
{
    refused("..");
    refused("../evil.bin");
    refused("/a/../b");
    refused("a/..");
    refused(".");
    refused("a/./b");
    refused("...");
    refused(".. ");
    refused("a\\..\\b");
    refused("0:/x");
}

static void test_refuses_names_fat_would_change(void)
{
    refused("a.");
    refused("a ");
    refused("a*b");
    refused("a?b");
    refused("a\"b");
    refused("a<b");
    refused("a|b");
    refused("a\nb");
    refused("bad\xff");
    refused("over\xc0\xaf"); // an overlong '/'
}

static void test_limits_lengths(void)
{
    char name[300];
    memset(name, 'a', sizeof(name));
    name[AKA_WEB_NAME_MAX] = '\0';
    TEST_ASSERT_EQUAL_INT(AKA_WEB_PATH_OK, make(name));
    name[AKA_WEB_NAME_MAX] = 'a';
    name[AKA_WEB_NAME_MAX + 1] = '\0';
    refused(name);
    char deep[700] = "";
    for (int i = 0; i < 3; i++) {
        strcat(deep, "/");
        strncat(deep, name, 200);
    }
    refused(deep);
}

static void test_keeps_the_players_folder_closed(void)
{
    TEST_ASSERT_EQUAL_INT(AKA_WEB_PATH_FORBIDDEN, make(".aka"));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_PATH_FORBIDDEN, make("/.AKA/library.idx"));
    TEST_ASSERT_EQUAL_INT(AKA_WEB_PATH_FORBIDDEN, make("AKA~1/library.idx"));
    expect("Music/.aka", "/sdcard/Music/.aka");
    expect(".akana", "/sdcard/.akana");
}

static void test_decodes_an_address(void)
{
    char out[32];
    const char *in = "/a%20b/%2e%2E/x?y";
    TEST_ASSERT_TRUE(aka_web_url_decode(in, strcspn(in, "?"), out, sizeof(out)));
    TEST_ASSERT_EQUAL_STRING("/a b/../x", out);
    refused(out);
    TEST_ASSERT_FALSE(aka_web_url_decode("%00", 3, out, sizeof(out)));
    TEST_ASSERT_FALSE(aka_web_url_decode("%2", 2, out, sizeof(out)));
    TEST_ASSERT_FALSE(aka_web_url_decode("%zz", 3, out, sizeof(out)));
    TEST_ASSERT_FALSE(aka_web_url_decode("abcdef", 6, out, 6));
}

static void test_encodes_a_link(void)
{
    char out[64];
    TEST_ASSERT_TRUE(aka_web_url_encode("/a b/#?&%é", out, sizeof(out)));
    TEST_ASSERT_EQUAL_STRING("/a%20b/%23%3F%26%25%C3%A9", out);
    TEST_ASSERT_FALSE(aka_web_url_encode("a b", out, 4));
}

static void test_knows_what_lies_inside(void)
{
    TEST_ASSERT_TRUE(aka_web_path_within("/sdcard/Music/a.flac", "/sdcard/music"));
    TEST_ASSERT_TRUE(aka_web_path_within("/sdcard/a", "/sdcard/a"));
    TEST_ASSERT_FALSE(aka_web_path_within("/sdcard/ab", "/sdcard/a"));
    TEST_ASSERT_FALSE(aka_web_path_within("/sdcard", "/sdcard/a"));
    TEST_ASSERT_TRUE(aka_web_path_is_root("/sdcard"));
    TEST_ASSERT_EQUAL_STRING("/", aka_web_path_rel("/sdcard"));
    TEST_ASSERT_EQUAL_STRING("/a/b", aka_web_path_rel("/sdcard/a/b"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_makes_card_paths);
    RUN_TEST(test_refuses_climbing_out);
    RUN_TEST(test_refuses_names_fat_would_change);
    RUN_TEST(test_limits_lengths);
    RUN_TEST(test_keeps_the_players_folder_closed);
    RUN_TEST(test_decodes_an_address);
    RUN_TEST(test_encodes_a_link);
    RUN_TEST(test_knows_what_lies_inside);
    return UNITY_END();
}

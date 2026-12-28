// Folding, sort keys, path order and the arguments of `lib`.
#include <string.h>

#include "aka_lib_priv.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void assert_folds(const char *expected, const char *text)
{
    char folded[256];
    const size_t length = aka_lib_fold(folded, text);
    TEST_ASSERT_EQUAL_STRING(expected, folded);
    TEST_ASSERT_EQUAL_size_t(strlen(expected), length);
}

static void test_fold_lowers_ascii_and_latin_accents(void)
{
    assert_folds("abc xyz 09", "ABC xyz 09");
    assert_folds("ea", "\xc3\xa9"
                       "a");                           // éa
    assert_folds("bjork", "Bj\xc3\xb6rk");             // ö
    assert_folds("motorhead", "Mot\xc3\xb6rhead");
    assert_folds("strasse", "Stra\xc3\x9f"
                            "e");       // sharp s
    assert_folds("aeoeolth", "\xc3\x86\xc5\x92\xc3\x98\xc5\x81\xc3\x9e");
    assert_folds("dvorak", "Dvo\xc5\x99\xc3\xa1k");    // Latin Extended-A
    assert_folds("viet", "Vi\xe1\xbb\x87t");           // Latin Extended Additional
}

static void test_fold_drops_combining_accents(void)
{
    assert_folds("beyonce", "Beyonce\xcc\x81"); // e and U+0301, as macOS writes names
}

static void test_fold_keeps_other_text(void)
{
    assert_folds("\xd0\x9a\xd0\xb8\xd0\xbd\xd0\xbe \xc3\x97 \xe6\x9d\xb1",
                 "\xd0\x9a\xd0\xb8\xd0\xbd\xd0\xbe \xc3\x97 \xe6\x9d\xb1");
    assert_folds("\xf0\x9f\x8e\xb5", "\xf0\x9f\x8e\xb5");
    assert_folds("\xc3", "\xc3"); // cut short
    assert_folds("", "");
}

static void test_skip_the_only_as_a_leading_word(void)
{
    TEST_ASSERT_EQUAL_STRING("beatles", aka_lib_skip_the("the beatles"));
    TEST_ASSERT_EQUAL_STRING("theatre of tragedy", aka_lib_skip_the("theatre of tragedy"));
    TEST_ASSERT_EQUAL_STRING("the ", aka_lib_skip_the("the "));
    TEST_ASSERT_EQUAL_STRING("the", aka_lib_skip_the("the"));
}

static void test_path_order_keeps_a_folder_with_what_is_below_it(void)
{
    TEST_ASSERT_TRUE(aka_lib_path_compare("", "a") < 0);
    TEST_ASSERT_TRUE(aka_lib_path_compare("a", "a/b") < 0);
    TEST_ASSERT_TRUE(aka_lib_path_compare("a/b", "a b") < 0);
    TEST_ASSERT_TRUE(aka_lib_path_compare("Music", "music") == 0);
    TEST_ASSERT_TRUE(aka_lib_path_compare("abc", "ABD") < 0);
}

static void test_copy_text_cuts_between_characters(void)
{
    char out[4];
    aka_lib_copy_text(out, sizeof(out), "ab\xc3\xa9");
    TEST_ASSERT_EQUAL_STRING("ab", out);
}

static bool parse(aka_lib_command_t *command, const char *line)
{
    static char text[256];
    static char *argv[16];
    int argc = 0;
    strcpy(text, line);
    for (char *word = strtok(text, " "); word != NULL; word = strtok(NULL, " ")) {
        argv[argc++] = word;
    }
    return aka_lib_parse_command(argc, argv, command);
}

static void test_commands(void)
{
    static aka_lib_command_t command;
    TEST_ASSERT_TRUE(parse(&command, "lib scan"));
    TEST_ASSERT_EQUAL_INT(AKA_LIB_CMD_SCAN, command.kind);
    TEST_ASSERT_TRUE(parse(&command, "lib stats"));
    TEST_ASSERT_EQUAL_INT(AKA_LIB_CMD_STATS, command.kind);
    TEST_ASSERT_TRUE(parse(&command, "lib clear"));
    TEST_ASSERT_EQUAL_INT(AKA_LIB_CMD_CLEAR, command.kind);

    TEST_ASSERT_TRUE(parse(&command, "lib artists offset=50"));
    TEST_ASSERT_EQUAL_INT(AKA_LIBRARY_ARTISTS, command.query.kind);
    TEST_ASSERT_EQUAL_UINT32(50, command.query.offset);
    TEST_ASSERT_NULL(command.query.text);

    TEST_ASSERT_TRUE(parse(&command, "lib albums"));
    TEST_ASSERT_NULL(command.query.text);
    TEST_ASSERT_TRUE(parse(&command, "lib albums The Beatles offset=2"));
    TEST_ASSERT_EQUAL_STRING("The Beatles", command.query.text);
    TEST_ASSERT_EQUAL_UINT32(2, command.query.offset);

    TEST_ASSERT_TRUE(parse(&command, "lib tracks 7"));
    TEST_ASSERT_EQUAL_UINT32(7, command.query.album_id);
    TEST_ASSERT_TRUE(parse(&command, "lib search artist 3"));
    TEST_ASSERT_EQUAL_STRING("artist 3", command.query.text);
    TEST_ASSERT_TRUE(parse(&command, "lib folder /sdcard/lib"));
    TEST_ASSERT_EQUAL_STRING("/sdcard/lib", command.query.text);
}

static void test_bad_commands(void)
{
    static aka_lib_command_t command;
    static const char *const lines[] = {
        "lib",
        "lib what",
        "lib tracks",
        "lib tracks x",
        "lib tracks -1",
        "lib search",
        "lib folder",
        "lib artists 5",
        "lib scan now",
        "lib genres offset=x",
        "lib search offset=3",
        "lib tracks 99999999999",
    };
    for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); i++) {
        TEST_ASSERT_FALSE_MESSAGE(parse(&command, lines[i]), lines[i]);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_fold_lowers_ascii_and_latin_accents);
    RUN_TEST(test_fold_drops_combining_accents);
    RUN_TEST(test_fold_keeps_other_text);
    RUN_TEST(test_skip_the_only_as_a_leading_word);
    RUN_TEST(test_path_order_keeps_a_folder_with_what_is_below_it);
    RUN_TEST(test_copy_text_cuts_between_characters);
    RUN_TEST(test_commands);
    RUN_TEST(test_bad_commands);
    return UNITY_END();
}

// The string table (FR-6, E-6).
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "aka_str.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void test_a_key_gives_its_text(void)
{
    TEST_ASSERT_EQUAL_STRING("SETTINGS", aka_str("settings.title"));
}

static void test_a_missing_key_gives_its_own_name(void)
{
    TEST_ASSERT_EQUAL_STRING("settings.nothing", aka_str("settings.nothing"));
    TEST_ASSERT_EQUAL_STRING("Bluetooth", aka_str("Bluetooth"));
    TEST_ASSERT_EQUAL_STRING("", aka_str(NULL));
}

// Another language is a file: no code changes.
static void test_a_language_file_replaces_the_texts_it_has(void)
{
    char path[256];
    const char *dir = getenv("TMPDIR");
    snprintf(path, sizeof(path), "%s/aka-lang-XXXXXX", dir != NULL ? dir : "/tmp");
    const int fd = mkstemp(path);
    TEST_ASSERT_TRUE(fd >= 0);
    FILE *file = fdopen(fd, "w");
    TEST_ASSERT_NOT_NULL(file);
    fputs("# German\nsettings.title=EINSTELLUNG\r\nbroken line\n=nothing\n", file);
    fclose(file);

    TEST_ASSERT_EQUAL(1, aka_str_load(path));
    TEST_ASSERT_EQUAL_STRING("EINSTELLUNG", aka_str("settings.title"));
    TEST_ASSERT_EQUAL_STRING("Volume", aka_str("settings.volume")); // still English
    TEST_ASSERT_EQUAL(-1, aka_str_load("/nowhere/lang_xx.txt"));
    unlink(path);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_key_gives_its_text);
    RUN_TEST(test_a_missing_key_gives_its_own_name);
    RUN_TEST(test_a_language_file_replaces_the_texts_it_has);
    return UNITY_END();
}

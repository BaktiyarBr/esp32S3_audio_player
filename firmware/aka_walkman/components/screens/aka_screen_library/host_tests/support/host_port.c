#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "browse_port.h"
#include "host_port.h"
#include "unity.h"

#define ROOT_BYTES 200
#define PATH_BYTES 700
#define CONTENT_BYTES 4096

static char root[ROOT_BYTES];
static bool card = true;

const char *aka_browse_port_root(void)
{
    return root;
}

bool aka_browse_port_card(void)
{
    return card;
}

void *aka_browse_port_alloc(size_t bytes)
{
    return malloc(bytes);
}

void aka_browse_port_free(void *pointer)
{
    free(pointer);
}

void aka_browse_port_lock(void)
{
}

void aka_browse_port_unlock(void)
{
}

void test_card_new(void)
{
    const char *base = getenv("TMPDIR");
    snprintf(root, sizeof(root), "%s/card-XXXXXX", base != NULL ? base : "/tmp");
    TEST_ASSERT_NOT_NULL(mkdtemp(root));
    card = true;
}

void test_card_remove(void)
{
    char command[ROOT_BYTES + 16];
    snprintf(command, sizeof(command), "rm -rf '%s'", root);
    TEST_ASSERT_EQUAL_INT(0, system(command));
}

void test_card_present(bool present)
{
    card = present;
}

const char *test_path(const char *name)
{
    static char paths[4][PATH_BYTES];
    static int next;
    char *path = paths[next++ % 4];
    snprintf(path, PATH_BYTES, "%s/%s", root, name);
    return path;
}

void test_file(const char *name, const char *content)
{
    char path[PATH_BYTES];
    snprintf(path, sizeof(path), "%s/%s", root, name);
    for (char *slash = strchr(path + strlen(root) + 1, '/'); slash != NULL;
         slash = strchr(slash + 1, '/')) {
        *slash = '\0';
        (void)mkdir(path, 0755); // fails if it is there
        *slash = '/';
    }
    FILE *file = fopen(path, "w");
    TEST_ASSERT_NOT_NULL(file);
    fputs(content, file);
    fclose(file);
}

const char *test_content(const char *name)
{
    static char content[CONTENT_BYTES];
    content[0] = '\0';
    FILE *file = fopen(test_path(name), "r");
    if (file != NULL) {
        const size_t size = fread(content, 1, sizeof(content) - 1, file);
        content[size] = '\0';
        fclose(file);
    }
    return content;
}

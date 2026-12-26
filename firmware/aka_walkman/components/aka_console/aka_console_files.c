// ls and cat. POSIX file calls only, so the host tests run it unchanged.
#include <dirent.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "aka_console_config.h"
#include "aka_console_priv.h"

#define ENTRY_PATH_BYTES 512

// Writes the text in pieces that end at a line end, so that log output can only
// land between lines. A longer line goes out in one piece of its own.
static void write_lines(const char *data, size_t size)
{
    fflush(stdout);
    while (size > 0) {
        size_t length = size;
        if (length > AKA_CONSOLE_CAT_PIECE_BYTES) {
            length = AKA_CONSOLE_CAT_PIECE_BYTES;
            while (length > 0 && data[length - 1] != '\n') {
                length--;
            }
        }
        if (length == 0) {
            const char *end = memchr(data, '\n', size);
            length = end == NULL ? size : (size_t)(end - data) + 1;
        }
        aka_console_write(data, length);
        data += length;
        size -= length;
    }
}

static esp_err_t print_file(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return aka_console_fail(errno == ENOENT ? "not found" : "cannot open");
    }
    // One byte more than the limit, for a newline the file may not have.
    char *content = malloc(AKA_CONSOLE_CAT_MAX_BYTES + 1);
    if (content == NULL) {
        fclose(file);
        return aka_console_fail("no memory");
    }
    size_t size = fread(content, 1, AKA_CONSOLE_CAT_MAX_BYTES, file);
    bool failed = ferror(file) != 0;
    fclose(file);
    if (size > 0 && content[size - 1] != '\n') {
        content[size++] = '\n';
    }
    write_lines(content, size);
    free(content);
    return failed ? aka_console_fail("read failed") : ESP_OK;
}

static bool is_folder(const char *path)
{
    DIR *dir = opendir(path);
    if (dir == NULL) {
        return false;
    }
    closedir(dir);
    return true;
}

static esp_err_t cmd_cat(int argc, char **argv)
{
    if (argc != 2) {
        return aka_console_fail("usage: cat <path>");
    }
    // A mount point has no stat() on the board, so ask opendir() for folders.
    if (is_folder(argv[1])) {
        return aka_console_fail("not a file");
    }
    return print_file(argv[1]);
}

// The size of `path`, or -1 if it cannot be read.
static long size_of(const char *path)
{
    struct stat info;
    return stat(path, &info) == 0 ? (long)info.st_size : -1;
}

static void print_entry(const char *folder, const char *name)
{
    char path[ENTRY_PATH_BYTES];
    int length = snprintf(path, sizeof(path), "%s/%s", folder, name);
    long size = length < (int)sizeof(path) ? size_of(path) : -1;
    // Folders, and entries whose size cannot be read, show as 0.
    printf("ls: %ld %s\n", size < 0 || is_folder(path) ? 0L : size, name);
}

// Returns 0, or the errno of a folder that could not be read to the end.
static int list_entries(DIR *dir, const char *folder)
{
    for (;;) {
        errno = 0; // readdir() sets it only on failure
        const struct dirent *entry = readdir(dir);
        if (entry == NULL) {
            return errno;
        }
        if (strcmp(entry->d_name, ".") != 0 && strcmp(entry->d_name, "..") != 0) {
            print_entry(folder, entry->d_name);
        }
    }
}

static esp_err_t cmd_ls(int argc, char **argv)
{
    if (argc != 2) {
        return aka_console_fail("usage: ls <path>");
    }
    DIR *dir = opendir(argv[1]);
    if (dir == NULL) {
        struct stat info;
        if (stat(argv[1], &info) != 0) {
            return aka_console_fail("not found");
        }
        // The mount point of a card that is not mounted still stats as a folder.
        if (S_ISDIR(info.st_mode)) {
            return aka_console_fail("cannot open");
        }
        const char *slash = strrchr(argv[1], '/');
        printf("ls: %ld %s\n", (long)info.st_size, slash == NULL ? argv[1] : slash + 1);
        return ESP_OK;
    }
    int error = list_entries(dir, argv[1]);
    closedir(dir);
    return error == 0 ? ESP_OK : aka_console_fail("read failed");
}

AKA_CONSOLE_CMD(cat, "cat <path>: print the start of a text file", cmd_cat);
AKA_CONSOLE_CMD(ls, "ls <path>: list a folder", cmd_ls);

// The crash files on the card. POSIX file calls only, so the host tests run it
// unchanged.
#include <dirent.h>
#include <errno.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "aka_diag_priv.h"

#define PATH_BYTES 128
#define PREFIX "crash-"
#define SUFFIX ".txt"
#define REASON_KEY "reason: "
#define TEXT_BYTES 768
// More than are ever there: what is over the limit goes on the next save.
#define LISTED_MAX 32

const char *aka_diag_cause_name(uint32_t cause)
{
    switch (cause) {
    case 0: return "IllegalInstruction";
    case 2: return "InstructionFetchError";
    case 3: return "LoadStoreError";
    case 6: return "IntegerDivideByZero";
    case 9: return "LoadStoreAlignment";
    case 20: return "InstrFetchProhibited";
    case 28: return "LoadProhibited";
    case 29: return "StoreProhibited";
    default: return "Unknown exception";
    }
}

// Appends to `out`; a text that no longer fits is cut.
__attribute__((format(printf, 4, 5))) static void add(char *out, size_t size, size_t *used,
                                                      const char *format, ...)
{
    if (*used >= size) {
        return;
    }
    va_list args;
    va_start(args, format);
    const int wrote = vsnprintf(out + *used, size - *used, format, args);
    va_end(args);
    *used += wrote > 0 ? (size_t)wrote : 0;
}

size_t aka_diag_crash_format(const aka_diag_crash_t *crash, uint32_t number, char *out,
                             size_t size)
{
    size_t used = 0;
    if (size == 0) {
        return 0;
    }
    out[0] = '\0';
    add(out, size, &used, "crash: %" PRIu32 "\n", number);
    add(out, size, &used, REASON_KEY "%s\n", crash->reason);
    add(out, size, &used, "task: %s\n", crash->task);
    add(out, size, &used, "pc: 0x%08" PRIx32 "\n", crash->pc);
    if (crash->has_vaddr) {
        add(out, size, &used, "vaddr: 0x%08" PRIx32 "\n", crash->vaddr);
    }
    add(out, size, &used, "backtrace:");
    for (uint32_t i = 0; i < crash->depth && i < AKA_DIAG_BT_MAX; i++) {
        add(out, size, &used, " 0x%08" PRIx32, crash->backtrace[i]);
    }
    add(out, size, &used, "%s\n", crash->corrupted ? " (corrupted)" : "");
    if (crash->uptime_s == AKA_DIAG_UPTIME_UNKNOWN) {
        add(out, size, &used, "uptime_s: unknown\n");
    } else {
        add(out, size, &used, "uptime_s: %" PRIu32 "\n", crash->uptime_s);
    }
    add(out, size, &used, "fw: %s\n", crash->fw);
    add(out, size, &used, "elf: %s\n", crash->elf);
    return used < size ? used : size - 1;
}

void aka_diag_crash_path(const char *dir, uint32_t number, char *out, size_t size)
{
    snprintf(out, size, "%s/" PREFIX "%" PRIu32 SUFFIX, dir, number);
}

// The number in "crash-<n>.txt", or 0 for any other name. FAT may give the name
// in another case.
static uint32_t number_of(const char *name)
{
    if (strncasecmp(name, PREFIX, strlen(PREFIX)) != 0) {
        return 0;
    }
    const char *digits = name + strlen(PREFIX);
    if (*digits < '1' || *digits > '9') {
        return 0;
    }
    char *end = NULL;
    errno = 0;
    const unsigned long number = strtoul(digits, &end, 10);
    if (errno != 0 || number > UINT32_MAX - 1 || strcasecmp(end, SUFFIX) != 0) {
        return 0;
    }
    return (uint32_t)number;
}

// Keeps the `max` highest numbers in `out`, ascending.
static size_t keep_highest(uint32_t *out, size_t count, size_t max, uint32_t number)
{
    if (count == max) {
        if (max == 0 || number < out[0]) {
            return count;
        }
        memmove(out, out + 1, (max - 1) * sizeof(*out));
        count--;
    }
    size_t at = count;
    while (at > 0 && out[at - 1] > number) {
        out[at] = out[at - 1];
        at--;
    }
    out[at] = number;
    return count + 1;
}

size_t aka_diag_crash_numbers(const char *dir, uint32_t *out, size_t max)
{
    DIR *folder = opendir(dir);
    if (folder == NULL) {
        return 0;
    }
    size_t count = 0;
    const struct dirent *entry = NULL;
    while ((entry = readdir(folder)) != NULL) {
        const uint32_t number = number_of(entry->d_name);
        if (number != 0) {
            count = keep_highest(out, count, max, number);
        }
    }
    closedir(folder);
    return count;
}

static void remove_file(const char *dir, uint32_t number)
{
    char path[PATH_BYTES];
    aka_diag_crash_path(dir, number, path, sizeof(path));
    (void)remove(path); // one that stays is tried again after the next crash
}

static void prune(const char *dir)
{
    uint32_t numbers[LISTED_MAX];
    const size_t count = aka_diag_crash_numbers(dir, numbers, LISTED_MAX);
    for (size_t i = 0; i + AKA_DIAG_CRASH_KEEP < count; i++) {
        remove_file(dir, numbers[i]);
    }
}

static bool write_file(const char *path, const char *text, size_t length)
{
    FILE *file = fopen(path, "wb");
    if (file == NULL) {
        return false;
    }
    bool ok = fwrite(text, 1, length, file) == length;
    ok = fflush(file) == 0 && ok;
    ok = fsync(fileno(file)) == 0 && ok;
    ok = fclose(file) == 0 && ok;
    if (!ok) {
        (void)remove(path);
    }
    return ok;
}

uint32_t aka_diag_crash_save(const char *dir, const aka_diag_crash_t *crash)
{
    if (mkdir(dir, 0775) != 0 && errno != EEXIST) {
        return 0;
    }
    uint32_t newest = 0;
    const uint32_t number = aka_diag_crash_numbers(dir, &newest, 1) == 1 ? newest + 1 : 1;
    char *text = malloc(TEXT_BYTES);
    if (text == NULL) {
        return 0;
    }
    const size_t length = aka_diag_crash_format(crash, number, text, TEXT_BYTES);
    char path[PATH_BYTES];
    aka_diag_crash_path(dir, number, path, sizeof(path));
    const bool written = write_file(path, text, length);
    free(text);
    if (!written) {
        return 0;
    }
    prune(dir);
    return number;
}

void aka_diag_crash_reason(const char *dir, uint32_t number, char *out, size_t size)
{
    snprintf(out, size, "?");
    char path[PATH_BYTES];
    aka_diag_crash_path(dir, number, path, sizeof(path));
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return;
    }
    char line[AKA_DIAG_REASON_BYTES + sizeof(REASON_KEY) + 2];
    while (fgets(line, sizeof(line), file) != NULL) {
        if (strncmp(line, REASON_KEY, strlen(REASON_KEY)) == 0) {
            line[strcspn(line, "\r\n")] = '\0';
            snprintf(out, size, "%s", line + strlen(REASON_KEY));
            break;
        }
    }
    fclose(file);
}

size_t aka_diag_crash_clear(const char *dir)
{
    uint32_t numbers[LISTED_MAX];
    const size_t count = aka_diag_crash_numbers(dir, numbers, LISTED_MAX);
    for (size_t i = 0; i < count; i++) {
        remove_file(dir, numbers[i]);
    }
    return count;
}

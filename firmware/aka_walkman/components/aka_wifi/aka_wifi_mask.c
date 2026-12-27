// Keeps the password of `wifi add` off the serial line. The console echoes what
// is typed, and it is another component's, so its echo goes through here
// (--wrap in CMakeLists.txt): the password shows as ***. Plain C, tested on the
// host.
#include <stdio.h>
#include <string.h>

#include "aka_console.h"
#include "aka_wifi_mask.h"
#include "aka_wifi_priv.h"

#define HIDDEN "***"
#define ERASE "\b \b"
#define ERASE_HIDDEN ERASE ERASE ERASE
#define NOWHERE (-1)

static bool is_space(char c)
{
    return c == ' ' || c == '\t';
}

// Reads the word at `*at` as aka_console_split() would: quotes keep spaces and
// are not part of it. `*at` is left behind the word.
static void read_word(const char *line, size_t *at, char *word, size_t size)
{
    size_t length = 0;
    bool quoted = false;
    size_t i = *at;
    while (is_space(line[i])) {
        i++;
    }
    for (; line[i] != '\0' && (quoted || !is_space(line[i])); i++) {
        if (line[i] == '"') {
            quoted = !quoted;
        } else if (length + 1 < size) {
            word[length++] = line[i];
        }
    }
    word[length] = '\0';
    *at = i;
}

// Where the password of a `wifi add <ssid> ...` line starts, else NOWHERE.
static int password_at(const char *line)
{
    char word[8];
    size_t at = 0;
    read_word(line, &at, word, sizeof(word));
    if (strcmp(word, "wifi") != 0) {
        return NOWHERE;
    }
    read_word(line, &at, word, sizeof(word));
    if (strcmp(word, "add") != 0) {
        return NOWHERE;
    }
    read_word(line, &at, word, sizeof(word)); // the name
    if (!is_space(line[at])) {
        return NOWHERE;
    }
    while (is_space(line[at])) {
        at++;
    }
    return (int)at;
}

void aka_wifi_mask_line(const char *line, char *out, size_t size)
{
    const int at = password_at(line);
    if (at == NOWHERE || line[at] == '\0') {
        snprintf(out, size, "%s", line);
    } else {
        snprintf(out, size, "%.*s%s", at, line, HIDDEN);
    }
}

void __wrap_aka_console_out_input(const char *typed, const char *added)
{
    // Only the console task comes here.
    static char masked[AKA_CONSOLE_LINE_MAX + sizeof(HIDDEN)];
    static bool shown; // whether *** is at the end of the line
    const int at = password_at(typed);
    const bool secret = at != NOWHERE && typed[at] != '\0';
    const char *echo = added;
    aka_wifi_mask_line(typed, masked, sizeof(masked));
    if (strcmp(added, ERASE) == 0) {
        if (secret) {
            echo = ""; // the *** stays until the whole password is gone
        } else if (shown) {
            echo = ERASE_HIDDEN;
        }
    } else if (added[0] != '\0' && secret) {
        echo = shown ? "" : HIDDEN;
    }
    shown = secret;
    __real_aka_console_out_input(masked, echo);
}

void aka_wifi_ip_text(uint32_t ip4, char *out, size_t size)
{
    // Network byte order: the first part is the lowest byte of this little-endian chip.
    snprintf(out, size, "%u.%u.%u.%u", (unsigned)(ip4 & 0xff), (unsigned)((ip4 >> 8) & 0xff),
             (unsigned)((ip4 >> 16) & 0xff), (unsigned)(ip4 >> 24));
}

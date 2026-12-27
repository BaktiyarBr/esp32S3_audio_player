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

// The next word, its quotes dropped. It ends at a space even inside quotes: a
// forgotten quote must not hide the command from the masking.
static void read_word(const char *line, size_t *at, char *word, size_t size)
{
    size_t length = 0;
    size_t i = *at;
    while (is_space(line[i])) {
        i++;
    }
    for (; line[i] != '\0' && !is_space(line[i]); i++) {
        if (line[i] != '"' && length + 1 < size) {
            word[length++] = line[i];
        }
    }
    word[length] = '\0';
    *at = i;
}

// Where the secret part of a `wifi` line starts, else NOWHERE. Only what the
// commands take stays: the verb, and the name of `add` or the number of
// `forget`. Whatever else was typed may be a password, as in a line with the
// verb left out or a space missed. A name in quotes is hidden too: where it ends
// is not known until the quote is closed, and if it never is, the password would
// be read as part of the name.
static int password_at(const char *line)
{
    char word[8];
    size_t at = 0;
    read_word(line, &at, word, sizeof(word));
    if (strncmp(word, "wifi", 4) != 0) {
        return NOWHERE;
    }
    if (strcmp(word, "wifi") == 0) {
        read_word(line, &at, word, sizeof(word));
        if (strcmp(word, "add") == 0 || strcmp(word, "forget") == 0) {
            while (is_space(line[at])) {
                at++;
            }
            for (; line[at] != '\0' && !is_space(line[at]); at++) {
                if (line[at] == '"') {
                    return (int)at;
                }
            }
        }
    }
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

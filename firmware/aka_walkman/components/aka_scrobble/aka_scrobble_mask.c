// Keeps tokens off the serial line. The console echoes what is typed, and it and
// its settings command are other components', so two of its steps go through
// here (--wrap in CMakeLists.txt): the value of `settings set <secret key>` is
// taken out of the line byte by byte, where the echo cannot see it, and put back
// when the line is split into its words. Plain C, tested on the host.
#include <string.h>

#include "aka_console_priv.h"
#include "aka_scrobble_mask.h"
#include "aka_settings.h"

#define HIDDEN '*'
#define KEY_BYTES 32
#define NOWHERE (-1)

// Only the console task comes here, and it has one line.
static struct {
    const aka_line_t *line;
    char value[AKA_CONSOLE_LINE_MAX + 1]; // what the stars stand for
    size_t at;                            // where in the line it begins
    size_t length;                        // 0: nothing is hidden
} hidden;

static bool is_space(char c)
{
    return c == ' ' || c == '\t';
}

// The word at `*at`, its quotes dropped; `*at` ends up behind the spaces after it.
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
    while (is_space(line[i])) {
        i++;
    }
    *at = i;
}

// Where the secret of a line starts, or NOWHERE. A key that is not known counts
// as secret: it may be a secret one, mistyped.
static int secret_at(const char *line)
{
    char word[KEY_BYTES];
    size_t at = 0;
    read_word(line, &at, word, sizeof(word));
    if (strcmp(word, "settings") != 0) {
        return NOWHERE;
    }
    read_word(line, &at, word, sizeof(word));
    if (strcmp(word, "set") != 0) {
        return NOWHERE;
    }
    read_word(line, &at, word, sizeof(word));
    const aka_setting_t *setting = aka_settings_find(word);
    if (setting != NULL && !(setting->flags & AKA_SETTING_SECRET)) {
        return NOWHERE;
    }
    return line[at] != '\0' ? (int)at : NOWHERE;
}

aka_line_event_t __wrap_aka_console_line_feed(aka_line_t *line, uint8_t byte)
{
    // A new line: what was hidden belonged to the one before.
    if (line->length == 0) {
        memset(&hidden, 0, sizeof(hidden));
    }
    const aka_line_event_t event = __real_aka_console_line_feed(line, byte);
    if (event == AKA_LINE_ADDED) {
        const size_t last = line->length - 1;
        if (hidden.length == 0) {
            const int at = secret_at(line->text);
            if (at == NOWHERE || (size_t)at != last) {
                return event;
            }
            hidden.line = line;
            hidden.at = last;
        }
        hidden.value[hidden.length++] = line->text[last];
        line->text[last] = HIDDEN;
        return AKA_LINE_IGNORED; // no echo
    }
    if (event == AKA_LINE_ERASED && hidden.length > 0) {
        hidden.length = line->length > hidden.at ? line->length - hidden.at : 0;
        return AKA_LINE_IGNORED; // nothing of it is on screen
    }
    return event;
}

aka_console_split_result_t __wrap_aka_console_split(const char *line, aka_console_args_t *args)
{
    if (hidden.length == 0 || hidden.line == NULL || line != hidden.line->text
        || strlen(line) != hidden.at + hidden.length) {
        return __real_aka_console_split(line, args);
    }
    // Not on the stack: the console task's is for the commands.
    static char whole[AKA_CONSOLE_LINE_MAX + 1];
    memcpy(whole, line, hidden.at);
    memcpy(whole + hidden.at, hidden.value, hidden.length);
    whole[hidden.at + hidden.length] = '\0';
    const aka_console_split_result_t result = __real_aka_console_split(whole, args);
    memset(whole, 0, sizeof(whole));
    memset(&hidden, 0, sizeof(hidden));
    return result;
}

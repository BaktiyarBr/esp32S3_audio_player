// Command line to arguments. Plain C, tested on the host.
#include <stdbool.h>
#include <string.h>

#include "aka_console.h"

static bool is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

// Copies one argument from *in to *out, without its quotes, and moves both past
// it. Returns false if a quote is left open.
static bool copy_argument(const char **in, char **out)
{
    bool quoted = false;
    const char *from = *in;
    char *to = *out;
    for (; *from != '\0' && (quoted || !is_space(*from)); from++) {
        if (*from == '"') {
            quoted = !quoted;
        } else {
            *to++ = *from;
        }
    }
    *to++ = '\0';
    *in = *from == '\0' ? from : from + 1;
    *out = to;
    return !quoted;
}

static aka_console_split_result_t reject(aka_console_args_t *args,
                                         aka_console_split_result_t result)
{
    *args = (aka_console_args_t){0};
    return result;
}

aka_console_split_result_t aka_console_split(const char *line, aka_console_args_t *args)
{
    *args = (aka_console_args_t){0};
    if (strlen(line) > AKA_CONSOLE_LINE_MAX) {
        return AKA_CONSOLE_SPLIT_TOO_LONG;
    }

    const char *in = line;
    char *out = args->text;
    for (;;) {
        while (is_space(*in)) {
            in++;
        }
        if (*in == '\0') {
            return AKA_CONSOLE_SPLIT_OK;
        }
        if (args->argc == AKA_CONSOLE_ARGS_MAX) {
            return reject(args, AKA_CONSOLE_SPLIT_TOO_MANY_ARGS);
        }
        args->argv[args->argc++] = out;
        if (!copy_argument(&in, &out)) {
            return reject(args, AKA_CONSOLE_SPLIT_UNTERMINATED_QUOTE);
        }
    }
}

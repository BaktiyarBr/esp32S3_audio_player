// Line-based command console on UART0. A component adds a command without any
// edit to main/:
//
//   static esp_err_t cmd_hello(int argc, char **argv)
//   {
//       if (argc != 2) {
//           return aka_console_fail("usage: hello <name>");
//       }
//       printf("hello: %s\n", argv[1]);
//       return ESP_OK;
//   }
//   AKA_CONSOLE_CMD(hello, "greet someone", cmd_hello);
//
// and lists aka_console in its PRIV_REQUIRES. argv[0] is the command name.
// Commands run one at a time in the console task. A command prints whole lines
// (each ends in '\n'); the console then prints exactly one result line: "OK" if
// the command returned ESP_OK, else "ERR <reason>".
#pragma once

#include "esp_err.h"

#define AKA_CONSOLE_LINE_MAX 256 // bytes, without the line ending
#define AKA_CONSOLE_ARGS_MAX 8   // including the command name

typedef esp_err_t (*aka_console_fn)(int argc, char **argv);

// Registry node; only AKA_CONSOLE_CMD creates these.
typedef struct aka_console_cmd {
    const char *name;
    const char *help;
    aka_console_fn fn;
    struct aka_console_cmd *next;
} aka_console_cmd_t;

void aka_console_register(aka_console_cmd_t *cmd);

// Sets the reason of the "ERR <reason>" line and returns ESP_FAIL. Call it only
// from a command. A command that fails without it gets the error's name.
esp_err_t aka_console_fail(const char *format, ...) __attribute__((format(printf, 1, 2)));

#define AKA_CONSOLE_CMD(name_, help_, fn_)                                       \
    static aka_console_cmd_t aka_console_node_##name_ = {                        \
        .name = #name_, .help = (help_), .fn = (fn_)};                           \
    __attribute__((constructor)) static void aka_console_register_##name_(void)  \
    {                                                                            \
        aka_console_register(&aka_console_node_##name_);                         \
    }                                                                            \
    _Static_assert(sizeof(help_) > 1, "a console command needs a help text")

typedef enum {
    AKA_CONSOLE_SPLIT_OK,
    AKA_CONSOLE_SPLIT_TOO_LONG,
    AKA_CONSOLE_SPLIT_TOO_MANY_ARGS,
    AKA_CONSOLE_SPLIT_UNTERMINATED_QUOTE,
} aka_console_split_result_t;

typedef struct {
    int argc;
    char *argv[AKA_CONSOLE_ARGS_MAX + 1]; // NULL terminated, points into text
    char text[AKA_CONSOLE_LINE_MAX + 1];
} aka_console_args_t;

// Splits a line at spaces and tabs. Double quotes keep spaces inside one
// argument and are removed. There are no escapes, and ' is an ordinary
// character. argc is 0 for an empty line and on every error.
aka_console_split_result_t aka_console_split(const char *line, aka_console_args_t *args);

// Command registry and execution. Plain C, tested on the host.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "aka_console_priv.h"

#define REASON_BYTES 128

// Sorted by name. Written only by constructors, before any task.
static aka_console_cmd_t *commands;
// Reason of the running command. Commands run one at a time.
static char fail_reason[REASON_BYTES];

void aka_console_register(aka_console_cmd_t *cmd)
{
    aka_console_cmd_t **slot = &commands;
    while (*slot != NULL && strcmp((*slot)->name, cmd->name) <= 0) {
        slot = &(*slot)->next;
    }
    cmd->next = *slot;
    *slot = cmd;
}

const aka_console_cmd_t *aka_console_commands(void)
{
    return commands;
}

esp_err_t aka_console_fail(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(fail_reason, sizeof(fail_reason), format, args);
    va_end(args);
    return ESP_FAIL;
}

void aka_console_reject(const char *reason)
{
    printf("ERR %s\n", reason);
}

static const aka_console_cmd_t *find(const char *name)
{
    const aka_console_cmd_t *cmd = commands;
    while (cmd != NULL && strcmp(cmd->name, name) != 0) {
        cmd = cmd->next;
    }
    return cmd;
}

static void run(const aka_console_cmd_t *cmd, int argc, char **argv)
{
    fail_reason[0] = '\0';
    esp_err_t rc = cmd->fn(argc, argv);
    if (rc == ESP_OK) {
        printf("OK\n");
        return;
    }
    aka_console_reject(fail_reason[0] != '\0' ? fail_reason : esp_err_to_name(rc));
}

void aka_console_execute(const char *line)
{
    // Not on the stack: commands get as much of the task's stack as possible.
    static aka_console_args_t args;

    switch (aka_console_split(line, &args)) {
    case AKA_CONSOLE_SPLIT_TOO_LONG:
        aka_console_reject("line too long");
        return;
    case AKA_CONSOLE_SPLIT_TOO_MANY_ARGS:
        aka_console_reject("too many arguments");
        return;
    case AKA_CONSOLE_SPLIT_UNTERMINATED_QUOTE:
        aka_console_reject("unterminated quote");
        return;
    case AKA_CONSOLE_SPLIT_OK:
        break;
    }
    if (args.argc == 0) {
        return;
    }
    const aka_console_cmd_t *cmd = find(args.argv[0]);
    if (cmd == NULL) {
        aka_console_reject("unknown command");
        return;
    }
    run(cmd, args.argc, args.argv);
}

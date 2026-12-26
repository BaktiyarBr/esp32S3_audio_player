// Runs one console line and returns what it wrote to standard output.
#pragma once

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "aka_console_priv.h"
#include "unity.h"

#define CAPTURE_BYTES 16384

static const char *run_line(const char *line)
{
    static char output[CAPTURE_BYTES];
    // Not tmpfile(): it needs a writable /tmp.
    char name[] = "capture_XXXXXX";
    int descriptor = mkstemp(name);
    TEST_ASSERT_TRUE(descriptor >= 0);
    unlink(name);
    FILE *file = fdopen(descriptor, "w+");
    TEST_ASSERT_NOT_NULL(file);
    fflush(stdout);
    int saved = dup(STDOUT_FILENO);
    dup2(fileno(file), STDOUT_FILENO);

    aka_console_execute(line);

    fflush(stdout);
    dup2(saved, STDOUT_FILENO);
    close(saved);
    rewind(file);
    size_t size = fread(output, 1, sizeof(output) - 1, file);
    output[size] = '\0';
    fclose(file);
    return output;
}

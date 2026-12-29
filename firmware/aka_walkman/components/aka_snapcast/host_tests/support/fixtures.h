// The messages of tests/host/fixtures/snapcast/, written by
// tools/fake_snapserver.py --fixtures after the protocol of snapcast v0.31.0.
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_snap_proto.h"
#include "unity.h"

typedef struct {
    aka_snap_header_t header;
    uint8_t *payload;
} fixture_t;

// The files are found beside this one, whatever folder the test runs in.
static fixture_t fixture(const char *name)
{
    char path[1024];
    const char *file = __FILE__;
    const char *end = strstr(file, "components/aka_snapcast/");
    TEST_ASSERT_NOT_NULL(end);
    snprintf(path, sizeof(path), "%.*stests/host/fixtures/snapcast/%s", (int)(end - file), file,
             name);
    FILE *in = fopen(path, "rb");
    TEST_ASSERT_NOT_NULL_MESSAGE(in, path);
    uint8_t header[AKA_SNAP_HEADER_BYTES];
    TEST_ASSERT_EQUAL(sizeof(header), fread(header, 1, sizeof(header), in));
    fixture_t message;
    aka_snap_header_read(header, &message.header);
    message.payload = malloc(message.header.size + 1);
    TEST_ASSERT_EQUAL(message.header.size, fread(message.payload, 1, message.header.size, in));
    fclose(in);
    return message;
}

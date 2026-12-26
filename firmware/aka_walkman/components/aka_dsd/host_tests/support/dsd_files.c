#include "dsd_files.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define DSF_BLOCK 4096

uint8_t dsd_sound(int channel, size_t index)
{
    return (uint8_t)(index * 7 + index / 251 + (size_t)channel * 101 + 1);
}

static void temp_file(char path[DSD_PATH_MAX])
{
    const char *dir = getenv("TMPDIR");
    snprintf(path, DSD_PATH_MAX, "%s/aka_dsd_XXXXXX", dir != NULL ? dir : "/tmp");
    const int fd = mkstemp(path);
    assert(fd >= 0);
    close(fd);
}

static FILE *create(char path[DSD_PATH_MAX])
{
    temp_file(path);
    FILE *file = fopen(path, "wb");
    assert(file != NULL);
    return file;
}

static void put(FILE *file, const void *data, size_t len)
{
    assert(fwrite(data, 1, len, file) == len);
}

static void put_le(FILE *file, uint64_t value, int bytes)
{
    for (int i = 0; i < bytes; i++) {
        const uint8_t byte = (uint8_t)(value >> (8 * i));
        put(file, &byte, 1);
    }
}

static void put_be(FILE *file, uint64_t value, int bytes)
{
    for (int i = bytes - 1; i >= 0; i--) {
        const uint8_t byte = (uint8_t)(value >> (8 * i));
        put(file, &byte, 1);
    }
}

static uint8_t reversed(uint8_t value)
{
    uint8_t out = 0;
    for (int bit = 0; bit < 8; bit++) {
        out = (uint8_t)(out | ((value >> bit) & 1) << (7 - bit));
    }
    return out;
}

void dsd_write_dsf(char path[DSD_PATH_MAX], const dsd_spec_t *spec)
{
    const size_t blocks = (spec->bytes + DSF_BLOCK - 1) / DSF_BLOCK;
    const uint64_t data = (uint64_t)blocks * DSF_BLOCK * spec->channels;
    FILE *file = create(path);
    put(file, "DSD ", 4);
    put_le(file, 28, 8);
    put_le(file, 28 + 52 + 12 + data, 8);
    put_le(file, 0, 8);
    put(file, "fmt ", 4);
    put_le(file, 52, 8);
    const uint32_t fields[] = {1, 0, 2, spec->channels, spec->rate, 1};
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
        put_le(file, fields[i], 4);
    }
    put_le(file, (uint64_t)spec->bytes * 8, 8);
    put_le(file, DSF_BLOCK, 4);
    put_le(file, 0, 4);
    put(file, "data", 4);
    put_le(file, 12 + data, 8);
    for (size_t block = 0; block < blocks; block++) {
        for (uint32_t c = 0; c < spec->channels; c++) {
            uint8_t bytes[DSF_BLOCK] = {0}; // the padding of the last block
            for (size_t i = 0; i < DSF_BLOCK && block * DSF_BLOCK + i < spec->bytes; i++) {
                bytes[i] = reversed(dsd_sound((int)c, block * DSF_BLOCK + i));
            }
            put(file, bytes, sizeof(bytes));
        }
    }
    assert(fclose(file) == 0);
}

static void put_chunk_header(FILE *file, const char *id, uint64_t size)
{
    put(file, id, 4);
    put_be(file, size, 8);
}

void dsd_write_dff(char path[DSD_PATH_MAX], const dsd_spec_t *spec)
{
    const char *compression = spec->compression != NULL ? spec->compression : "DSD ";
    const uint64_t data = (uint64_t)spec->bytes * spec->channels;
    const uint64_t chnl = 2 + 4 * (uint64_t)spec->channels;
    const uint64_t prop = 4 + (12 + 4) + (12 + chnl) + (12 + 6);
    FILE *file = create(path);
    put_chunk_header(file, "FRM8", 4 + 16 + 12 + prop + 12 + data);
    put(file, "DSD ", 4);
    put_chunk_header(file, "FVER", 4);
    put_be(file, 0x01050000, 4);
    put_chunk_header(file, "PROP", prop);
    put(file, "SND ", 4);
    put_chunk_header(file, "FS  ", 4);
    put_be(file, spec->rate, 4);
    put_chunk_header(file, "CHNL", chnl);
    put_be(file, spec->channels, 2);
    for (uint32_t c = 0; c < spec->channels; c++) {
        put(file, c == 0 ? "SLFT" : "SRGT", 4);
    }
    put_chunk_header(file, "CMPR", 6); // the id and an empty name
    put(file, compression, 4);
    put_be(file, 0, 2);
    put_chunk_header(file, strcmp(compression, "DST ") == 0 ? "DST " : "DSD ", data);
    for (size_t i = 0; i < spec->bytes; i++) {
        for (uint32_t c = 0; c < spec->channels; c++) {
            const uint8_t byte = dsd_sound((int)c, i);
            put(file, &byte, 1);
        }
    }
    assert(fclose(file) == 0);
}

void dsd_write_bytes(char path[DSD_PATH_MAX], const void *data, size_t len)
{
    FILE *file = create(path);
    put(file, data, len);
    assert(fclose(file) == 0);
}

void dsd_truncate(const char *path, size_t len)
{
    assert(truncate(path, (off_t)len) == 0);
}

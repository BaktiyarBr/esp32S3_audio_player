// A source over memory for the decoder tests, which may refuse to seek and then
// also hands out short pieces.
#pragma once

#include <stdlib.h>
#include <string.h>

#include "aka_src.h"

typedef struct {
    aka_src_t base;
    const uint8_t *data;
    size_t len;
    size_t pos;
    size_t piece;
} mem_t;

static int mem_read(aka_src_t *src, void *buffer, size_t len)
{
    mem_t *mem = (mem_t *)src;
    size_t count = mem->pos < mem->len ? mem->len - mem->pos : 0;
    count = count < len ? count : len;
    count = count < mem->piece ? count : mem->piece;
    memcpy(buffer, mem->data + mem->pos, count);
    mem->pos += count;
    return (int)count;
}

static esp_err_t mem_seek(aka_src_t *src, uint64_t offset)
{
    ((mem_t *)src)->pos = (size_t)offset;
    return ESP_OK;
}

static uint64_t mem_tell(aka_src_t *src)
{
    return ((mem_t *)src)->pos;
}

static int64_t mem_size(aka_src_t *src)
{
    return (int64_t)((mem_t *)src)->len;
}

static void mem_close(aka_src_t *src)
{
    free(src);
}

static aka_src_t *memory(const uint8_t *data, size_t len, bool seekable)
{
    mem_t *mem = calloc(1, sizeof(*mem));
    *mem = (mem_t){
        .base = {.read = mem_read,
                 .seek = mem_seek,
                 .tell = mem_tell,
                 .size = mem_size,
                 .close = mem_close,
                 .seekable = seekable},
        .data = data,
        .len = len,
        .piece = seekable ? SIZE_MAX : 7,
    };
    return &mem->base;
}

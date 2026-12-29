// The allocator behind _ogg_malloc and friends (libogg/include/ogg/os_types.h).
// Plain C, tested on the host.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "aka_vbs_arena.h"
#include "aka_vbs_priv.h"

// In front of every allocation; the union keeps what follows it aligned.
union aka_vbs_block {
    struct {
        aka_vbs_block_t *prev;
        aka_vbs_block_t *next;
        size_t bytes;
    } link;
    long long align_integer;
    double align_float;
};

static __thread aka_vbs_arena_t *current;

void aka_vbs_arena_enter(aka_vbs_arena_t *arena)
{
    current = arena;
}

void aka_vbs_arena_leave(void)
{
    current = NULL;
}

static void link_block(aka_vbs_arena_t *arena, aka_vbs_block_t *block)
{
    block->link.prev = NULL;
    block->link.next = arena->first;
    if (arena->first != NULL) {
        arena->first->link.prev = block;
    }
    arena->first = block;
}

static void unlink_block(aka_vbs_arena_t *arena, aka_vbs_block_t *block)
{
    if (block->link.prev != NULL) {
        block->link.prev->link.next = block->link.next;
    } else {
        arena->first = block->link.next;
    }
    if (block->link.next != NULL) {
        block->link.next->link.prev = block->link.prev;
    }
}

// Does not return without memory.
static void fail(void)
{
    if (current == NULL) {
        abort(); // Tremor was called outside an arena: a bug in this component
    }
    longjmp(current->failed, 1);
}

void *aka_vbs_ogg_malloc(size_t size)
{
    if (current == NULL || size > SIZE_MAX - sizeof(aka_vbs_block_t)) {
        fail();
    }
    aka_vbs_block_t *block = aka_vbs_alloc(sizeof(*block) + size);
    if (block == NULL) {
        fail();
    }
    block->link.bytes = size;
    link_block(current, block);
    current->allocations++;
    return block + 1;
}

void *aka_vbs_ogg_calloc(size_t count, size_t size)
{
    if (size != 0 && count > SIZE_MAX / size) {
        fail();
    }
    void *memory = aka_vbs_ogg_malloc(count * size);
    memset(memory, 0, count * size);
    return memory;
}

void aka_vbs_ogg_free(void *memory)
{
    if (memory == NULL || current == NULL) {
        return; // outside an arena the release gives it back
    }
    aka_vbs_block_t *block = (aka_vbs_block_t *)memory - 1;
    unlink_block(current, block);
    heap_caps_free(block);
}

void *aka_vbs_ogg_realloc(void *memory, size_t size)
{
    void *bigger = aka_vbs_ogg_malloc(size);
    if (memory != NULL) {
        const size_t old = ((const aka_vbs_block_t *)memory - 1)->link.bytes;
        memcpy(bigger, memory, old < size ? old : size);
        aka_vbs_ogg_free(memory);
    }
    return bigger;
}

void aka_vbs_arena_release(aka_vbs_arena_t *arena)
{
    aka_vbs_block_t *block = arena->first;
    while (block != NULL) {
        aka_vbs_block_t *next = block->link.next;
        heap_caps_free(block);
        block = next;
    }
    arena->first = NULL;
}

// Memory, a growable array, a hash table and a sort.
#include <string.h>

#include "aka_lib_priv.h"
#include "esp_heap_caps.h"

#define VEC_FIRST_BYTES 1024
#define MAP_FIRST_PAIRS 64
#define HASH_PRIME 16777619u

void *aka_lib_alloc(size_t bytes)
{
    return heap_caps_malloc(bytes > 0 ? bytes : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

void aka_lib_free(void *pointer)
{
    heap_caps_free(pointer);
}

void *aka_lib_vec_add(aka_lib_vec_t *vec, size_t bytes)
{
    if (vec->used + bytes > vec->capacity) {
        size_t capacity = vec->capacity > 0 ? vec->capacity : VEC_FIRST_BYTES;
        while (capacity < vec->used + bytes) {
            capacity *= 2;
        }
        uint8_t *data = aka_lib_alloc(capacity);
        if (data == NULL) {
            return NULL;
        }
        if (vec->used > 0) {
            memcpy(data, vec->data, vec->used);
        }
        aka_lib_free(vec->data);
        vec->data = data;
        vec->capacity = capacity;
    }
    void *end = vec->data + vec->used;
    vec->used += bytes;
    return end;
}

void aka_lib_vec_free(aka_lib_vec_t *vec)
{
    aka_lib_free(vec->data);
    *vec = (aka_lib_vec_t){0};
}

uint32_t aka_lib_hash(uint32_t seed, const void *data, size_t len)
{
    const uint8_t *bytes = data;
    uint32_t hash = seed;
    for (size_t i = 0; i < len; i++) {
        hash = (hash ^ bytes[i]) * HASH_PRIME;
    }
    return hash;
}

uint32_t aka_lib_hash_text(uint32_t seed, const char *text)
{
    // With the NUL, so that "ab" + "c" and "a" + "bc" differ.
    return aka_lib_hash(seed, text, strlen(text) + 1);
}

bool aka_lib_map_find(const aka_lib_map_t *map, uint32_t hash, aka_lib_match_fn match,
                      const void *ctx, uint32_t *value)
{
    if (map->capacity == 0) {
        return false;
    }
    const size_t mask = map->capacity - 1;
    for (size_t i = hash & mask; map->slots[2 * i + 1] != 0; i = (i + 1) & mask) {
        if (map->slots[2 * i] == hash && match(ctx, map->slots[2 * i + 1] - 1)) {
            *value = map->slots[2 * i + 1] - 1;
            return true;
        }
    }
    return false;
}

static void place(uint32_t *slots, size_t capacity, uint32_t hash, uint32_t stored)
{
    const size_t mask = capacity - 1;
    size_t i = hash & mask;
    while (slots[2 * i + 1] != 0) {
        i = (i + 1) & mask;
    }
    slots[2 * i] = hash;
    slots[2 * i + 1] = stored;
}

static bool grow(aka_lib_map_t *map)
{
    const size_t capacity = map->capacity > 0 ? map->capacity * 2 : MAP_FIRST_PAIRS;
    const size_t bytes = capacity * 2 * sizeof(uint32_t);
    uint32_t *slots = aka_lib_alloc(bytes);
    if (slots == NULL) {
        return false;
    }
    memset(slots, 0, bytes);
    for (size_t i = 0; i < map->capacity; i++) {
        if (map->slots[2 * i + 1] != 0) {
            place(slots, capacity, map->slots[2 * i], map->slots[2 * i + 1]);
        }
    }
    aka_lib_free(map->slots);
    map->slots = slots;
    map->capacity = capacity;
    return true;
}

bool aka_lib_map_put(aka_lib_map_t *map, uint32_t hash, uint32_t value)
{
    if ((map->used + 1) * 4 > map->capacity * 3 && !grow(map)) {
        return false;
    }
    place(map->slots, map->capacity, hash, value + 1);
    map->used++;
    return true;
}

void aka_lib_map_free(aka_lib_map_t *map)
{
    aka_lib_free(map->slots);
    *map = (aka_lib_map_t){0};
}

// Merges the sorted runs [0, half) and [half, count) of `ids`.
static void merge(uint32_t *ids, size_t half, size_t count, uint32_t *scratch,
                  aka_lib_compare_fn compare, const void *ctx)
{
    memcpy(scratch, ids, half * sizeof(*ids));
    size_t left = 0;
    size_t right = half;
    size_t out = 0;
    while (left < half && right < count) {
        ids[out++] = compare(ctx, ids[right], scratch[left]) < 0 ? ids[right++] : scratch[left++];
    }
    while (left < half) {
        ids[out++] = scratch[left++];
    }
}

void aka_lib_sort(uint32_t *ids, size_t count, uint32_t *scratch, aka_lib_compare_fn compare,
                  const void *ctx)
{
    if (count < 2) {
        return;
    }
    const size_t half = count / 2;
    aka_lib_sort(ids, half, scratch, compare, ctx); // depth log2(count)
    aka_lib_sort(ids + half, count - half, scratch, compare, ctx);
    merge(ids, half, count, scratch, compare, ctx);
}

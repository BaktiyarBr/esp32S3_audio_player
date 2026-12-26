// The queue: the entries as listed (`items`) and as played (`order`), and a
// cursor into the order of play. Plain C, tested on the host.
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "aka_player_port.h"
#include "aka_player_priv.h"
#include "aka_queue.h"
#include "esp_log.h"

#define FIRST_CAPACITY 64
// Any value but 0, which xorshift cannot leave.
#define SEED_FOR_ZERO 0x9e3779b9u

typedef struct {
    uint16_t cue_track;
    uint32_t start_ms;
    uint32_t end_ms;
    char path[];
} item_t;

// Behind AKA_PLAYER_LOCK_QUEUE.
static struct {
    item_t **items;
    item_t **order;
    size_t len;
    size_t capacity;
    size_t pos;    // in `order`
    bool on_entry; // order[pos] is current; else it is what comes next
    bool shuffle;
    aka_repeat_t repeat;
} queue;

static void lock(void)
{
    aka_player_port_lock(AKA_PLAYER_LOCK_QUEUE);
}

static void unlock(void)
{
    aka_player_port_unlock(AKA_PLAYER_LOCK_QUEUE);
}

static uint32_t xorshift(uint32_t *state)
{
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

void aka_player_shuffle(uint16_t *order, size_t count, uint32_t seed)
{
    for (size_t i = 0; i < count; i++) {
        order[i] = (uint16_t)i;
    }
    uint32_t state = seed != 0 ? seed : SEED_FOR_ZERO;
    for (size_t i = count; i > 1; i--) {
        const size_t j = xorshift(&state) % i;
        const uint16_t swapped = order[i - 1];
        order[i - 1] = order[j];
        order[j] = swapped;
    }
}

static size_t find(item_t *const *list, const item_t *item)
{
    size_t i = 0;
    while (i < queue.len && list[i] != item) {
        i++;
    }
    return i;
}

static void insert_at(item_t **list, size_t at, item_t *item)
{
    memmove(&list[at + 1], &list[at], (queue.len - at) * sizeof(*list));
    list[at] = item;
}

static void remove_at(item_t **list, size_t at)
{
    memmove(&list[at], &list[at + 1], (queue.len - at - 1) * sizeof(*list));
}

static bool make_room(void)
{
    if (queue.len >= AKA_QUEUE_MAX) {
        return false;
    }
    if (queue.len < queue.capacity) {
        return true;
    }
    const size_t capacity = queue.capacity == 0 ? FIRST_CAPACITY : queue.capacity * 2;
    item_t **items = aka_player_port_alloc(capacity * sizeof(*items));
    item_t **order = aka_player_port_alloc(capacity * sizeof(*order));
    if (items == NULL || order == NULL) {
        aka_player_port_free(items);
        aka_player_port_free(order);
        return false;
    }
    if (queue.len > 0) {
        memcpy(items, queue.items, queue.len * sizeof(*items));
        memcpy(order, queue.order, queue.len * sizeof(*order));
    }
    aka_player_port_free(queue.items);
    aka_player_port_free(queue.order);
    queue.items = items;
    queue.order = order;
    queue.capacity = capacity;
    return true;
}

static item_t *new_item(const aka_queue_entry_t *entry)
{
    const size_t length = strnlen(entry->path, AKA_QUEUE_PATH_MAX);
    if (length == 0 || length >= AKA_QUEUE_PATH_MAX) {
        return NULL;
    }
    item_t *item = aka_player_port_alloc(sizeof(*item) + length + 1);
    if (item != NULL) {
        item->cue_track = entry->cue_track;
        item->start_ms = entry->start_ms;
        item->end_ms = entry->end_ms;
        memcpy(item->path, entry->path, length + 1);
    }
    return item;
}

static void copy_out(const item_t *item, aka_queue_entry_t *out)
{
    *out = (aka_queue_entry_t){
        .cue_track = item->cue_track, .start_ms = item->start_ms, .end_ms = item->end_ms};
    snprintf(out->path, sizeof(out->path), "%s", item->path);
}

// The first position of the order of play that has not been played.
static size_t upcoming(void)
{
    return queue.on_entry ? queue.pos + 1 : queue.pos;
}

// Into the list at `index` and into the order of play at `at`.
static void insert(item_t *item, size_t index, size_t at)
{
    insert_at(queue.items, index, item);
    insert_at(queue.order, at, item);
    if (!queue.on_entry && at < queue.pos) {
        queue.pos++;
    }
    queue.len++;
}

static esp_err_t add(const aka_queue_entry_t *entry, bool next)
{
    if (entry == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    item_t *item = new_item(entry);
    if (item == NULL) {
        return ESP_ERR_NO_MEM;
    }
    lock();
    if (!make_room()) {
        unlock();
        aka_player_port_free(item);
        return ESP_ERR_NO_MEM;
    }
    size_t index = queue.len;
    size_t at = queue.len;
    if (next) {
        at = upcoming() < queue.len ? upcoming() : queue.len;
        if (queue.on_entry) {
            index = find(queue.items, queue.order[queue.pos]) + 1;
        } else if (at < queue.len) {
            index = find(queue.items, queue.order[at]);
        }
    } else if (queue.shuffle && upcoming() < queue.len) {
        const size_t from = upcoming();
        at = from + aka_player_port_random() % (queue.len - from + 1);
    }
    insert(item, index, queue.shuffle ? at : index);
    unlock();
    return ESP_OK;
}

esp_err_t aka_queue_append(const aka_queue_entry_t *entry)
{
    return add(entry, false);
}

esp_err_t aka_queue_insert_next(const aka_queue_entry_t *entry)
{
    return add(entry, true);
}

size_t aka_queue_length(void)
{
    lock();
    const size_t len = queue.len;
    unlock();
    return len;
}

esp_err_t aka_queue_get(size_t index, aka_queue_entry_t *out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    lock();
    const bool found = index < queue.len;
    if (found) {
        copy_out(queue.items[index], out);
    }
    unlock();
    return found ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t aka_queue_remove(size_t index)
{
    lock();
    if (index >= queue.len) {
        unlock();
        return ESP_ERR_NOT_FOUND;
    }
    item_t *item = queue.items[index];
    const size_t at = find(queue.order, item);
    remove_at(queue.items, index);
    remove_at(queue.order, at);
    queue.len--;
    if (at < queue.pos) {
        queue.pos--;
    } else if (at == queue.pos) {
        queue.on_entry = false; // what followed is now at `pos`
    }
    unlock();
    aka_player_port_free(item);
    return ESP_OK;
}

void aka_queue_clear(void)
{
    lock();
    for (size_t i = 0; i < queue.len; i++) {
        aka_player_port_free(queue.items[i]);
    }
    queue.len = 0;
    queue.pos = 0;
    queue.on_entry = false;
    unlock();
}

int aka_queue_current(void)
{
    lock();
    const int index =
        queue.on_entry ? (int)find(queue.items, queue.order[queue.pos]) : -1;
    unlock();
    return index;
}

// The order of play as `seed` gives it. false without memory.
static bool reorder(uint32_t seed)
{
    uint16_t *picked = aka_player_port_alloc(queue.len * sizeof(*picked));
    if (picked == NULL) {
        return false;
    }
    aka_player_shuffle(picked, queue.len, seed);
    for (size_t i = 0; i < queue.len; i++) {
        queue.order[i] = queue.items[picked[i]];
    }
    aka_player_port_free(picked);
    return true;
}

void aka_queue_set_shuffle(bool on, uint32_t seed)
{
    lock();
    queue.shuffle = on;
    item_t *cursor = queue.pos < queue.len ? queue.order[queue.pos] : NULL;
    if (queue.len == 0) {
        queue.pos = 0;
    } else if (!on) {
        memcpy(queue.order, queue.items, queue.len * sizeof(*queue.order));
        queue.pos = cursor != NULL ? find(queue.order, cursor) : queue.len;
    } else if (reorder(seed)) {
        if (queue.on_entry) { // it has been played: the others come behind it
            const size_t at = find(queue.order, cursor);
            queue.order[at] = queue.order[0];
            queue.order[0] = cursor;
        }
        queue.pos = 0;
    }
    unlock();
    if (on) {
        ESP_LOGI(AKA_PLAYER_TAG, "shuffle seed=%" PRIu32, seed);
    }
}

bool aka_queue_shuffle(void)
{
    lock();
    const bool on = queue.shuffle;
    unlock();
    return on;
}

void aka_queue_set_repeat(aka_repeat_t repeat)
{
    lock();
    queue.repeat = repeat;
    unlock();
}

aka_repeat_t aka_queue_repeat(void)
{
    lock();
    const aka_repeat_t repeat = queue.repeat;
    unlock();
    return repeat;
}

// Makes order[at] the current entry. Lock held.
static void take(size_t at, aka_queue_entry_t *out)
{
    queue.pos = at;
    queue.on_entry = true;
    copy_out(queue.order[at], out);
}

bool aka_player_queue_first(aka_queue_entry_t *out)
{
    lock();
    const bool found = queue.len > 0;
    if (found) {
        take(0, out);
    }
    unlock();
    return found;
}

// Where in the order of play the entry behind the current one is; `len` or
// more: there is none. Lock held.
static size_t following(bool natural)
{
    const size_t at = upcoming();
    if (natural && queue.on_entry && queue.repeat == AKA_REPEAT_ONE) {
        return queue.pos;
    }
    return at >= queue.len && queue.repeat == AKA_REPEAT_ALL ? 0 : at;
}

bool aka_player_queue_next(bool natural, aka_queue_entry_t *out)
{
    lock();
    const size_t at = following(natural);
    const bool found = at < queue.len;
    if (found) {
        take(at, out);
    }
    unlock();
    return found;
}

bool aka_player_queue_peek(bool natural, aka_queue_entry_t *out)
{
    lock();
    const size_t at = following(natural);
    const bool found = at < queue.len;
    if (found) {
        copy_out(queue.order[at], out);
    }
    unlock();
    return found;
}

bool aka_player_queue_prev(aka_queue_entry_t *out)
{
    lock();
    const bool wrap = queue.pos == 0 && queue.repeat == AKA_REPEAT_ALL;
    const bool found = queue.len > 0 && (queue.pos > 0 || wrap);
    if (found) {
        take(wrap ? queue.len - 1 : queue.pos - 1, out);
    }
    unlock();
    return found;
}

void aka_player_queue_leave(void)
{
    lock();
    if (queue.on_entry) {
        queue.on_entry = false;
        queue.pos++;
    }
    unlock();
}

void aka_player_queue_reset(void)
{
    aka_queue_clear();
    lock();
    aka_player_port_free(queue.items);
    aka_player_port_free(queue.order);
    memset(&queue, 0, sizeof(queue));
    unlock();
}

void aka_queue_label(const aka_queue_entry_t *entry, char *out, size_t size)
{
    if (entry->cue_track > 0) {
        snprintf(out, size, "%s#%" PRIu16, entry->path, entry->cue_track);
    } else {
        snprintf(out, size, "%s", entry->path);
    }
}

// Puts the collected tracks in the order queries return them and lays out the
// index image.
#include <string.h>

#include "aka_lib_builder.h"

// Folded copies of the strings that are compared while sorting.
typedef struct {
    const aka_lib_builder_t *builder;
    aka_lib_vec_t text;
    uint32_t *offsets; // of each key in `text`
    uint32_t *extra;   // a second key per entry: the album artist
} keys_t;

static const char *pool_at(const aka_lib_builder_t *builder, uint32_t offset)
{
    return (const char *)builder->pool.data + offset;
}

// Adds the folded copy of a pool string; UINT32_MAX without memory.
static uint32_t add_key(keys_t *keys, uint32_t pool_offset)
{
    const char *text = pool_at(keys->builder, pool_offset);
    const uint32_t at = (uint32_t)keys->text.used;
    const size_t room = strlen(text) + 1;
    char *out = aka_lib_vec_add(&keys->text, room);
    if (out == NULL) {
        return UINT32_MAX;
    }
    keys->text.used -= room - (aka_lib_fold(out, text) + 1);
    return at;
}

static const char *key_at(const keys_t *keys, uint32_t offset)
{
    return (const char *)keys->text.data + offset;
}

static void keys_free(keys_t *keys)
{
    aka_lib_vec_free(&keys->text);
    aka_lib_free(keys->offsets);
    aka_lib_free(keys->extra);
}

// ---- artists, albums and genres ----

typedef struct {
    keys_t keys;
    const aka_lib_row_t *rows;
    bool skip_the;
} names_t;

// By folded name, without "The " where asked; then by the bytes, so that the
// order never depends on the order of the scan.
static int compare_name(const names_t *names, uint32_t offset_a, uint32_t offset_b,
                        uint32_t text_a, uint32_t text_b)
{
    const char *a = key_at(&names->keys, offset_a);
    const char *b = key_at(&names->keys, offset_b);
    if (names->skip_the) {
        a = aka_lib_skip_the(a);
        b = aka_lib_skip_the(b);
    }
    const int order = strcmp(a, b);
    return order != 0 ? order
                      : strcmp(pool_at(names->keys.builder, text_a),
                               pool_at(names->keys.builder, text_b));
}

static int compare_rows(const void *ctx, uint32_t a, uint32_t b)
{
    const names_t *names = ctx;
    const int order = compare_name(names, names->keys.offsets[a], names->keys.offsets[b],
                                   names->rows[a].text, names->rows[b].text);
    if (order != 0 || names->keys.extra == NULL) {
        return order;
    }
    return compare_name(names, names->keys.extra[a], names->keys.extra[b],
                        names->rows[a].other, names->rows[b].other);
}

// Fills `order` (position to old index) and `rank` (old index to position) of
// the rows of a table.
static esp_err_t sort_table(const aka_lib_builder_t *builder, const aka_lib_table_t *table,
                            bool skip_the, bool has_other, uint32_t *order, uint32_t *rank,
                            uint32_t *scratch)
{
    const uint32_t count = aka_lib_table_count(table);
    names_t names = {.keys = {.builder = builder}, .rows = aka_lib_table_rows(table),
                     .skip_the = skip_the};
    names.keys.offsets = aka_lib_alloc((size_t)count * sizeof(uint32_t));
    names.keys.extra = has_other ? aka_lib_alloc((size_t)count * sizeof(uint32_t)) : NULL;
    bool ok = names.keys.offsets != NULL && (!has_other || names.keys.extra != NULL);
    for (uint32_t i = 0; ok && i < count; i++) {
        names.keys.offsets[i] = add_key(&names.keys, names.rows[i].text);
        ok = names.keys.offsets[i] != UINT32_MAX;
        if (ok && has_other) {
            names.keys.extra[i] = add_key(&names.keys, names.rows[i].other);
            ok = names.keys.extra[i] != UINT32_MAX;
        }
        order[i] = i;
    }
    if (ok) {
        aka_lib_sort(order, count, scratch, compare_rows, &names);
        for (uint32_t i = 0; i < count; i++) {
            rank[order[i]] = i;
        }
    }
    keys_free(&names.keys);
    return ok ? ESP_OK : ESP_ERR_NO_MEM;
}

// ---- folders and tracks ----

static int compare_folders(const void *ctx, uint32_t a, uint32_t b)
{
    const aka_lib_builder_t *builder = ctx;
    const aka_lib_row_t *rows = aka_lib_table_rows(&builder->folders);
    return aka_lib_path_compare(pool_at(builder, rows[a].text), pool_at(builder, rows[b].text));
}

typedef struct {
    keys_t keys;             // folded titles, by old track index
    const uint32_t *group;   // rank of the album or folder, by old track index
    const aka_lib_track_t *tracks;
} order_t;

// Group (album or folder), disc, track number, title; the file name settles a
// tie. A track without a disc number is on the first disc.
static int compare_tracks(const void *ctx, uint32_t a, uint32_t b)
{
    const order_t *order = ctx;
    const aka_lib_track_t *x = &order->tracks[a];
    const aka_lib_track_t *y = &order->tracks[b];
    if (order->group[a] != order->group[b]) {
        return order->group[a] < order->group[b] ? -1 : 1;
    }
    const int disc_x = x->disc > 0 ? x->disc : 1;
    const int disc_y = y->disc > 0 ? y->disc : 1;
    if (disc_x != disc_y) {
        return disc_x - disc_y;
    }
    if (x->track != y->track) {
        return x->track - y->track;
    }
    const int title = strcmp(key_at(&order->keys, order->keys.offsets[a]),
                             key_at(&order->keys, order->keys.offsets[b]));
    return title != 0 ? title
                      : strcmp(pool_at(order->keys.builder, x->file),
                               pool_at(order->keys.builder, y->file));
}

// ---- layout ----

typedef struct {
    aka_lib_track_t *tracks;
    aka_lib_album_t *albums;
    aka_lib_name_t *artists;
    aka_lib_name_t *genres;
    aka_lib_folder_t *folders;
    uint32_t *folder_order;
    char *pool;
} layout_t;

static layout_t layout_of(const aka_lib_header_t *h, uint8_t *image)
{
    layout_t out;
    uint8_t *at = image + sizeof(*h);
    out.tracks = (aka_lib_track_t *)at;
    at += (size_t)h->track_count * sizeof(*out.tracks);
    out.albums = (aka_lib_album_t *)at;
    at += (size_t)h->album_count * sizeof(*out.albums);
    out.artists = (aka_lib_name_t *)at;
    at += (size_t)h->artist_count * sizeof(*out.artists);
    out.genres = (aka_lib_name_t *)at;
    at += (size_t)h->genre_count * sizeof(*out.genres);
    out.folders = (aka_lib_folder_t *)at;
    at += (size_t)h->folder_count * sizeof(*out.folders);
    out.folder_order = (uint32_t *)at;
    at += (size_t)h->track_count * sizeof(*out.folder_order);
    out.pool = (char *)at;
    return out;
}

// Old index to new position, and back, for the four tables and the tracks.
typedef struct {
    uint32_t *artist_order, *artist_rank;
    uint32_t *album_order, *album_rank;
    uint32_t *genre_order, *genre_rank;
    uint32_t *folder_order, *folder_rank;
    uint32_t *track_order, *track_rank;
    uint32_t *group;   // scratch: a rank per old track
    uint32_t *scratch; // for the sort
    uint32_t *block;   // all of the above
} orders_t;

static bool orders_alloc(const aka_lib_header_t *h, orders_t *o)
{
    const size_t tables = (size_t)h->artist_count + h->album_count + h->genre_count
                          + h->folder_count;
    size_t largest = h->track_count;
    const size_t counts[] = {h->artist_count, h->album_count, h->genre_count, h->folder_count};
    for (size_t i = 0; i < sizeof(counts) / sizeof(counts[0]); i++) {
        largest = counts[i] > largest ? counts[i] : largest;
    }
    const size_t total = 2 * tables + 3 * (size_t)h->track_count + largest;
    uint32_t *at = aka_lib_alloc(total * sizeof(*at));
    if (at == NULL) {
        return false;
    }
    o->block = at;
    o->artist_order = at, at += h->artist_count;
    o->artist_rank = at, at += h->artist_count;
    o->album_order = at, at += h->album_count;
    o->album_rank = at, at += h->album_count;
    o->genre_order = at, at += h->genre_count;
    o->genre_rank = at, at += h->genre_count;
    o->folder_order = at, at += h->folder_count;
    o->folder_rank = at, at += h->folder_count;
    o->track_order = at, at += h->track_count;
    o->track_rank = at, at += h->track_count;
    o->group = at, at += h->track_count;
    o->scratch = at;
    return true;
}

static esp_err_t sort_tables(const aka_lib_builder_t *builder, const aka_lib_header_t *h,
                             orders_t *o)
{
    esp_err_t err = sort_table(builder, &builder->artists, true, false, o->artist_order,
                               o->artist_rank, o->scratch);
    if (err == ESP_OK) {
        err = sort_table(builder, &builder->albums, true, true, o->album_order,
                         o->album_rank, o->scratch);
    }
    if (err == ESP_OK) {
        err = sort_table(builder, &builder->genres, false, false, o->genre_order,
                         o->genre_rank, o->scratch);
    }
    if (err != ESP_OK) {
        return err;
    }
    for (uint32_t i = 0; i < h->folder_count; i++) {
        o->folder_order[i] = i;
    }
    aka_lib_sort(o->folder_order, h->folder_count, o->scratch, compare_folders, builder);
    for (uint32_t i = 0; i < h->folder_count; i++) {
        o->folder_rank[o->folder_order[i]] = i;
    }
    return ESP_OK;
}

// Writes the tracks in album order, then `folder_order`: their positions again,
// in folder order.
static esp_err_t sort_tracks(const aka_lib_builder_t *builder, const aka_lib_header_t *h,
                             orders_t *o, layout_t *out)
{
    const aka_lib_track_t *tracks = (const aka_lib_track_t *)builder->tracks.data;
    order_t order = {.keys = {.builder = builder}, .group = o->group, .tracks = tracks};
    order.keys.offsets = aka_lib_alloc((size_t)h->track_count * sizeof(uint32_t));
    bool ok = order.keys.offsets != NULL;
    for (uint32_t i = 0; ok && i < h->track_count; i++) {
        order.keys.offsets[i] = add_key(&order.keys, tracks[i].title);
        ok = order.keys.offsets[i] != UINT32_MAX;
        o->track_order[i] = i;
        o->group[i] = o->album_rank[tracks[i].album];
    }
    if (ok) {
        aka_lib_sort(o->track_order, h->track_count, o->scratch, compare_tracks, &order);
        for (uint32_t i = 0; i < h->track_count; i++) {
            const uint32_t old = o->track_order[i];
            aka_lib_track_t track = tracks[old];
            track.album = o->album_rank[track.album];
            track.artist = o->artist_rank[track.artist];
            track.genre = (uint16_t)o->genre_rank[track.genre];
            track.folder = o->folder_rank[track.folder];
            out->tracks[i] = track;
            o->track_rank[old] = i;
        }
        for (uint32_t i = 0; i < h->track_count; i++) {
            o->group[i] = o->folder_rank[tracks[i].folder];
            o->track_order[i] = i;
        }
        aka_lib_sort(o->track_order, h->track_count, o->scratch, compare_tracks, &order);
        for (uint32_t i = 0; i < h->track_count; i++) {
            out->folder_order[i] = o->track_rank[o->track_order[i]];
        }
    }
    keys_free(&order.keys);
    return ok ? ESP_OK : ESP_ERR_NO_MEM;
}

// The tracks right in each folder and, by way of the folder paths, below it.
static void count_folders(const aka_lib_header_t *h, layout_t *out)
{
    for (uint32_t i = 0; i < h->track_count; i++) {
        out->folders[out->tracks[i].folder].count++;
    }
    uint32_t first = 0;
    for (uint32_t i = 0; i < h->folder_count; i++) {
        aka_lib_folder_t *folder = &out->folders[i];
        folder->first = first;
        first += folder->count;
        // What is below a folder follows it, and starts with its path and '/'.
        const char *path = out->pool + folder->path;
        const size_t length = strlen(path);
        folder->total = folder->count;
        for (uint32_t j = i + 1; j < h->folder_count; j++) {
            const char *below = out->pool + out->folders[j].path;
            if (length > 0 && (strncmp(below, path, length) != 0 || below[length] != '/')) {
                break;
            }
            folder->total += out->folders[j].count;
        }
    }
}

static void fill_tables(const aka_lib_builder_t *builder, const aka_lib_header_t *h,
                        const orders_t *o, layout_t *out)
{
    const aka_lib_row_t *artists = aka_lib_table_rows(&builder->artists);
    const aka_lib_row_t *albums = aka_lib_table_rows(&builder->albums);
    const aka_lib_row_t *genres = aka_lib_table_rows(&builder->genres);
    const aka_lib_row_t *folders = aka_lib_table_rows(&builder->folders);
    for (uint32_t i = 0; i < h->artist_count; i++) {
        out->artists[i].name = artists[o->artist_order[i]].text;
    }
    for (uint32_t i = 0; i < h->album_count; i++) {
        out->albums[i].name = albums[o->album_order[i]].text;
        out->albums[i].artist = albums[o->album_order[i]].other;
    }
    for (uint32_t i = 0; i < h->genre_count; i++) {
        out->genres[i].name = genres[o->genre_order[i]].text;
    }
    for (uint32_t i = 0; i < h->folder_count; i++) {
        out->folders[i].path = folders[o->folder_order[i]].text;
    }
    for (uint32_t i = 0; i < h->track_count; i++) {
        const aka_lib_track_t *track = &out->tracks[i];
        out->artists[track->artist].count++;
        out->genres[track->genre].count++;
        aka_lib_album_t *album = &out->albums[track->album];
        if (album->count++ == 0) {
            album->first = i; // the tracks of an album are together
        }
    }
    count_folders(h, out);
}

esp_err_t aka_lib_builder_sections(const aka_lib_builder_t *builder,
                                   const aka_lib_header_t *header, uint8_t *image)
{
    orders_t orders = {0};
    if (!orders_alloc(header, &orders)) {
        return ESP_ERR_NO_MEM;
    }
    layout_t out = layout_of(header, image);
    if (header->pool_bytes > 0) {
        memcpy(out.pool, builder->pool.data, header->pool_bytes);
    }
    esp_err_t err = sort_tables(builder, header, &orders);
    if (err == ESP_OK) {
        err = sort_tracks(builder, header, &orders, &out);
    }
    if (err == ESP_OK) {
        fill_tables(builder, header, &orders, &out);
    }
    aka_lib_free(orders.block);
    return err;
}

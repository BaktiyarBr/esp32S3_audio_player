// Checks an index image, prepares it for search, and reads and writes the file.
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "aka_lib_priv.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_crc.h"

#define FILE_PATH_BYTES 128
// Card reads and writes go through a buffer the SD controller can reach itself;
// from or to PSRAM the driver moves one sector at a time.
#define IO_BYTES (16 * 1024)
// A file larger than this is no index of ours.
#define IMAGE_MAX_BYTES (2 * AKA_LIB_BUDGET_BYTES)

// ---- checking ----

// Points the arrays of `index` into its image. False if the header does not add
// up to the size of the image.
static bool map_image(aka_lib_index_t *index)
{
    const aka_lib_header_t *h = index->header;
    const uint32_t counts[] = {h->track_count, h->album_count, h->artist_count, h->genre_count,
                               h->folder_count};
    for (size_t i = 0; i < sizeof(counts) / sizeof(counts[0]); i++) {
        if (counts[i] > IMAGE_MAX_BYTES) {
            return false;
        }
    }
    const uint64_t arrays = (uint64_t)h->track_count * (sizeof(aka_lib_track_t) + 4)
                            + (uint64_t)h->album_count * sizeof(aka_lib_album_t)
                            + (uint64_t)h->artist_count * sizeof(aka_lib_name_t)
                            + (uint64_t)h->genre_count * sizeof(aka_lib_name_t)
                            + (uint64_t)h->folder_count * sizeof(aka_lib_folder_t);
    if (sizeof(*h) + arrays + h->pool_bytes != index->image_bytes) {
        return false;
    }
    const uint8_t *at = index->image + sizeof(*h);
    index->tracks = (const aka_lib_track_t *)at;
    at += (size_t)h->track_count * sizeof(*index->tracks);
    index->albums = (const aka_lib_album_t *)at;
    at += (size_t)h->album_count * sizeof(*index->albums);
    index->artists = (const aka_lib_name_t *)at;
    at += (size_t)h->artist_count * sizeof(*index->artists);
    index->genres = (const aka_lib_name_t *)at;
    at += (size_t)h->genre_count * sizeof(*index->genres);
    index->folders = (const aka_lib_folder_t *)at;
    at += (size_t)h->folder_count * sizeof(*index->folders);
    index->folder_order = (const uint32_t *)at;
    at += (size_t)h->track_count * sizeof(*index->folder_order);
    index->pool = (const char *)at;
    return true;
}

static bool in_pool(const aka_lib_index_t *index, uint32_t offset)
{
    return offset < index->header->pool_bytes;
}

static bool in_range(uint32_t first, uint32_t count, uint32_t limit)
{
    return first <= limit && count <= limit - first;
}

static bool tracks_are_sound(const aka_lib_index_t *index)
{
    const aka_lib_header_t *h = index->header;
    for (uint32_t i = 0; i < h->track_count; i++) {
        const aka_lib_track_t *t = &index->tracks[i];
        if (!in_pool(index, t->title) || !in_pool(index, t->file) || t->album >= h->album_count
            || t->artist >= h->artist_count || t->genre >= h->genre_count
            || t->folder >= h->folder_count || index->folder_order[i] >= h->track_count) {
            return false;
        }
    }
    return true;
}

static bool tables_are_sound(const aka_lib_index_t *index)
{
    const aka_lib_header_t *h = index->header;
    bool sound = true;
    for (uint32_t i = 0; i < h->album_count; i++) {
        const aka_lib_album_t *a = &index->albums[i];
        sound = sound && in_pool(index, a->name) && in_pool(index, a->artist)
                && in_range(a->first, a->count, h->track_count);
    }
    for (uint32_t i = 0; i < h->artist_count; i++) {
        sound = sound && in_pool(index, index->artists[i].name);
    }
    for (uint32_t i = 0; i < h->genre_count; i++) {
        sound = sound && in_pool(index, index->genres[i].name);
    }
    for (uint32_t i = 0; i < h->folder_count; i++) {
        const aka_lib_folder_t *f = &index->folders[i];
        sound = sound && in_pool(index, f->path) && in_range(f->first, f->count, h->track_count);
    }
    return sound;
}

// A CRC only says that the file is as it was written; this makes sure that
// nothing in it can lead a query outside the image.
static bool is_sound(aka_lib_index_t *index)
{
    return map_image(index)
           && (index->header->pool_bytes == 0 || index->pool[index->header->pool_bytes - 1] == '\0')
           && tables_are_sound(index) && tracks_are_sound(index);
}

static esp_err_t check(aka_lib_index_t *index)
{
    if (index->image_bytes < sizeof(aka_lib_header_t)) {
        return ESP_ERR_INVALID_CRC;
    }
    index->header = (const aka_lib_header_t *)index->image;
    if (index->header->magic != AKA_LIB_MAGIC) {
        return ESP_ERR_INVALID_CRC;
    }
    if (index->header->version != AKA_LIB_VERSION) {
        return ESP_ERR_INVALID_VERSION;
    }
    const size_t body = index->image_bytes - sizeof(aka_lib_header_t);
    if (index->header->total_bytes != index->image_bytes
        || esp_rom_crc32_le(0, index->image + sizeof(aka_lib_header_t), (uint32_t)body)
               != index->header->crc32
        || !is_sound(index)) {
        return ESP_ERR_INVALID_CRC;
    }
    return ESP_OK;
}

// ---- search data ----

// The room the search entries of all tracks take at most.
static size_t search_bound(const aka_lib_index_t *index)
{
    size_t bytes = 0;
    for (uint32_t i = 0; i < index->header->track_count; i++) {
        bytes += sizeof(aka_lib_search_t) + strlen(index->pool + index->tracks[i].title) + 1;
    }
    return bytes;
}

static esp_err_t make_search(aka_lib_index_t *index)
{
    const size_t bytes = search_bound(index);
    index->search = aka_lib_alloc(bytes);
    if (index->search == NULL) {
        return ESP_ERR_NO_MEM;
    }
    index->memory_bytes += bytes;
    uint8_t *at = index->search;
    for (uint32_t i = 0; i < index->header->track_count; i++) {
        const aka_lib_track_t *t = &index->tracks[i];
        char *title = (char *)at + sizeof(aka_lib_search_t);
        size_t length = aka_lib_fold(title, index->pool + t->title);
        // Titles from tags and file names are far shorter; an index from
        // elsewhere may hold anything.
        if (length > UINT16_MAX) {
            length = UINT16_MAX;
            title[length] = '\0';
        }
        const aka_lib_search_t entry = {
            .album = t->album, .artist = t->artist, .length = (uint16_t)length};
        memcpy(at, &entry, sizeof(entry));
        at = (uint8_t *)title + length + 1;
    }
    return ESP_OK;
}

static esp_err_t make_names(aka_lib_index_t *index)
{
    const uint32_t albums = index->header->album_count;
    const uint32_t artists = index->header->artist_count;
    size_t bytes = 0;
    for (uint32_t i = 0; i < albums; i++) {
        bytes += strlen(index->pool + index->albums[i].name) + 1;
    }
    for (uint32_t i = 0; i < artists; i++) {
        bytes += strlen(index->pool + index->artists[i].name) + 1;
    }
    index->folded = aka_lib_alloc(bytes);
    index->album_folded = aka_lib_alloc((size_t)albums * sizeof(uint32_t));
    index->artist_folded = aka_lib_alloc((size_t)artists * sizeof(uint32_t));
    if (index->folded == NULL || index->album_folded == NULL || index->artist_folded == NULL) {
        return ESP_ERR_NO_MEM;
    }
    index->memory_bytes += bytes + (size_t)(albums + artists) * sizeof(uint32_t);
    uint32_t used = 0;
    for (uint32_t i = 0; i < albums; i++) {
        index->album_folded[i] = used;
        used += (uint32_t)aka_lib_fold(index->folded + used, index->pool + index->albums[i].name)
                + 1;
    }
    for (uint32_t i = 0; i < artists; i++) {
        index->artist_folded[i] = used;
        used += (uint32_t)aka_lib_fold(index->folded + used, index->pool + index->artists[i].name)
                + 1;
    }
    return ESP_OK;
}

esp_err_t aka_lib_index_open(uint8_t *image, size_t bytes, aka_lib_index_t **out)
{
    *out = NULL;
    aka_lib_index_t *index = aka_lib_alloc(sizeof(*index));
    if (index == NULL) {
        aka_lib_free(image);
        return ESP_ERR_NO_MEM;
    }
    *index = (aka_lib_index_t){
        .image = image, .image_bytes = bytes, .memory_bytes = sizeof(*index) + bytes};
    esp_err_t err = check(index);
    if (err == ESP_OK) {
        err = make_search(index);
    }
    if (err == ESP_OK) {
        err = make_names(index);
    }
    if (err == ESP_OK) {
        err = aka_lib_make_letters(index);
    }
    if (err != ESP_OK) {
        aka_lib_index_free(index);
        return err;
    }
    *out = index;
    return ESP_OK;
}

void aka_lib_index_free(aka_lib_index_t *index)
{
    if (index == NULL) {
        return;
    }
    aka_lib_free(index->image);
    aka_lib_free(index->search);
    aka_lib_free(index->folded);
    aka_lib_free(index->album_folded);
    aka_lib_free(index->artist_folded);
    aka_lib_vec_free(&index->artist_letters);
    aka_lib_vec_free(&index->album_letters);
    aka_lib_vec_free(&index->genre_letters);
    aka_lib_free(index);
}

// ---- the file ----

static uint8_t *io_buffer(void)
{
    return heap_caps_malloc(IO_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
}

static bool read_all(int fd, uint8_t *out, size_t bytes, uint8_t *buffer)
{
    size_t done = 0;
    while (done < bytes) {
        const size_t want = bytes - done < IO_BYTES ? bytes - done : IO_BYTES;
        const ssize_t count = read(fd, buffer, want);
        if (count <= 0) {
            return false;
        }
        memcpy(out + done, buffer, (size_t)count);
        done += (size_t)count;
    }
    return true;
}

static esp_err_t read_image(int fd, uint8_t **image, size_t *bytes)
{
    struct stat info;
    if (fstat(fd, &info) != 0) {
        return ESP_FAIL;
    }
    if (info.st_size < (off_t)sizeof(aka_lib_header_t) || info.st_size > (off_t)IMAGE_MAX_BYTES) {
        return ESP_ERR_INVALID_CRC;
    }
    uint8_t *data = aka_lib_alloc((size_t)info.st_size);
    uint8_t *buffer = io_buffer();
    esp_err_t err = data == NULL || buffer == NULL ? ESP_ERR_NO_MEM : ESP_OK;
    if (err == ESP_OK && !read_all(fd, data, (size_t)info.st_size, buffer)) {
        ESP_LOGE(AKA_LIB_TAG, "index read errno=%d", errno);
        err = ESP_FAIL;
    }
    heap_caps_free(buffer);
    if (err != ESP_OK) {
        aka_lib_free(data);
        return err;
    }
    *image = data;
    *bytes = (size_t)info.st_size;
    return ESP_OK;
}

esp_err_t aka_lib_index_read(const char *path, aka_lib_index_t **out)
{
    *out = NULL;
    const int fd = open(path, O_RDONLY);
    if (fd < 0) {
        return errno == ENOENT ? ESP_ERR_NOT_FOUND : ESP_FAIL;
    }
    uint8_t *image = NULL;
    size_t bytes = 0;
    const esp_err_t err = read_image(fd, &image, &bytes);
    close(fd);
    return err == ESP_OK ? aka_lib_index_open(image, bytes, out) : err;
}

static bool write_all(int fd, const uint8_t *data, size_t bytes, uint8_t *buffer)
{
    size_t done = 0;
    while (done < bytes) {
        const size_t want = bytes - done < IO_BYTES ? bytes - done : IO_BYTES;
        memcpy(buffer, data + done, want);
        const ssize_t count = write(fd, buffer, want);
        if (count <= 0) {
            return false;
        }
        done += (size_t)count;
    }
    return true;
}

static bool write_file(const char *path, const uint8_t *data, size_t bytes)
{
    uint8_t *buffer = io_buffer();
    if (buffer == NULL) {
        return false;
    }
    const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    bool ok = fd >= 0 && write_all(fd, data, bytes, buffer) && fsync(fd) == 0;
    if (fd >= 0 && close(fd) != 0) {
        ok = false;
    }
    heap_caps_free(buffer);
    return ok;
}

esp_err_t aka_lib_index_write(const char *root, const uint8_t *image, size_t bytes)
{
    char folder[FILE_PATH_BYTES];
    char temp[FILE_PATH_BYTES];
    char final[FILE_PATH_BYTES];
    if (!aka_lib_join(folder, sizeof(folder), root, AKA_LIB_DIR_NAME)
        || !aka_lib_join(temp, sizeof(temp), root, AKA_LIB_TEMP_NAME)
        || !aka_lib_join(final, sizeof(final), root, AKA_LIB_INDEX_NAME)) {
        return ESP_FAIL;
    }
    if (mkdir(folder, 0755) != 0 && errno != EEXIST) {
        ESP_LOGE(AKA_LIB_TAG, "mkdir errno=%d", errno);
        return ESP_FAIL;
    }
    // FAT cannot rename over a file, so the old index goes first: a power cut in
    // between leaves no index, which means a rescan, never a partial one.
    const bool ok = write_file(temp, image, bytes) && (unlink(final) == 0 || errno == ENOENT)
                    && rename(temp, final) == 0;
    if (!ok) {
        ESP_LOGE(AKA_LIB_TAG, "index write errno=%d", errno);
        (void)unlink(temp); // fails too if the card is gone; the next scan reuses it
        return ESP_FAIL;
    }
    return ESP_OK;
}

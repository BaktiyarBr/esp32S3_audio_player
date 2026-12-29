// Plain C, tested on the host.
#include <string.h>

#include "aka_vbs_ebml.h"
#include "aka_vbs_priv.h"

#define ID_BYTES_MAX 4
#define NUMBER_BYTES_MAX 8

esp_err_t aka_vbs_ebml_bytes(aka_src_t *src, void *buffer, size_t len)
{
    size_t got = 0;
    const esp_err_t err = aka_src_read_full(src, buffer, len, &got);
    if (err != ESP_OK) {
        return err;
    }
    return got == len ? ESP_OK : ESP_ERR_INVALID_SIZE;
}

// The number of bytes the first one announces; 0 if it is none.
static unsigned length_of(uint8_t first)
{
    for (unsigned length = 1; length <= NUMBER_BYTES_MAX; length++) {
        if ((first & (0x100 >> length)) != 0) {
            return length;
        }
    }
    return 0;
}

// The bytes behind the first, added to `value`.
static esp_err_t rest_of(aka_src_t *src, unsigned count, uint64_t *value)
{
    uint8_t bytes[NUMBER_BYTES_MAX];
    const esp_err_t err = aka_vbs_ebml_bytes(src, bytes, count);
    for (unsigned i = 0; err == ESP_OK && i < count; i++) {
        *value = *value << 8 | bytes[i];
    }
    return err;
}

esp_err_t aka_vbs_ebml_number(aka_src_t *src, uint64_t *value, unsigned *length)
{
    uint8_t first = 0;
    esp_err_t err = aka_vbs_ebml_bytes(src, &first, 1);
    if (err != ESP_OK) {
        return err;
    }
    *length = length_of(first);
    if (*length == 0) {
        return ESP_FAIL;
    }
    *value = first & (0xffu >> *length);
    return rest_of(src, *length - 1, value);
}

esp_err_t aka_vbs_ebml_next(aka_src_t *src, aka_vbs_element_t *element)
{
    uint8_t first = 0;
    size_t got = 0;
    esp_err_t err = aka_src_read_full(src, &first, 1, &got);
    if (err != ESP_OK) {
        return err;
    }
    if (got == 0) {
        return ESP_ERR_NOT_FOUND;
    }
    const unsigned id_bytes = length_of(first);
    if (id_bytes == 0 || id_bytes > ID_BYTES_MAX) {
        return ESP_FAIL;
    }
    uint64_t id = first; // an id keeps its marker
    err = rest_of(src, id_bytes - 1, &id);
    if (err != ESP_OK) {
        return err;
    }
    uint64_t size = 0;
    unsigned size_bytes = 0;
    err = aka_vbs_ebml_number(src, &size, &size_bytes);
    if (err != ESP_OK) {
        return err;
    }
    const bool unknown = size == (UINT64_MAX >> (64 - 7 * size_bytes));
    element->id = (uint32_t)id;
    element->data = src->tell(src);
    element->end = unknown ? AKA_VBS_EBML_UNKNOWN : element->data + size;
    return ESP_OK;
}

esp_err_t aka_vbs_ebml_child(aka_src_t *src, uint64_t end, aka_vbs_element_t *element)
{
    const esp_err_t err = aka_vbs_ebml_next(src, element);
    if (err != ESP_OK) {
        return err == ESP_ERR_NOT_FOUND ? ESP_ERR_INVALID_SIZE : err;
    }
    if (element->data > end || element->end > end) { // UNKNOWN is above every end
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t aka_vbs_ebml_skip_to(aka_src_t *src, uint64_t offset)
{
    const int64_t size = src->size(src);
    if (size >= 0 && offset > (uint64_t)size) {
        return ESP_ERR_INVALID_SIZE;
    }
    return aka_src_seek_to(src, offset);
}

esp_err_t aka_vbs_ebml_uint(aka_src_t *src, const aka_vbs_element_t *element, uint64_t *value)
{
    if (element->end == AKA_VBS_EBML_UNKNOWN || element->end - element->data > sizeof(*value)) {
        return ESP_FAIL;
    }
    *value = 0;
    return rest_of(src, (unsigned)(element->end - element->data), value);
}

esp_err_t aka_vbs_ebml_int(aka_src_t *src, const aka_vbs_element_t *element, int64_t *value)
{
    uint64_t bits = 0;
    const esp_err_t err = aka_vbs_ebml_uint(src, element, &bits);
    if (err != ESP_OK) {
        return err;
    }
    const unsigned bytes = (unsigned)(element->end - element->data);
    if (bytes > 0 && bytes < sizeof(bits) && (bits >> (8 * bytes - 1)) != 0) {
        bits |= UINT64_MAX << (8 * bytes); // sign extension
    }
    *value = (int64_t)bits;
    return ESP_OK;
}

esp_err_t aka_vbs_ebml_float(aka_src_t *src, const aka_vbs_element_t *element, double *value)
{
    uint64_t bits = 0;
    const esp_err_t err = aka_vbs_ebml_uint(src, element, &bits);
    if (err != ESP_OK) {
        return err;
    }
    if (element->end - element->data == sizeof(float)) {
        const uint32_t narrow = (uint32_t)bits;
        float number = 0;
        memcpy(&number, &narrow, sizeof(number));
        *value = number;
    } else {
        memcpy(value, &bits, sizeof(*value));
    }
    return ESP_OK;
}

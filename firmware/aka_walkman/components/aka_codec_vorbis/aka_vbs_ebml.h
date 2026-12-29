// Reading EBML, the framing of Matroska: elements of an id, a size and a body.
// Errors: ESP_ERR_INVALID_SIZE where the source ends early, ESP_FAIL for bytes
// that are no element and for a failed read.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "aka_src.h"
#include "esp_err.h"

#define AKA_VBS_EBML_UNKNOWN UINT64_MAX // a size or an end that is not given

typedef struct {
    uint32_t id;
    uint64_t data; // where the body starts
    uint64_t end;  // behind it, or AKA_VBS_EBML_UNKNOWN
} aka_vbs_element_t;

// The element at the source's position. ESP_ERR_NOT_FOUND at the very end.
esp_err_t aka_vbs_ebml_next(aka_src_t *src, aka_vbs_element_t *element);

// The element inside a body that ends at `end`; it must not reach further.
esp_err_t aka_vbs_ebml_child(aka_src_t *src, uint64_t end, aka_vbs_element_t *element);

// To a position, which must not lie behind the end of the source.
esp_err_t aka_vbs_ebml_skip_to(aka_src_t *src, uint64_t offset);

// A variable-length number without its length marker, and its length.
esp_err_t aka_vbs_ebml_number(aka_src_t *src, uint64_t *value, unsigned *length);

esp_err_t aka_vbs_ebml_bytes(aka_src_t *src, void *buffer, size_t len);
// The body of an integer or float element, read from its start.
esp_err_t aka_vbs_ebml_uint(aka_src_t *src, const aka_vbs_element_t *element, uint64_t *value);
esp_err_t aka_vbs_ebml_int(aka_src_t *src, const aka_vbs_element_t *element, int64_t *value);
esp_err_t aka_vbs_ebml_float(aka_src_t *src, const aka_vbs_element_t *element, double *value);

// A JPEG decoder that produces the brightness only, which is all a 1-bit
// thumbnail needs: baseline and progressive, 8-bit, gray or YCbCr. Plain C,
// tested on the host.
//
// A baseline picture goes into the thumbnail block by block. A progressive one
// first collects the luma coefficients, two bytes a pixel, in PSRAM.
#include <stdlib.h>
#include <string.h>

#include "aka_jpeg_priv.h"
#include "esp_heap_caps.h"

#define SOI 0xd8
#define EOI 0xd9
#define SOF0 0xc0
#define SOF1 0xc1
#define SOF2 0xc2
#define DHT 0xc4
#define DQT 0xdb
#define DRI 0xdd
#define SOS 0xda
#define APP14 0xee

#define SCANS_MAX 200
// The thumbnail is averaged from at least this many pixels on the long side.
#define SCALED_LONG_SIDE_MIN 64

const uint8_t aka_jpeg_zigzag[64] = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6,  7,  14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
};

// ---- Header segments ----

// The payload length of the segment that starts here, or -1.
static int segment_length(aka_jpeg_t *jpeg)
{
    const int high = aka_bits_byte(&jpeg->bits);
    const int low = aka_bits_byte(&jpeg->bits);
    if (high < 0 || low < 0 || (high << 8 | low) < 2) {
        return -1;
    }
    return (high << 8 | low) - 2;
}

static bool read_bytes(aka_jpeg_t *jpeg, uint8_t *out, int len)
{
    for (int i = 0; i < len; i++) {
        const int c = aka_bits_byte(&jpeg->bits);
        if (c < 0) {
            return false;
        }
        if (out != NULL) {
            out[i] = (uint8_t)c;
        }
    }
    return true;
}

static bool read_quant(aka_jpeg_t *jpeg, int length)
{
    while (length > 0) {
        uint8_t head = 0;
        uint8_t values[128];
        if (!read_bytes(jpeg, &head, 1) || (head >> 4) > 1 || (head & 15) >= AKA_JPEG_TABLES) {
            return false;
        }
        const int bytes = (head >> 4) == 1 ? 128 : 64;
        length -= 1 + bytes;
        if (length < 0 || !read_bytes(jpeg, values, bytes)) {
            return false;
        }
        for (int i = 0; i < 64; i++) {
            jpeg->quant[head & 15][aka_jpeg_zigzag[i]] =
                bytes == 128 ? (uint16_t)(values[2 * i] << 8 | values[2 * i + 1]) : values[i];
        }
    }
    return true;
}

static bool read_huffman(aka_jpeg_t *jpeg, int length)
{
    while (length > 0) {
        uint8_t head = 0;
        uint8_t counts[16];
        uint8_t symbols[256];
        if (!read_bytes(jpeg, &head, 1) || !read_bytes(jpeg, counts, sizeof(counts))
            || (head >> 4) > 1 || (head & 15) >= AKA_JPEG_TABLES) {
            return false;
        }
        int total = 0;
        for (int i = 0; i < 16; i++) {
            total += counts[i];
        }
        length -= 17 + total;
        if (length < 0 || total > 256 || !read_bytes(jpeg, symbols, total)) {
            return false;
        }
        const bool is_ac = (head >> 4) == 1;
        aka_huff_t *table = is_ac ? &jpeg->ac[head & 15] : &jpeg->dc[head & 15];
        if (!aka_huff_build(table, counts, symbols, total)) {
            return false;
        }
        (is_ac ? jpeg->ac_defined : jpeg->dc_defined)[head & 15] = true;
    }
    return true;
}

static bool read_restart_interval(aka_jpeg_t *jpeg, int length)
{
    uint8_t value[2];
    if (length != 2 || !read_bytes(jpeg, value, 2)) {
        return false;
    }
    jpeg->restart_interval = (uint32_t)value[0] << 8 | value[1];
    return true;
}

// Adobe's marker: transform 0 with three components means they are R, G, B.
static bool read_adobe(aka_jpeg_t *jpeg, int length)
{
    uint8_t data[12];
    if (length < (int)sizeof(data)) {
        return read_bytes(jpeg, NULL, length);
    }
    if (!read_bytes(jpeg, data, sizeof(data))) {
        return false;
    }
    jpeg->rgb = memcmp(data, "Adobe", 5) == 0 && data[11] == 0;
    return read_bytes(jpeg, NULL, length - (int)sizeof(data));
}

static void choose_scale(aka_jpeg_t *jpeg)
{
    const uint32_t longer = jpeg->width > jpeg->height ? jpeg->width : jpeg->height;
    const uint32_t shorter = jpeg->width > jpeg->height ? jpeg->height : jpeg->width;
    uint32_t scale = 8;
    while (scale > 1 && (aka_jpeg_divide_up(longer, scale) < SCALED_LONG_SIDE_MIN || shorter < scale)) {
        scale /= 2;
    }
    jpeg->block_size = (int)(8 / scale);
    jpeg->out_width = aka_jpeg_divide_up(jpeg->width, scale);
    jpeg->out_height = aka_jpeg_divide_up(jpeg->height, scale);
}

static bool read_components(aka_jpeg_t *jpeg, int count)
{
    uint32_t h_max = 1;
    uint32_t v_max = 1;
    for (int i = 0; i < count; i++) {
        uint8_t data[3];
        if (!read_bytes(jpeg, data, sizeof(data))) {
            return false;
        }
        aka_jpeg_component_t *component = &jpeg->component[i];
        *component = (aka_jpeg_component_t){.id = data[0], .h = data[1] >> 4, .v = data[1] & 15,
                                   .quant = data[2]};
        if (component->h < 1 || component->h > 4 || component->v < 1 || component->v > 4
            || component->quant >= AKA_JPEG_TABLES) {
            return false;
        }
        h_max = component->h > h_max ? component->h : h_max;
        v_max = component->v > v_max ? component->v : v_max;
    }
    jpeg->mcus_x = aka_jpeg_divide_up(jpeg->width, 8 * h_max);
    jpeg->mcus_y = aka_jpeg_divide_up(jpeg->height, 8 * v_max);
    // The luma, the first component, must be at full resolution.
    return jpeg->component[0].h == h_max && jpeg->component[0].v == v_max;
}

static aka_image_result_t read_frame(aka_jpeg_t *jpeg, int length, bool progressive)
{
    uint8_t head[6];
    if (jpeg->count != 0 || length < 6 || !read_bytes(jpeg, head, sizeof(head))) {
        return AKA_IMAGE_BAD;
    }
    jpeg->progressive = progressive;
    jpeg->height = (uint32_t)head[1] << 8 | head[2];
    jpeg->width = (uint32_t)head[3] << 8 | head[4];
    const int count = head[5];
    if (head[0] != 8 || jpeg->width == 0 || jpeg->height == 0) {
        return AKA_IMAGE_BAD;
    }
    const uint32_t limit = progressive ? AKA_JPEG_PROGRESSIVE_MAX_SIDE : AKA_JPEG_MAX_SIDE;
    if (jpeg->width > limit || jpeg->height > limit) {
        return AKA_IMAGE_TOO_LARGE;
    }
    if ((count != 1 && count != AKA_JPEG_COMPONENTS_MAX) || length != 6 + 3 * count
        || !read_components(jpeg, count)) {
        return AKA_IMAGE_BAD;
    }
    jpeg->count = count;
    choose_scale(jpeg);
    aka_thumb_init(jpeg->thumb, jpeg->out_width, jpeg->out_height);
    return AKA_IMAGE_OK;
}

static bool read_scan_components(aka_jpeg_t *jpeg, int count)
{
    for (int i = 0; i < count; i++) {
        uint8_t data[2];
        if (!read_bytes(jpeg, data, sizeof(data))) {
            return false;
        }
        aka_jpeg_component_t *component = NULL;
        for (int c = 0; c < jpeg->count; c++) {
            if (jpeg->component[c].id == data[0]) {
                component = &jpeg->component[c];
            }
        }
        if (component == NULL || (data[1] >> 4) >= AKA_JPEG_TABLES || (data[1] & 15) >= AKA_JPEG_TABLES) {
            return false;
        }
        component->dc_table = data[1] >> 4;
        component->ac_table = data[1] & 15;
        component->dc_previous = 0;
        jpeg->scan[i] = component;
    }
    jpeg->scan_count = count;
    return true;
}

static bool read_scan_header(aka_jpeg_t *jpeg, int length)
{
    uint8_t count = 0;
    uint8_t tail[3];
    if (jpeg->count == 0 || !read_bytes(jpeg, &count, 1) || count < 1 || count > jpeg->count
        || length != 4 + 2 * count || !read_scan_components(jpeg, count)
        || !read_bytes(jpeg, tail, sizeof(tail))) {
        return false;
    }
    jpeg->ss = tail[0];
    jpeg->se = tail[1];
    jpeg->ah = tail[2] >> 4;
    jpeg->al = tail[2] & 15;
    if (!jpeg->progressive) {
        return true;
    }
    // DC and AC come in separate scans, and an AC scan has one component.
    const bool dc = jpeg->ss == 0 && jpeg->se == 0;
    const bool ac = jpeg->ss >= 1 && jpeg->se >= jpeg->ss && jpeg->se <= 63 && count == 1;
    return (dc || ac) && jpeg->al <= 13;
}

static bool scan_tables_defined(const aka_jpeg_t *jpeg)
{
    const bool needs_dc = !jpeg->progressive || (jpeg->ss == 0 && jpeg->ah == 0);
    const bool needs_ac = !jpeg->progressive || jpeg->ss > 0;
    for (int i = 0; i < jpeg->scan_count; i++) {
        if ((needs_dc && !jpeg->dc_defined[jpeg->scan[i]->dc_table])
            || (needs_ac && !jpeg->ac_defined[jpeg->scan[i]->ac_table])) {
            return false;
        }
    }
    return true;
}

static aka_image_result_t alloc_coefficients(aka_jpeg_t *jpeg)
{
    if (!jpeg->progressive || jpeg->coefficients != NULL) {
        return AKA_IMAGE_OK;
    }
    jpeg->blocks_x = jpeg->mcus_x * jpeg->component[0].h;
    jpeg->blocks_y = jpeg->mcus_y * jpeg->component[0].v;
    const size_t bytes = (size_t)jpeg->blocks_x * jpeg->blocks_y * 64 * sizeof(int16_t);
    jpeg->coefficients = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM);
    if (jpeg->coefficients == NULL) {
        return AKA_IMAGE_TOO_LARGE;
    }
    memset(jpeg->coefficients, 0, bytes);
    return AKA_IMAGE_OK;
}

static aka_image_result_t read_scan(aka_jpeg_t *jpeg, int length)
{
    if (!read_scan_header(jpeg, length)) {
        return AKA_IMAGE_BAD;
    }
    bool has_luma = false;
    for (int i = 0; i < jpeg->scan_count; i++) {
        has_luma = has_luma || jpeg->scan[i] == &jpeg->component[0];
    }
    if (!has_luma) {
        return AKA_IMAGE_OK; // chroma only: the next marker is found past it
    }
    const aka_image_result_t result = alloc_coefficients(jpeg);
    if (result != AKA_IMAGE_OK) {
        return result;
    }
    if (!scan_tables_defined(jpeg) || !aka_jpeg_scan_decode(jpeg)) {
        return AKA_IMAGE_BAD;
    }
    jpeg->decoded = true;
    return AKA_IMAGE_OK;
}

static void put_coefficients(aka_jpeg_t *jpeg)
{
    const uint32_t across = aka_jpeg_divide_up(jpeg->width, 8);
    const uint32_t down = aka_jpeg_divide_up(jpeg->height, 8);
    for (uint32_t y = 0; y < down; y++) {
        for (uint32_t x = 0; x < across; x++) {
            aka_jpeg_put_block(jpeg, jpeg->coefficients + ((size_t)y * jpeg->blocks_x + x) * 64, x, y);
        }
    }
}

// One marker segment. Sets *end after the last.
static aka_image_result_t read_segment(aka_jpeg_t *jpeg, int marker, bool *end)
{
    if (marker == EOI || marker < 0) {
        *end = true;
        return AKA_IMAGE_OK;
    }
    if (marker >= 0xd0 && marker <= 0xd8) {
        return AKA_IMAGE_OK; // markers without a payload, left over from a scan
    }
    const int length = segment_length(jpeg);
    if (length < 0) {
        return AKA_IMAGE_BAD;
    }
    bool good = true;
    switch (marker) {
    case SOF0:
    case SOF1:
        return read_frame(jpeg, length, false);
    case SOF2:
        return read_frame(jpeg, length, true);
    case SOS:
        return read_scan(jpeg, length);
    case DQT:
        good = read_quant(jpeg, length);
        break;
    case DHT:
        good = read_huffman(jpeg, length);
        break;
    case DRI:
        good = read_restart_interval(jpeg, length);
        break;
    case APP14:
        good = read_adobe(jpeg, length);
        break;
    default:
        // The other frame types (lossless, arithmetic, ...) are not decoded.
        good = !(marker > SOF2 && marker <= 0xcf) && read_bytes(jpeg, NULL, length);
        break;
    }
    return good ? AKA_IMAGE_OK : AKA_IMAGE_BAD;
}

static aka_image_result_t decode(aka_jpeg_t *jpeg)
{
    if (aka_bits_byte(&jpeg->bits) != 0xff || aka_bits_byte(&jpeg->bits) != SOI) {
        return AKA_IMAGE_BAD;
    }
    bool end = false;
    int scans = 0;
    while (!end && scans <= SCANS_MAX) {
        const int marker = aka_bits_marker(&jpeg->bits);
        scans += marker == SOS ? 1 : 0;
        const aka_image_result_t result = read_segment(jpeg, marker, &end);
        if (result != AKA_IMAGE_OK) {
            return result;
        }
    }
    if (!jpeg->decoded || (jpeg->rgb && jpeg->count == AKA_JPEG_COMPONENTS_MAX)) {
        return AKA_IMAGE_BAD;
    }
    if (jpeg->progressive) {
        put_coefficients(jpeg);
    }
    return AKA_IMAGE_OK;
}

aka_image_result_t aka_jpeg_decode(aka_stream_t *stream, aka_thumb_t *thumb)
{
    // The Huffman tables are read for every few pixels; keep them internal.
    aka_jpeg_t *jpeg = heap_caps_malloc(sizeof(*jpeg), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (jpeg == NULL) {
        jpeg = heap_caps_malloc(sizeof(*jpeg), MALLOC_CAP_SPIRAM);
    }
    if (jpeg == NULL) {
        return AKA_IMAGE_TOO_LARGE;
    }
    memset(jpeg, 0, sizeof(*jpeg));
    jpeg->bits.stream = stream;
    jpeg->thumb = thumb;
    const aka_image_result_t result = decode(jpeg);
    heap_caps_free(jpeg->coefficients);
    heap_caps_free(jpeg);
    return result;
}

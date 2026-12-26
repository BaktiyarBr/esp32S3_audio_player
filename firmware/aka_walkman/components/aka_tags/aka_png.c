// A PNG decoder that produces brightness, line by line into the thumbnail.
// Every color type, bit depth and Adam7; transparency shows white. Plain C,
// tested on the host.
#include <stdlib.h>
#include <string.h>

#include "aka_image.h"
#include "aka_inflate.h"
#include "esp_heap_caps.h"

#define GRAY 0
#define RGB 2
#define PALETTE 3
#define GRAY_ALPHA 4
#define RGB_ALPHA 6
#define IHDR_BYTES 13
#define PALETTE_MAX 256
#define OPAQUE 255

typedef struct {
    aka_stream_t *stream;
    aka_thumb_t *thumb;
    uint32_t width;
    uint32_t height;
    int depth;
    int color;
    bool interlaced;
    int palette_count;
    uint8_t palette[PALETTE_MAX * 3];
    uint8_t alpha[PALETTE_MAX];
    uint8_t gray[PALETTE_MAX]; // of each palette entry, over white
    bool has_key;              // one color of a gray or RGB picture is transparent
    uint16_t key[3];
    uint32_t idat_left; // of the current IDAT chunk
    bool idat_ended;
} png_t;

typedef struct {
    uint8_t x;
    uint8_t y;
    uint8_t step_x;
    uint8_t step_y;
} pass_t;

static const pass_t whole[] = {{0, 0, 1, 1}};
static const pass_t adam7[] = {{0, 0, 8, 8}, {4, 0, 8, 8}, {0, 4, 4, 8}, {2, 0, 4, 4},
                               {0, 2, 2, 4}, {1, 0, 2, 2}, {0, 1, 1, 2}};

// ---- Chunks ----

static bool chunk_header(png_t *png, uint32_t *length, char type[4])
{
    uint8_t header[8];
    if (!aka_stream_exact(png->stream, header, sizeof(header))) {
        return false;
    }
    *length = aka_be32(header);
    memcpy(type, header + 4, 4);
    return *length <= INT32_MAX;
}

static bool read_header(png_t *png)
{
    uint8_t signature[8];
    uint8_t data[IHDR_BYTES];
    uint32_t length = 0;
    char type[4];
    if (!aka_stream_exact(png->stream, signature, sizeof(signature))
        || memcmp(signature, "\x89PNG\r\n\x1a\n", sizeof(signature)) != 0
        || !chunk_header(png, &length, type) || length != IHDR_BYTES
        || memcmp(type, "IHDR", 4) != 0 || !aka_stream_exact(png->stream, data, sizeof(data))
        || !aka_stream_skip(png->stream, 4)) {
        return false;
    }
    png->width = aka_be32(data);
    png->height = aka_be32(data + 4);
    png->depth = data[8];
    png->color = data[9];
    png->interlaced = data[12] == 1;
    return data[10] == 0 && data[11] == 0 && data[12] <= 1 && png->width > 0 && png->height > 0;
}

static bool depth_allowed(int color, int depth)
{
    const bool small = depth == 1 || depth == 2 || depth == 4;
    switch (color) {
    case GRAY: return small || depth == 8 || depth == 16;
    case PALETTE: return small || depth == 8;
    case RGB:
    case GRAY_ALPHA:
    case RGB_ALPHA: return depth == 8 || depth == 16;
    default: return false;
    }
}

static bool read_palette(png_t *png, uint32_t length)
{
    if (length % 3 != 0 || length > sizeof(png->palette)) {
        return false;
    }
    png->palette_count = (int)(length / 3);
    return aka_stream_exact(png->stream, png->palette, length);
}

static bool read_transparency(png_t *png, uint32_t length)
{
    if (png->color == PALETTE && length <= PALETTE_MAX) {
        return aka_stream_exact(png->stream, png->alpha, length);
    }
    const uint32_t samples = png->color == RGB ? 3 : 1;
    if ((png->color != GRAY && png->color != RGB) || length != 2 * samples) {
        return aka_stream_skip(png->stream, length);
    }
    for (uint32_t i = 0; i < samples; i++) {
        uint8_t value[2];
        if (!aka_stream_exact(png->stream, value, sizeof(value))) {
            return false;
        }
        png->key[i] = (uint16_t)(value[0] << 8 | value[1]);
    }
    png->has_key = true;
    return true;
}

// Everything before the first IDAT, and leaves the stream inside it.
static bool find_data(png_t *png)
{
    for (;;) {
        uint32_t length = 0;
        char type[4];
        if (!chunk_header(png, &length, type)) {
            return false;
        }
        if (memcmp(type, "IDAT", 4) == 0) {
            png->idat_left = length;
            return png->color != PALETTE || png->palette_count > 0;
        }
        const bool read = memcmp(type, "PLTE", 4) == 0   ? read_palette(png, length)
                          : memcmp(type, "tRNS", 4) == 0 ? read_transparency(png, length)
                                                         : aka_stream_skip(png->stream, length);
        if (!read || !aka_stream_skip(png->stream, 4)) { // the CRC
            return false;
        }
    }
}

// The compressed data, which may be spread over several IDAT chunks.
static size_t idat_input(void *context, uint8_t *buffer, size_t size)
{
    png_t *png = context;
    while (png->idat_left == 0) {
        uint32_t length = 0;
        char type[4];
        if (png->idat_ended || !aka_stream_skip(png->stream, 4)
            || !chunk_header(png, &length, type) || memcmp(type, "IDAT", 4) != 0) {
            png->idat_ended = true;
            return 0;
        }
        png->idat_left = length;
    }
    const size_t want = size < png->idat_left ? size : png->idat_left;
    const size_t got = aka_stream_read(png->stream, buffer, want);
    png->idat_left -= (uint32_t)got;
    return got;
}

// ---- Pixels ----

// The same weights as libjpeg's RGB to gray.
static uint8_t luma(uint32_t r, uint32_t g, uint32_t b)
{
    return (uint8_t)((19595 * r + 38470 * g + 7471 * b + 32768) >> 16);
}

static uint8_t over_white(uint32_t gray, uint32_t alpha)
{
    return (uint8_t)((gray * alpha + OPAQUE * (OPAQUE - alpha) + 127) / OPAQUE);
}

static void prepare_palette(png_t *png)
{
    for (int i = 0; i < PALETTE_MAX; i++) {
        const uint8_t *entry = png->palette + 3 * i;
        png->gray[i] = over_white(luma(entry[0], entry[1], entry[2]), png->alpha[i]);
    }
}

// Sample `index` of an unfiltered line.
static uint32_t sample(const png_t *png, const uint8_t *line, uint32_t index)
{
    if (png->depth == 8) {
        return line[index];
    }
    if (png->depth == 16) {
        return (uint32_t)line[2 * index] << 8 | line[2 * index + 1];
    }
    const uint32_t bit = index * (uint32_t)png->depth;
    return (line[bit / 8] >> (8 - (uint32_t)png->depth - bit % 8)) & ((1u << png->depth) - 1);
}

// A sample as 0..255.
static uint32_t to_byte(const png_t *png, uint32_t value)
{
    return png->depth == 16 ? value >> 8 : value * OPAQUE / ((1u << png->depth) - 1);
}

static uint8_t gray_of(const png_t *png, const uint8_t *line, uint32_t x)
{
    if (png->color == PALETTE) {
        return png->gray[sample(png, line, x)];
    }
    if (png->color == GRAY || png->color == GRAY_ALPHA) {
        const uint32_t channels = png->color == GRAY ? 1 : 2;
        const uint32_t value = sample(png, line, x * channels);
        if (png->has_key && value == png->key[0]) {
            return OPAQUE;
        }
        const uint32_t gray = to_byte(png, value);
        return channels == 1 ? (uint8_t)gray
                             : over_white(gray, to_byte(png, sample(png, line, x * 2 + 1)));
    }
    const uint32_t channels = png->color == RGB ? 3 : 4;
    const uint32_t r = sample(png, line, x * channels);
    const uint32_t g = sample(png, line, x * channels + 1);
    const uint32_t b = sample(png, line, x * channels + 2);
    if (png->has_key && r == png->key[0] && g == png->key[1] && b == png->key[2]) {
        return OPAQUE;
    }
    const uint8_t gray = luma(to_byte(png, r), to_byte(png, g), to_byte(png, b));
    return channels == 3 ? gray
                         : over_white(gray, to_byte(png, sample(png, line, x * channels + 3)));
}

// ---- Lines ----

static uint8_t paeth(int left, int up, int corner)
{
    const int estimate = left + up - corner;
    const int to_left = abs(estimate - left);
    const int to_up = abs(estimate - up);
    const int to_corner = abs(estimate - corner);
    if (to_left <= to_up && to_left <= to_corner) {
        return (uint8_t)left;
    }
    return (uint8_t)(to_up <= to_corner ? up : corner);
}

static bool unfilter(uint8_t filter, uint8_t *line, const uint8_t *previous, size_t length,
                     size_t pixel)
{
    if (filter > 4) {
        return false;
    }
    for (size_t i = 0; i < length && filter != 0; i++) {
        const int left = i >= pixel ? line[i - pixel] : 0;
        const int up = previous[i];
        const int corner = i >= pixel ? previous[i - pixel] : 0;
        const int add = filter == 1   ? left
                        : filter == 2 ? up
                        : filter == 3 ? (left + up) / 2
                                      : paeth(left, up, corner);
        line[i] = (uint8_t)(line[i] + add);
    }
    return true;
}

static int bits_per_pixel(const png_t *png)
{
    static const int channels[] = {1, 0, 3, 1, 2, 0, 4};
    return channels[png->color] * png->depth;
}

// One pass of the picture; `lines` holds two lines of the full width.
static bool decode_pass(png_t *png, aka_inflate_t *inflate, const pass_t *pass, uint8_t *lines,
                        size_t line_bytes)
{
    if (pass->x >= png->width || pass->y >= png->height) {
        return true;
    }
    const uint32_t width = (png->width - pass->x + pass->step_x - 1) / pass->step_x;
    const size_t length = ((size_t)width * (size_t)bits_per_pixel(png) + 7) / 8;
    const size_t pixel = (size_t)(bits_per_pixel(png) + 7) / 8;
    uint8_t *line = lines;
    uint8_t *previous = lines + line_bytes;
    memset(previous, 0, length);
    for (uint32_t y = pass->y; y < png->height; y += pass->step_y) {
        uint8_t filter = 0;
        if (!aka_inflate_read(inflate, &filter, 1) || !aka_inflate_read(inflate, line, length)
            || !unfilter(filter, line, previous, length, pixel)) {
            return false;
        }
        for (uint32_t x = 0; x < width; x++) {
            aka_thumb_add(png->thumb, pass->x + x * pass->step_x, y, gray_of(png, line, x));
        }
        uint8_t *swap = previous;
        previous = line;
        line = swap;
    }
    return true;
}

static aka_image_result_t decode_lines(png_t *png)
{
    const size_t line_bytes = ((size_t)png->width * (size_t)bits_per_pixel(png) + 7) / 8;
    uint8_t *lines = heap_caps_malloc(2 * line_bytes, MALLOC_CAP_SPIRAM);
    aka_inflate_t *inflate = aka_inflate_new(idat_input, png);
    aka_image_result_t result = AKA_IMAGE_TOO_LARGE; // no memory
    if (lines != NULL && inflate != NULL) {
        const pass_t *passes = png->interlaced ? adam7 : whole;
        const int count = png->interlaced ? 7 : 1;
        result = AKA_IMAGE_OK;
        for (int i = 0; i < count && result == AKA_IMAGE_OK; i++) {
            if (!decode_pass(png, inflate, &passes[i], lines, line_bytes)) {
                result = AKA_IMAGE_BAD;
            }
        }
    }
    aka_inflate_free(inflate);
    heap_caps_free(lines);
    return result;
}

static aka_image_result_t decode(png_t *png)
{
    if (!read_header(png)) {
        return AKA_IMAGE_BAD;
    }
    if (png->width > AKA_PNG_MAX_SIDE || png->height > AKA_PNG_MAX_SIDE) {
        return AKA_IMAGE_TOO_LARGE;
    }
    if (!depth_allowed(png->color, png->depth) || !find_data(png)) {
        return AKA_IMAGE_BAD;
    }
    prepare_palette(png);
    aka_thumb_init(png->thumb, png->width, png->height);
    return decode_lines(png);
}

aka_image_result_t aka_png_decode(aka_stream_t *stream, aka_thumb_t *thumb)
{
    png_t *png = heap_caps_malloc(sizeof(*png), MALLOC_CAP_SPIRAM);
    if (png == NULL) {
        return AKA_IMAGE_TOO_LARGE;
    }
    memset(png, 0, sizeof(*png));
    memset(png->alpha, OPAQUE, sizeof(png->alpha));
    png->stream = stream;
    png->thumb = thumb;
    const aka_image_result_t result = decode(png);
    heap_caps_free(png);
    return result;
}

// The entropy decoding of JPEG scans, sequential and progressive, block by
// block. Plain C, tested on the host.
#include <string.h>

#include "aka_jpeg_priv.h"

// A scan that needed this many made-up bytes is cut short.
#define STARVED_MAX 16

void aka_jpeg_put_block(aka_jpeg_t *jpeg, const int16_t block[64], uint32_t x, uint32_t y)
{
    uint8_t samples[64];
    const int size = jpeg->block_size;
    aka_jpeg_idct(block, jpeg->quant[jpeg->component[0].quant], size, samples);
    for (int row = 0; row < size; row++) {
        const uint32_t out_y = y * (uint32_t)size + (uint32_t)row;
        for (int column = 0; column < size; column++) {
            const uint32_t out_x = x * (uint32_t)size + (uint32_t)column;
            if (out_x < jpeg->out_width && out_y < jpeg->out_height) {
                aka_thumb_add(jpeg->thumb, out_x, out_y, samples[row * size + column]);
            }
        }
    }
}

// The next DC value of a component. False on a bad code.
static bool decode_dc(aka_jpeg_t *jpeg, aka_jpeg_component_t *component)
{
    const int size = aka_huff_decode(&jpeg->bits, &jpeg->dc[component->dc_table]);
    if (size < 0 || size > 15) {
        return false;
    }
    const int32_t value = component->dc_previous + aka_bits_value(&jpeg->bits, size);
    // A sum too large for a coefficient is damaged data.
    if (value < INT16_MIN || value > INT16_MAX) {
        return false;
    }
    component->dc_previous = value;
    return true;
}

// A whole block of a sequential scan; block is NULL to skip over it.
static bool decode_sequential(aka_jpeg_t *jpeg, aka_jpeg_component_t *component, int16_t *block)
{
    if (!decode_dc(jpeg, component)) {
        return false;
    }
    if (block != NULL) {
        memset(block, 0, 64 * sizeof(*block));
        block[0] = (int16_t)component->dc_previous;
    }
    for (int k = 1; k < 64; k++) {
        const int symbol = aka_huff_decode(&jpeg->bits, &jpeg->ac[component->ac_table]);
        if (symbol < 0) {
            return false;
        }
        const int size = symbol & 15;
        if (size == 0) {
            if (symbol != 0xf0) {
                break; // end of block
            }
            k += 15;
            continue;
        }
        k += symbol >> 4;
        if (k > 63) {
            return false;
        }
        const int value = aka_bits_value(&jpeg->bits, size);
        if (block != NULL) {
            block[aka_jpeg_zigzag[k]] = (int16_t)value;
        }
    }
    return true;
}

// Progressive DC: the first scan gives the high bits, later ones one bit more.
static bool decode_dc_scan(aka_jpeg_t *jpeg, aka_jpeg_component_t *component, int16_t *block)
{
    if (jpeg->ah == 0) {
        if (!decode_dc(jpeg, component)) {
            return false;
        }
        if (block != NULL) {
            block[0] = (int16_t)(component->dc_previous * (1 << jpeg->al));
        }
    } else if (aka_bits_get(&jpeg->bits, 1) != 0 && block != NULL) {
        block[0] = (int16_t)(block[0] | 1 << jpeg->al);
    }
    return true;
}

static bool decode_ac_first(aka_jpeg_t *jpeg, const aka_huff_t *table, int16_t *block)
{
    if (jpeg->eob_run > 0) {
        jpeg->eob_run--;
        return true;
    }
    for (int k = jpeg->ss; k <= jpeg->se; k++) {
        const int symbol = aka_huff_decode(&jpeg->bits, table);
        if (symbol < 0) {
            return false;
        }
        const int run = symbol >> 4;
        const int size = symbol & 15;
        if (size != 0) {
            k += run;
            if (k > 63) {
                return false;
            }
            block[aka_jpeg_zigzag[k]] = (int16_t)(aka_bits_value(&jpeg->bits, size) * (1 << jpeg->al));
        } else if (run == 15) {
            k += 15;
        } else { // this block and eob_run more end here
            jpeg->eob_run = (1u << run) - 1 + aka_bits_get(&jpeg->bits, run);
            break;
        }
    }
    return true;
}

// One more bit of a coefficient that is not zero.
static void refine(aka_jpeg_t *jpeg, int16_t *coefficient)
{
    const int bit = 1 << jpeg->al;
    if (aka_bits_get(&jpeg->bits, 1) != 0 && (*coefficient & bit) == 0) {
        *coefficient = (int16_t)(*coefficient + (*coefficient >= 0 ? bit : -bit));
    }
}

// Passes over `run` zero coefficients from k on, refining the others on the
// way. Returns where the next new coefficient goes.
static int refine_run(aka_jpeg_t *jpeg, int16_t *block, int k, int run)
{
    for (; k <= jpeg->se; k++) {
        int16_t *coefficient = &block[aka_jpeg_zigzag[k]];
        if (*coefficient != 0) {
            refine(jpeg, coefficient);
        } else if (run-- == 0) {
            break;
        }
    }
    return k;
}

static bool decode_ac_refine(aka_jpeg_t *jpeg, const aka_huff_t *table, int16_t *block)
{
    int k = jpeg->ss;
    while (jpeg->eob_run == 0 && k <= jpeg->se) {
        const int symbol = aka_huff_decode(&jpeg->bits, table);
        if (symbol < 0) {
            return false;
        }
        const int run = symbol >> 4;
        int value = 0;
        if ((symbol & 15) != 0) { // always one bit: the sign
            value = aka_bits_get(&jpeg->bits, 1) != 0 ? 1 << jpeg->al : -(1 << jpeg->al);
        } else if (run != 15) {
            jpeg->eob_run = (1u << run) + aka_bits_get(&jpeg->bits, run);
            break;
        }
        k = refine_run(jpeg, block, k, run);
        if (value != 0 && k <= jpeg->se) {
            block[aka_jpeg_zigzag[k]] = (int16_t)value;
        }
        k++;
    }
    if (jpeg->eob_run > 0) {
        refine_run(jpeg, block, k, 64); // only the bits of what is there
        jpeg->eob_run--;
    }
    return true;
}

// The block at (x, y), counted in blocks of the component.
static bool decode_block(aka_jpeg_t *jpeg, aka_jpeg_component_t *component, uint32_t x, uint32_t y)
{
    const bool luma = component == &jpeg->component[0];
    if (!jpeg->progressive) {
        int16_t block[64];
        if (!decode_sequential(jpeg, component, luma ? block : NULL)) {
            return false;
        }
        if (luma) {
            aka_jpeg_put_block(jpeg, block, x, y);
        }
        return true;
    }
    int16_t *block = luma ? jpeg->coefficients + ((size_t)y * jpeg->blocks_x + x) * 64 : NULL;
    if (jpeg->ss == 0) {
        return decode_dc_scan(jpeg, component, block);
    }
    // AC scans are only run for the luma.
    const aka_huff_t *table = &jpeg->ac[component->ac_table];
    return jpeg->ah == 0 ? decode_ac_first(jpeg, table, block)
                         : decode_ac_refine(jpeg, table, block);
}

static bool restart(aka_jpeg_t *jpeg)
{
    const int marker = aka_bits_marker(&jpeg->bits);
    if (marker < 0xd0 || marker > 0xd7) {
        return false;
    }
    aka_bits_reset(&jpeg->bits);
    jpeg->eob_run = 0;
    for (int i = 0; i < jpeg->count; i++) {
        jpeg->component[i].dc_previous = 0;
    }
    return true;
}

// One MCU: a block of a scan with one component, else h x v blocks of each.
static bool decode_mcu(aka_jpeg_t *jpeg, uint32_t x, uint32_t y)
{
    if (jpeg->scan_count == 1) {
        return decode_block(jpeg, jpeg->scan[0], x, y);
    }
    for (int i = 0; i < jpeg->scan_count; i++) {
        aka_jpeg_component_t *component = jpeg->scan[i];
        for (uint32_t v = 0; v < component->v; v++) {
            for (uint32_t h = 0; h < component->h; h++) {
                if (!decode_block(jpeg, component, x * component->h + h,
                                  y * component->v + v)) {
                    return false;
                }
            }
        }
    }
    return true;
}

bool aka_jpeg_scan_decode(aka_jpeg_t *jpeg)
{
    uint32_t across = jpeg->mcus_x;
    uint32_t down = jpeg->mcus_y;
    if (jpeg->scan_count == 1) { // the component's own blocks, without padding
        const aka_jpeg_component_t *component = jpeg->scan[0];
        const aka_jpeg_component_t *first = &jpeg->component[0]; // has the largest factors
        across = aka_jpeg_divide_up(aka_jpeg_divide_up(jpeg->width * component->h, first->h), 8);
        down = aka_jpeg_divide_up(aka_jpeg_divide_up(jpeg->height * component->v, first->v), 8);
    }
    aka_bits_reset(&jpeg->bits);
    jpeg->eob_run = 0;
    uint32_t done = 0;
    for (uint32_t y = 0; y < down; y++) {
        for (uint32_t x = 0; x < across; x++, done++) {
            if (jpeg->restart_interval != 0 && done != 0 && done % jpeg->restart_interval == 0
                && !restart(jpeg)) {
                return false;
            }
            if (!decode_mcu(jpeg, x, y) || jpeg->bits.starved > STARVED_MAX) {
                return false;
            }
        }
    }
    return true;
}

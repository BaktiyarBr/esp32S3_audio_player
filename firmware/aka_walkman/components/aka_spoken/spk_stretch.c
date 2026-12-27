// See spk_stretch.h.
#include "spk_stretch.h"

#include <math.h>
#include <string.h>

#define CH 2
#define HOP_PER_S 50     // 20 ms
#define OVERLAP_PER_S 100 // 10 ms
#define SEARCH_PER_S 100  // +- 10 ms
#define COARSE 4          // search step, and sample step of the coarse match

void spk_stretch_init(spk_stretch_t *s, int32_t *buf, uint32_t rate, float speed, int bits)
{
    *s = (spk_stretch_t){.buf = buf, .speed = speed, .bits = bits};
    s->hop = (int)(rate / HOP_PER_S);
    s->overlap = (int)(rate / OVERLAP_PER_S);
    s->search = (int)(rate / SEARCH_PER_S);
}

// What one search reads, at the highest rate.
#define OVERLAP_MAX (SPK_STRETCH_RATE_MAX / OVERLAP_PER_S)
#define WINDOW_MAX (2 * (SPK_STRETCH_RATE_MAX / SEARCH_PER_S) + OVERLAP_MAX)

// One channel to compare by, 16 bits: enough, and the sums cannot overflow. The
// right one counts half, so that channels in opposite phase do not cancel. Made
// once for each search: the input is in slow memory and every frame of it takes
// part in many matches.
static void mix_down(const int32_t *buf, size_t from, size_t n, int16_t *mono)
{
    for (size_t i = 0; i < n; i++) {
        const size_t at = CH * (from + i);
        mono[i] = (int16_t)((buf[at] >> 17) + (buf[at + 1] >> 18));
    }
}

// How well the input `at` continues like the input `ref`: the normalised
// correlation, its square with the sign kept.
static float match(spk_stretch_t *s, const int16_t *ref, const int16_t *at, int step)
{
    int64_t dot = 0;
    int64_t energy = 1;
    for (int i = 0; i < s->overlap; i += step) {
        const int32_t a = ref[i];
        const int32_t b = at[i];
        dot += a * b;
        energy += b * b;
    }
    s->macs += 2u * (unsigned)(s->overlap / step);
    const float d = (float)dot;
    return d * fabsf(d) / (float)energy;
}

// The start in [lo, hi] that matches best; `near` wins a tie (silence).
static size_t best_start(spk_stretch_t *s, size_t ref, size_t lo, size_t hi, size_t near)
{
    int16_t last[OVERLAP_MAX];
    int16_t window[WINDOW_MAX]; // from `lo`
    mix_down(s->buf, ref, (size_t)s->overlap, last);
    mix_down(s->buf, lo, hi - lo + (size_t)s->overlap, window);
    size_t best = near;
    float score = match(s, last, window + (near - lo), COARSE);
    for (size_t at = lo; at <= hi; at += COARSE) {
        const float now = match(s, last, window + (at - lo), COARSE);
        if (now > score) {
            score = now;
            best = at;
        }
    }
    const size_t from = best > lo + COARSE ? best - COARSE + 1 : lo;
    const size_t to = best + COARSE - 1 < hi ? best + COARSE - 1 : hi;
    score = match(s, last, window + (best - lo), 1);
    for (size_t at = from; at <= to; at++) {
        const float now = match(s, last, window + (at - lo), 1);
        if (now > score) {
            score = now;
            best = at;
        }
    }
    return best;
}

// Rounds down to the output's depth: never above the value it came from, and
// full scale stays in range.
static int32_t quantise(int64_t value, int bits)
{
    const uint32_t mask = bits >= 32 ? UINT32_MAX : UINT32_MAX << (32 - bits);
    return (int32_t)((uint32_t)(int32_t)value & mask);
}

// The cross-fade from the input at `from` to the input at `to`.
static void fade(const spk_stretch_t *s, size_t from, size_t to, int32_t *out)
{
    const int n = s->overlap;
    for (int i = 0; i < n; i++) {
        for (int c = 0; c < CH; c++) {
            const int64_t a = s->buf[CH * (from + i) + c];
            const int64_t b = s->buf[CH * (to + i) + c];
            out[CH * i + c] = quantise(a + (b - a) * i / n, s->bits);
        }
    }
}

// One hop from the buffer into `out`. 0: not enough input yet.
static size_t hop(spk_stretch_t *s, int32_t *out)
{
    const size_t length = (size_t)(s->hop + s->overlap);
    const size_t near = (size_t)s->nominal;
    if (!s->started) {
        if (s->fill < length) {
            return 0;
        }
        for (size_t i = 0; i < (size_t)s->hop * CH; i++) {
            out[i] = quantise(s->buf[i], s->bits);
        }
        s->next = 0;
        s->started = 1;
    } else {
        const size_t hi = near + (size_t)s->search;
        if (s->fill < hi + length) {
            return 0;
        }
        const size_t lo = near > (size_t)s->search ? near - (size_t)s->search : 0;
        const size_t at = best_start(s, s->next, lo, hi, near);
        fade(s, s->next, at, out);
        for (size_t i = CH * (size_t)s->overlap; i < CH * (size_t)s->hop; i++) {
            out[i] = quantise(s->buf[CH * at + i], s->bits);
        }
        s->next = at;
    }
    s->next += (size_t)s->hop;
    s->nominal += (float)s->hop * s->speed;
    return (size_t)s->hop;
}

// Drops the input that no later hop can reach.
static void trim(spk_stretch_t *s)
{
    const float lowest = s->nominal - (float)s->search;
    size_t keep = lowest > 0 ? (size_t)lowest : 0;
    keep = s->next < keep ? s->next : keep;
    keep = keep < s->fill ? keep : s->fill;
    if (keep == 0 || !s->started) {
        return;
    }
    memmove(s->buf, s->buf + CH * keep, (s->fill - keep) * CH * sizeof(*s->buf));
    s->fill -= keep;
    s->next -= keep;
    s->nominal -= (float)keep;
}

size_t spk_stretch_process(spk_stretch_t *s, const int32_t *in, size_t n, int32_t *out,
                           size_t out_max)
{
    const size_t room = SPK_STRETCH_IN_FRAMES - s->fill;
    n = n < room ? n : room;
    memcpy(s->buf + CH * s->fill, in, n * CH * sizeof(*in));
    s->fill += n;
    size_t made = 0;
    while (made + (size_t)s->hop <= out_max) {
        const size_t got = hop(s, out + CH * made);
        if (got == 0) {
            break;
        }
        made += got;
        trim(s);
    }
    return made;
}

size_t spk_stretch_flush(spk_stretch_t *s, int32_t *out, size_t out_max)
{
    // What follows the last hop, or everything if there was none.
    const size_t from = s->started ? s->next : 0;
    size_t n = s->fill > from ? s->fill - from : 0;
    // As many frames as the remaining input should last at this speed.
    const float left = ((float)s->fill - (s->started ? s->nominal : 0.0f)) / s->speed;
    const size_t wanted = left > 0 ? (size_t)left : 0;
    n = n < wanted ? n : wanted;
    n = n < out_max ? n : out_max;
    for (size_t i = 0; i < n * CH; i++) {
        out[i] = quantise(s->buf[CH * from + i], s->bits);
    }
    s->fill = 0;
    s->next = 0;
    s->nominal = 0;
    s->started = 0;
    return n;
}

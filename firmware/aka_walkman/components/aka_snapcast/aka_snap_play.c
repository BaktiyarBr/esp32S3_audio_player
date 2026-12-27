#include <math.h>
#include <string.h>

#include "aka_snap_play.h"

#define US_PER_S 1000000
#define JITTER_US 5000      // timestamps this close are continuous
#define STEP_US 5000        // an error beyond this is taken out in one step
#define HOPELESS_US 200000  // and beyond this the stream starts anew
#define HOPELESS_COUNT 3
#define GAP_MAX_US 2000000  // a longer gap is not written as silence
#define HELD_US 1000000     // so much more queued than planned: the output stands
#define STARVED_US 150000   // queued, with nothing coming: play it out
#define SILENT_US 300000
#define STUCK_US 12000000   // nothing for this long and still queued: the output stands
#define RESUMED_US 50000    // a stream that goes on where it stalled
#define SMOOTHING 16.0f
#define STEP_MEASURES 32    // measurements before a step is taken
#define US_PER_PPM 10.0f    // 1 ms of error is corrected with 100 ppm

static int64_t frames_us(const aka_snap_play_t *play, double frames)
{
    return (int64_t)llround(frames * US_PER_S / play->rate);
}

static size_t us_frames(const aka_snap_play_t *play, int64_t us)
{
    return us <= 0 ? 0 : (size_t)((us * play->rate + US_PER_S / 2) / US_PER_S);
}

static int64_t now_us(const aka_snap_play_t *play)
{
    return play->out.now_us(play->out.ctx);
}

static int64_t queued_us(const aka_snap_play_t *play)
{
    return frames_us(play, (double)(play->written - play->played));
}

void aka_snap_play_init(aka_snap_play_t *play, const aka_snap_out_t *out)
{
    memset(play, 0, sizeof(*play));
    play->out = *out;
    aka_snap_resample_init(&play->resample);
}

static void forget_sync(aka_snap_play_t *play)
{
    play->error_us = 0.0f;
    play->measures = 0;
    play->far = 0;
    play->ppm = 0;
}

static void closed(aka_snap_play_t *play)
{
    play->underruns += play->out.underruns(play->out.ctx) - play->underrun_base;
    play->open = false;
    play->restart = false;
}

void aka_snap_play_stop(aka_snap_play_t *play)
{
    play->stalled = false;
    if (play->open) {
        play->out.flush(play->out.ctx);
        closed(play);
    }
}

void aka_snap_play_idle(aka_snap_play_t *play)
{
    if (!play->open) {
        return;
    }
    const int64_t silent = now_us(play) - play->pushed_at_us;
    // Only what is nearly played is drained: draining blocks until it is.
    if (silent > SILENT_US && queued_us(play) < STARVED_US) {
        play->out.drain(play->out.ctx);
        closed(play);
        play->stalled = true;
    } else if (silent > STUCK_US) {
        aka_snap_play_stop(play);
    }
}

bool aka_snap_play_sounding(const aka_snap_play_t *play)
{
    return play->open && play->sounding;
}

uint32_t aka_snap_play_underruns(const aka_snap_play_t *play)
{
    const uint32_t running =
        play->open ? play->out.underruns(play->out.ctx) - play->underrun_base : 0;
    return play->underruns + running;
}

// ---------------- writing ----------------

static void add_segment(aka_snap_play_t *play, size_t n, bool silent, int64_t target_us)
{
    play->segments[play->head] = (aka_snap_segment_t){
        .start = play->written, .n = (uint32_t)n, .silent = silent, .target_us = target_us};
    play->head = (play->head + 1) % AKA_SNAP_SEGMENTS;
    if (play->head == play->tail) { // full: the oldest goes
        play->tail = (play->tail + 1) % AKA_SNAP_SEGMENTS;
    }
}

static esp_err_t write_frames(aka_snap_play_t *play, const int32_t *frames, size_t n,
                              bool silent, int64_t target_us)
{
    if (n == 0) {
        return ESP_OK;
    }
    const esp_err_t err = play->out.write(play->out.ctx, frames, n);
    if (err != ESP_OK) {
        aka_snap_play_stop(play);
        return err;
    }
    add_segment(play, n, silent, target_us);
    play->written += n;
    return ESP_OK;
}

// `n` frames of silence, the first of which is at `target_us`. The resampler
// starts anew behind it.
static esp_err_t write_silence(aka_snap_play_t *play, size_t n, int64_t target_us)
{
    aka_snap_resample_reset(&play->resample);
    memset(play->scratch, 0, sizeof(play->scratch));
    for (size_t done = 0; done < n;) {
        const size_t left = n - done;
        const size_t part = left < AKA_SNAP_RESAMPLE_IN_MAX ? left : AKA_SNAP_RESAMPLE_IN_MAX;
        const esp_err_t err = write_frames(play, play->scratch, part, true,
                                           target_us + frames_us(play, (double)done));
        if (err != ESP_OK) {
            return err;
        }
        done += part;
    }
    return ESP_OK;
}

static esp_err_t write_audio(aka_snap_play_t *play, const int32_t *frames, size_t n,
                             int64_t target_us)
{
    // The next frame out of the resampler is one that is still held in it.
    const double pending = aka_snap_resample_pending(&play->resample);
    const double step = 1.0 + play->ppm * 1e-6;
    const size_t made =
        aka_snap_resample_run(&play->resample, frames, n, step, play->scratch);
    return write_frames(play, play->scratch, made, false,
                        target_us - frames_us(play, pending));
}

// ---------------- the start of a stream ----------------

static int64_t output_us(const aka_snap_play_t *play)
{
    return frames_us(play, AKA_SNAP_OUTPUT_FRAMES);
}

// Opens the output and fills it with silence up to `target_us`, which is not
// sooner than the output can manage.
static esp_err_t start(aka_snap_play_t *play, uint8_t bits, int64_t target_us)
{
    const esp_err_t err = play->out.open(play->out.ctx, (int)play->rate, bits);
    if (err != ESP_OK) {
        return err;
    }
    play->open = true;
    play->bits = bits;
    play->written = 0;
    play->played = 0;
    play->head = 0;
    play->tail = 0;
    play->late_us = 0;
    play->ignore_before = 0;
    play->restart = false;
    play->sounding = false;
    play->underrun_base = play->out.underruns(play->out.ctx);
    forget_sync(play);
    const int64_t first_us = now_us(play) + output_us(play);
    return write_silence(play, us_frames(play, target_us - first_us), first_us);
}

// ---------------- the frames of the stream ----------------

// Puts in silence or takes out frames, so that what follows is on time: for a
// gap in the stream and for the step of the sync loop. `*skip` is what to drop
// of the block in hand.
static esp_err_t adjust(aka_snap_play_t *play, size_t n, int64_t target_us, size_t *skip)
{
    int64_t gap = target_us - play->next_us;
    if (gap > -JITTER_US && gap < JITTER_US) {
        gap = 0;
    }
    const int64_t shift = gap - play->late_us;
    *skip = 0;
    if (shift == 0) {
        return ESP_OK;
    }
    if (shift > 0) {
        play->late_us = 0;
        play->ignore_before = play->written;
        const esp_err_t err = write_silence(play, us_frames(play, shift), target_us - shift);
        play->ignore_before = play->written;
        return err;
    }
    const size_t wanted = us_frames(play, -shift);
    *skip = wanted < n ? wanted : n;
    // What this block is too short for waits for the next.
    play->late_us = frames_us(play, (double)(wanted - *skip));
    play->ignore_before = play->late_us > 0 ? UINT64_MAX : play->written;
    if (*skip > 0) {
        aka_snap_resample_reset(&play->resample);
    }
    return ESP_OK;
}

// Whether the output has to start anew before this block goes in.
static bool lost(const aka_snap_play_t *play, uint32_t rate, uint8_t bits, int64_t target_us)
{
    const int64_t planned = target_us - now_us(play);
    return play->restart || rate != play->rate || bits != play->bits
           || queued_us(play) > (planned > 0 ? planned : 0) + HELD_US
           || target_us - play->next_us > GAP_MAX_US
           || play->next_us - target_us > GAP_MAX_US;
}

esp_err_t aka_snap_play_push(aka_snap_play_t *play, const int32_t *frames, size_t n,
                             uint32_t rate, uint8_t bits, int64_t target_us)
{
    if (rate == 0 || n == 0 || n > AKA_SNAP_RESAMPLE_IN_MAX) {
        return ESP_ERR_INVALID_ARG;
    }
    if (play->open && lost(play, rate, bits, target_us)) {
        aka_snap_play_stop(play);
    }
    play->rate = rate;
    play->pushed_at_us = now_us(play);
    if (play->stalled) {
        const int64_t off = target_us - play->next_us;
        play->underruns += off > -RESUMED_US && off < RESUMED_US;
        play->stalled = false;
    }
    const int64_t block_us = frames_us(play, (double)n);
    size_t skip = 0;
    if (!play->open) {
        const int64_t lead = target_us - (play->pushed_at_us + output_us(play));
        if (lead + block_us <= 0) {
            return ESP_OK; // its time has passed
        }
        if (play->out.busy(play->out.ctx)) {
            return ESP_ERR_INVALID_STATE;
        }
        skip = lead < 0 ? us_frames(play, -lead) : 0;
        skip = skip < n ? skip : n;
        const esp_err_t err = start(play, bits, target_us + frames_us(play, (double)skip));
        if (err != ESP_OK) {
            aka_snap_play_stop(play);
            return err;
        }
    } else {
        const esp_err_t err = adjust(play, n, target_us, &skip);
        if (err != ESP_OK) {
            return err;
        }
    }
    play->next_us = target_us + block_us;
    return write_audio(play, frames + 2 * skip, n - skip,
                       target_us + frames_us(play, (double)skip));
}

// ---------------- the sync loop ----------------

void aka_snap_play_measure(aka_snap_play_t *play, int64_t at_us, uint64_t before, size_t n)
{
    if (!play->open || before + n > play->written) {
        return;
    }
    play->played = before + n;
    while (play->tail != play->head
           && play->segments[play->tail].start + play->segments[play->tail].n <= before) {
        play->tail = (play->tail + 1) % AKA_SNAP_SEGMENTS;
    }
    const bool known = play->tail != play->head && before >= play->segments[play->tail].start;
    play->sounding = known && !play->segments[play->tail].silent;
    if (!known || before < play->ignore_before) {
        return;
    }
    const aka_snap_segment_t *segment = &play->segments[play->tail];
    const int64_t target =
        segment->target_us + frames_us(play, (double)(before - segment->start));
    const int64_t error = at_us + output_us(play) - target;
    if (error > HOPELESS_US || error < -HOPELESS_US) {
        play->restart = ++play->far >= HOPELESS_COUNT;
        return;
    }
    play->far = 0;
    play->error_us = play->measures == 0
                         ? (float)error
                         : play->error_us + ((float)error - play->error_us) / SMOOTHING;
    play->measures++;
    float ppm = play->error_us / US_PER_PPM;
    ppm = ppm > AKA_SNAP_PPM_MAX ? AKA_SNAP_PPM_MAX : ppm;
    ppm = ppm < -AKA_SNAP_PPM_MAX ? -AKA_SNAP_PPM_MAX : ppm;
    play->ppm = (int)lroundf(ppm);
    if (play->measures >= STEP_MEASURES && fabsf(play->error_us) > STEP_US) {
        play->late_us = (int64_t)play->error_us;
        play->ignore_before = UINT64_MAX; // until the step has been taken
        forget_sync(play);
    }
}

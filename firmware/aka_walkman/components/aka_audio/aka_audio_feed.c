// The feed side: one block per step from the ring buffer through the process
// hook, the fades and the taps into the sink. It never logs and never waits for
// anything but the sink (and, briefly, the engine's locks).
#include <string.h>

#include "aka_audio_port.h"
#include "aka_audio_priv.h"

#define SINK_TIMEOUT_MS 100 // longer than the DMA holds at 44100 Hz
#define SINK_RETRY_MS 10
// Silence after the last frame, so that all of it has left the DMA buffers.
#define TAIL_FRAMES (AKA_AUDIO_DMA_BUFFERS * AKA_AUDIO_DMA_FRAMES)
// A DoP word: the marker on top, then 16 DSD bits. 0x69 is DSD silence.
#define DOP_SILENCE_EVEN 0x05696900
#define DOP_SILENCE_ODD 0xFA696900
#define DOP_MARKER_ODD 0xFAu

// Used by the feed task only; reset while it is idle.
static struct {
    size_t fade_in_pos;
    bool fading_out;
    size_t fade_out_pos;
    size_t fade_out_len;
    size_t fade_real; // frames of the fade-out that the ring buffer had
    int32_t last[AKA_AUDIO_CHANNELS]; // last frame sent, before the fade-out
    bool in_tail;
    size_t tail_left;
    size_t pending; // frames of `block` still to write
    size_t written; // frames of `block` already written
    bool counted;   // `block` holds frames of the stream, not silence
    uint32_t dma_seen; // the port's underflows already counted
    bool dop_odd;      // the next DoP frame sent carries the odd marker
} feed;

static int32_t block[AUDIO_BLOCK_FRAMES * AKA_AUDIO_CHANNELS]; // internal RAM

static bool odd_marker(int32_t word)
{
    return (uint32_t)word >> 24 == DOP_MARKER_ODD;
}

void audio_feed_reset(void)
{
    memset(&feed, 0, sizeof(feed));
    if ((audio_state.flags & AKA_AUDIO_DOP) == 0) {
        return;
    }
    // DoP silence leads into the first frame waiting, so the markers go on.
    aka_audio_port_lock(AKA_AUDIO_LOCK_STATE);
    const uint64_t at = audio_state.ring.tail;
    const bool waiting = audio_state.ring.head > at;
    aka_audio_port_unlock(AKA_AUDIO_LOCK_STATE);
    if (waiting) {
        int32_t first[AKA_AUDIO_CHANNELS];
        audio_ring_copy_out(&audio_state.ring, at, first, 1);
        feed.dop_odd = odd_marker(first[0]);
    }
}

static size_t fade_frames(int ms)
{
    if (audio_state.flags & AKA_AUDIO_BITPERFECT) {
        return 0;
    }
    return (size_t)audio_state.rate * (size_t)ms / 1000;
}

static void apply_fade_in(int32_t *frames, size_t n)
{
    size_t len = fade_frames(AUDIO_FADE_IN_MS);
    for (size_t i = 0; i < n && feed.fade_in_pos < len; i++, feed.fade_in_pos++) {
        for (int c = 0; c < AKA_AUDIO_CHANNELS; c++) {
            int64_t sample = frames[i * AKA_AUDIO_CHANNELS + c];
            frames[i * AKA_AUDIO_CHANNELS + c] =
                (int32_t)(sample * (int64_t)feed.fade_in_pos / (int64_t)len);
        }
    }
}

bool aka_audio_block_fades_in(void)
{
    return feed.fade_in_pos == 0; // of the feed task, which runs the hook
}

// Down to silence over `fade_out_len` frames.
static void apply_fade_out(int32_t *frames, size_t n)
{
    for (size_t i = 0; i < n && feed.fading_out; i++, feed.fade_out_pos++) {
        size_t left = feed.fade_out_len - feed.fade_out_pos - 1;
        for (int c = 0; c < AKA_AUDIO_CHANNELS; c++) {
            int64_t sample = frames[i * AKA_AUDIO_CHANNELS + c];
            frames[i * AKA_AUDIO_CHANNELS + c] =
                (int32_t)(sample * (int64_t)left / (int64_t)feed.fade_out_len);
        }
    }
}

static void finish(void)
{
    feed.pending = 0;
    feed.in_tail = false; // nothing of this run may act after the signal
    aka_audio_port_lock(AKA_AUDIO_LOCK_STATE);
    audio_state.active = false;
    audio_state.request = AUDIO_REQ_NONE;
    aka_audio_port_unlock(AKA_AUDIO_LOCK_STATE);
    aka_audio_port_signal_idle();
    aka_audio_port_signal_space();
}

// DMA underflows up to the last write, counted here so that none is missed
// between that write and the stop. Only the I2S sink has a DMA.
static void count_dma_underflows(void)
{
    if (audio_current_sink() != &audio_i2s_sink) {
        return;
    }
    uint32_t total = aka_audio_port_i2s_underflows();
    uint32_t fresh = total > feed.dma_seen ? total - feed.dma_seen : 0;
    feed.dma_seen = total;
    if (fresh == 0) {
        return;
    }
    aka_audio_port_lock(AKA_AUDIO_LOCK_STATE);
    if (!audio_state.starved) { // a starvation is already counted
        audio_state.underruns += fresh;
    }
    aka_audio_port_unlock(AKA_AUDIO_LOCK_STATE);
}

// Writes what is left of the block. A sink that takes nothing keeps the rest
// for the next step; the control side aborts an output that stays stuck.
static void write_pending(void)
{
    const aka_audio_sink_t *sink = audio_current_sink();
    size_t written = 0;
    esp_err_t err = sink->write(sink->ctx, &block[feed.written * AKA_AUDIO_CHANNELS], feed.pending,
                                &written, SINK_TIMEOUT_MS);
    if (written > feed.pending) {
        written = feed.pending;
    }
    feed.written += written;
    feed.pending -= written;
    if (written > 0) {
        aka_audio_port_lock(AKA_AUDIO_LOCK_STATE);
        audio_state.frames_out += feed.counted ? written : 0;
        audio_state.last_progress_ms = aka_audio_port_now_ms();
        audio_state.clock_fault = false;
        aka_audio_port_unlock(AKA_AUDIO_LOCK_STATE);
        count_dma_underflows();
        return;
    }
    if (err != ESP_ERR_TIMEOUT) {
        aka_audio_port_delay_ms(SINK_RETRY_MS); // a broken sink must not spin
    }
}

static void queue_block(size_t n, bool counted)
{
    feed.written = 0;
    feed.pending = n;
    feed.counted = counted;
    write_pending();
}

// Zeros, but DoP silence for a DoP stream: the DAC must go on seeing markers.
// An even number of frames leaves the markers where they were.
static void fill_silence(size_t n)
{
    if ((audio_state.flags & AKA_AUDIO_DOP) == 0) {
        memset(block, 0, n * AUDIO_FRAME_BYTES);
        return;
    }
    for (size_t i = 0; i < n; i++, feed.dop_odd = !feed.dop_odd) {
        const int32_t word = (int32_t)(feed.dop_odd ? DOP_SILENCE_ODD : DOP_SILENCE_EVEN);
        for (int c = 0; c < AKA_AUDIO_CHANNELS; c++) {
            block[i * AKA_AUDIO_CHANNELS + c] = word;
        }
    }
}

void audio_feed_dop_silence(size_t frames)
{
    fill_silence(AUDIO_BLOCK_FRAMES); // even, so it can be sent over and over
    for (size_t done = 0; done < frames || done % AUDIO_BLOCK_FRAMES != 0;) {
        const size_t at = done % AUDIO_BLOCK_FRAMES;
        size_t written = 0;
        (void)aka_audio_port_i2s_write(&block[at * AKA_AUDIO_CHANNELS], AUDIO_BLOCK_FRAMES - at,
                                       &written, SINK_TIMEOUT_MS);
        if (written == 0) {
            return; // no clock: nothing is heard, and the monitor will see it
        }
        done += written;
    }
}

static void queue_silence(size_t n)
{
    fill_silence(n);
    memset(feed.last, 0, sizeof(feed.last));
    queue_block(n, false);
}

// The rest of a fade-out that the ring buffer is too short for: the last frame
// is held and ramped down, so that the output does not step to silence.
static void queue_held(size_t n)
{
    for (size_t i = 0; i < n; i++) {
        memcpy(&block[i * AKA_AUDIO_CHANNELS], feed.last, AUDIO_FRAME_BYTES);
    }
    apply_fade_out(block, n);
    audio_hooks_taps(block, n);
    queue_block(n, false);
}

// Takes `n` frames out of the ring and sends them on.
static void queue_frames(size_t n)
{
    audio_ring_t *ring = &audio_state.ring;
    aka_audio_port_lock(AKA_AUDIO_LOCK_STATE);
    uint64_t at = ring->tail;
    aka_audio_port_unlock(AKA_AUDIO_LOCK_STATE);
    audio_ring_copy_out(ring, at, block, n);
    aka_audio_port_lock(AKA_AUDIO_LOCK_STATE);
    ring->tail = at + n;
    aka_audio_port_unlock(AKA_AUDIO_LOCK_STATE);
    aka_audio_port_signal_space();

    bool bitperfect = audio_state.flags & AKA_AUDIO_BITPERFECT;
    if (!bitperfect) {
        audio_hooks_process(block, n);
    }
    audio_crc_add(block, n);
    if (audio_state.flags & AKA_AUDIO_DOP) {
        feed.dop_odd = !odd_marker(block[(n - 1) * AKA_AUDIO_CHANNELS]);
    }
    apply_fade_in(block, n);
    memcpy(feed.last, &block[(n - 1) * AKA_AUDIO_CHANNELS], AUDIO_FRAME_BYTES);
    apply_fade_out(block, n);
    audio_hooks_taps(block, n);
    queue_block(n, true);
}

// The end of a stop: silence until the DMA has played the last frame. A
// bit-perfect stop has no fade and relies on the DAC mute, so it ends at once.
static void begin_tail(audio_request_t request)
{
    bool cut = (audio_state.flags & AKA_AUDIO_BITPERFECT) && request == AUDIO_REQ_STOP;
    if (cut) {
        finish();
    } else {
        feed.in_tail = true;
        feed.tail_left = TAIL_FRAMES;
    }
}

static void finish_after_tail(void)
{
    if (feed.in_tail && feed.tail_left == 0 && feed.pending == 0) {
        finish();
    }
}

static void step_tail(void)
{
    size_t n = feed.tail_left < AUDIO_BLOCK_FRAMES ? feed.tail_left : AUDIO_BLOCK_FRAMES;
    feed.tail_left -= n;
    queue_silence(n);
    finish_after_tail();
}

static void step_fade_out(audio_request_t request)
{
    size_t left = feed.fade_out_len - feed.fade_out_pos;
    if (left == 0) {
        begin_tail(request);
        return;
    }
    size_t n = left < AUDIO_BLOCK_FRAMES ? left : AUDIO_BLOCK_FRAMES;
    if (feed.fade_out_pos < feed.fade_real) {
        size_t real = feed.fade_real - feed.fade_out_pos;
        queue_frames(n < real ? n : real);
    } else {
        queue_held(n);
    }
}

// The ring is empty while playing.
static void step_starved(void)
{
    aka_audio_port_lock(AKA_AUDIO_LOCK_STATE);
    if (!audio_state.starved) {
        audio_state.starved = true;
        audio_state.underruns++;
    }
    aka_audio_port_unlock(AKA_AUDIO_LOCK_STATE);
    queue_silence(AUDIO_BLOCK_FRAMES);
}

// The output is silent after a starvation: what comes next fades in.
static void end_starvation(void)
{
    aka_audio_port_lock(AKA_AUDIO_LOCK_STATE);
    audio_state.starved = false;
    aka_audio_port_unlock(AKA_AUDIO_LOCK_STATE);
    feed.fade_in_pos = 0;
}

// A stop or the end of a drain: `level` frames are left for a fade of `len`.
static void begin_fade_out(audio_request_t request, size_t level, size_t len)
{
    feed.fading_out = true;
    feed.fade_out_pos = 0;
    feed.fade_out_len = len;
    feed.fade_real = level < len ? level : len;
    if (!audio_state.starved) {
        return;
    }
    if (request == AUDIO_REQ_STOP) {
        feed.fade_real = 0; // nothing is heard: keep the buffer as it is
    } else {
        end_starvation();
    }
}

static void step_play(audio_request_t request, size_t level)
{
    if (audio_state.starved) {
        end_starvation();
    }
    size_t n = level < AUDIO_BLOCK_FRAMES ? level : AUDIO_BLOCK_FRAMES;
    if (request == AUDIO_REQ_DRAIN) {
        size_t before_fade = level - fade_frames(AUDIO_FADE_OUT_MS);
        n = n < before_fade ? n : before_fade;
    }
    queue_frames(n);
}

bool audio_feed_step(void)
{
    aka_audio_port_lock(AKA_AUDIO_LOCK_STATE);
    bool active = audio_state.active;
    audio_request_t request = audio_state.request;
    size_t level = (size_t)(audio_state.ring.head - audio_state.ring.tail);
    aka_audio_port_unlock(AKA_AUDIO_LOCK_STATE);
    if (!active) {
        return false;
    }
    if (request == AUDIO_REQ_ABORT) {
        finish();
        return false;
    }
    if (feed.pending > 0) {
        write_pending();
        finish_after_tail();
        return true;
    }
    if (feed.tail_left > 0) {
        step_tail();
        return true;
    }

    size_t fade_len = fade_frames(AUDIO_FADE_OUT_MS);
    bool stop = request == AUDIO_REQ_STOP;
    bool drain_end = request == AUDIO_REQ_DRAIN && level <= fade_len;
    if (!feed.fading_out && (stop || drain_end)) {
        begin_fade_out(request, level, fade_len);
    }

    if (feed.fading_out) {
        step_fade_out(request);
    } else if (level == 0) {
        step_starved();
    } else {
        step_play(request, level);
    }
    return true;
}

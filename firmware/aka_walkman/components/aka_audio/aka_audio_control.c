// The public calls: they fill the ring buffer and start and stop the output.
// Only this side opens and closes the sink, with the feed task idle.
#include <string.h>

#include "aka_audio_port.h"
#include "aka_audio_priv.h"
#include "aka_module.h"
#include "aka_shutdown.h"
#include "esp_log.h"
#include "sdkconfig.h"

#define BYTES_PER_KB 1024
#define WAIT_SLICE_MS 20
#define STALL_MS 500 // a stopping output that takes no data for this long is cut
#define MODULE_PRIORITY 200   // services: after the DAC driver
#define SHUTDOWN_PRIORITY 100 // stop audio

static const char *TAG = "audio";

audio_state_t audio_state;

static const aka_audio_sink_t *sink = &audio_i2s_sink;
static bool sink_open;
static bool quiesced;         // set by quiesce, ends a drain early
static bool quiesce_waiting;  // read while another call holds the control lock

static void control_lock(void)
{
    aka_audio_port_lock(AKA_AUDIO_LOCK_CONTROL);
}

static void control_unlock(void)
{
    aka_audio_port_unlock(AKA_AUDIO_LOCK_CONTROL);
}

static void state_lock(void)
{
    aka_audio_port_lock(AKA_AUDIO_LOCK_STATE);
}

static void state_unlock(void)
{
    aka_audio_port_unlock(AKA_AUDIO_LOCK_STATE);
}

const aka_audio_sink_t *audio_current_sink(void)
{
    return sink;
}

size_t audio_buffered_frames(void)
{
    state_lock();
    size_t level = (size_t)(audio_state.ring.head - audio_state.ring.tail);
    state_unlock();
    return level;
}

static bool feed_active(void)
{
    state_lock();
    bool active = audio_state.active;
    state_unlock();
    return active;
}

static void drop_buffered(void)
{
    state_lock();
    audio_state.ring.tail = audio_state.ring.head;
    audio_state.starved = false;
    state_unlock();
    aka_audio_port_signal_space();
}

// ---------------- start and stop, with the control lock held ----------------

// `request` is in place before the feed task sees the output, which it does at
// once: it has the higher priority.
static esp_err_t start_output(audio_request_t request)
{
    if (sink_open) {
        return ESP_OK;
    }
    audio_feed_reset();
    audio_i2s_set_flags(audio_state.flags);
    // Full speed first: the I2S clock is worked out from the running PLL.
    aka_audio_port_pm_lock(true);
    esp_err_t err = sink->open(sink->ctx, audio_state.rate, audio_state.bits);
    if (err != ESP_OK) {
        aka_audio_port_pm_lock(false);
        ESP_LOGE(TAG, "output open rc=%s", esp_err_to_name(err));
        return err;
    }
    sink_open = true;
    state_lock();
    audio_state.request = request;
    audio_state.starved = false;
    audio_state.clock_fault = false;
    audio_state.last_progress_ms = aka_audio_port_now_ms();
    audio_state.active = true;
    state_unlock();
    aka_audio_port_wake_feed();
    return ESP_OK;
}

static void set_request(audio_request_t request)
{
    state_lock();
    audio_state.request = request;
    state_unlock();
}

// Waits for the feed task to finish `request`. ESP_ERR_TIMEOUT if the sink took
// nothing for so long that the output had to be cut.
static esp_err_t wait_for_feed(audio_request_t request)
{
    esp_err_t result = ESP_OK;
    state_lock();
    uint32_t progress = audio_state.last_progress_ms;
    state_unlock();
    uint32_t since = aka_audio_port_now_ms();
    while (feed_active()) {
        aka_audio_port_wait_idle(WAIT_SLICE_MS);
        state_lock();
        uint32_t latest = audio_state.last_progress_ms;
        bool hurry = quiesce_waiting && request == AUDIO_REQ_DRAIN;
        state_unlock();
        if (hurry) {
            request = AUDIO_REQ_STOP;
            set_request(request);
        }
        if (latest != progress) {
            progress = latest;
            since = aka_audio_port_now_ms();
        } else if (aka_audio_port_now_ms() - since >= STALL_MS && request != AUDIO_REQ_ABORT) {
            request = AUDIO_REQ_ABORT; // the sink is stuck, e.g. no DAC clock
            set_request(request);
            since = aka_audio_port_now_ms();
            result = ESP_ERR_TIMEOUT;
        }
    }
    return result;
}

static esp_err_t stop_output(audio_request_t request)
{
    if (!sink_open) {
        return ESP_OK;
    }
    set_request(request);
    esp_err_t err = wait_for_feed(request);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "output stuck: cut off");
    }
    sink->close(sink->ctx);
    sink_open = false;
    aka_audio_port_pm_lock(false);
    return err;
}

static bool may_play(void)
{
    return audio_state.open && !audio_state.paused && !quiesced;
}

static void set_draining(bool draining)
{
    state_lock();
    audio_state.draining = draining;
    state_unlock();
    if (draining) {
        aka_audio_port_signal_space(); // a waiting writer gives up now
    }
}

// Plays out the ring buffer (unless paused) and stops. Writes are refused
// meanwhile, or a task that keeps writing would keep it from ever ending.
static esp_err_t drain_output(void)
{
    set_draining(true);
    esp_err_t err = ESP_OK;
    if (!sink_open && may_play() && audio_buffered_frames() > 0) {
        err = start_output(AUDIO_REQ_DRAIN); // shorter than the start level
    }
    esp_err_t stopped = stop_output(AUDIO_REQ_DRAIN);
    set_draining(false);
    return err != ESP_OK ? err : stopped;
}

// ---------------- writing ----------------

static size_t start_level(void)
{
    size_t level = (size_t)audio_state.rate * AUDIO_START_MS / 1000;
    return level < audio_state.ring.capacity ? level : audio_state.ring.capacity;
}

// Starts the output once enough is buffered, or `force` when the ring is full.
static esp_err_t start_if_ready(bool force)
{
    state_lock();
    size_t level = (size_t)(audio_state.ring.head - audio_state.ring.tail);
    bool wanted = may_play() && !audio_state.active && level > 0 &&
                  (force || level >= start_level());
    state_unlock();
    if (!wanted) {
        return ESP_OK;
    }
    control_lock();
    esp_err_t err = may_play() && audio_buffered_frames() > 0
                        ? start_output(AUDIO_REQ_NONE)
                        : ESP_OK;
    control_unlock();
    return err;
}

// Copies all `n` frames if there is room for them.
static esp_err_t try_copy(const int32_t *frames, size_t n, bool *copied)
{
    audio_ring_t *ring = &audio_state.ring;
    state_lock();
    bool open = audio_state.open && !audio_state.draining;
    uint64_t at = ring->head;
    size_t room = ring->capacity - (size_t)(ring->head - ring->tail);
    state_unlock();
    *copied = false;
    if (!open) {
        return ESP_ERR_INVALID_STATE;
    }
    if (room >= n) {
        audio_ring_copy_in(ring, at, frames, n);
        state_lock();
        ring->head = at + n;
        state_unlock();
        *copied = true;
    }
    return ESP_OK;
}

static esp_err_t write_chunk(const int32_t *frames, size_t n, uint32_t started,
                             uint32_t timeout_ms)
{
    for (;;) {
        bool copied = false;
        esp_err_t err = try_copy(frames, n, &copied);
        if (err != ESP_OK || copied) {
            return err;
        }
        err = start_if_ready(true); // full: nothing drains it while stopped
        if (err != ESP_OK) {
            return err;
        }
        uint32_t waited = aka_audio_port_now_ms() - started;
        if (waited >= timeout_ms) {
            return ESP_ERR_TIMEOUT;
        }
        uint32_t left = timeout_ms - waited;
        aka_audio_port_wait_space(left < WAIT_SLICE_MS ? left : WAIT_SLICE_MS);
    }
}

esp_err_t aka_audio_write(const int32_t *frames, size_t n, uint32_t timeout_ms)
{
    if (n == 0) {
        return ESP_OK;
    }
    if (frames == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    state_lock();
    bool open = audio_state.open;
    state_unlock();
    if (!open) {
        return ESP_ERR_INVALID_STATE;
    }
    uint32_t started = aka_audio_port_now_ms();
    for (size_t done = 0; done < n;) {
        size_t left = n - done;
        size_t chunk = left < audio_state.ring.capacity ? left : audio_state.ring.capacity;
        esp_err_t err =
            write_chunk(&frames[done * AKA_AUDIO_CHANNELS], chunk, started, timeout_ms);
        if (err != ESP_OK) {
            return err;
        }
        done += chunk;
    }
    return start_if_ready(false);
}

// ---------------- control ----------------

bool audio_format_supported(int rate, int bits)
{
    switch (rate) {
    case 44100:
    case 48000:
    case 88200:
    case 96000:
    case 176400:
    case 192000:
        return bits == 16 || bits == 24 || bits == 32;
    case 352800:
        return bits == 24;
    default:
        return false;
    }
}

esp_err_t aka_audio_open(int rate, int bits, int channels, uint32_t flags)
{
    if (!audio_format_supported(rate, bits) || channels != AKA_AUDIO_CHANNELS ||
        (flags & ~(AKA_AUDIO_BITPERFECT | AKA_AUDIO_DOP)) != 0 ||
        flags == AKA_AUDIO_DOP) { // nothing may be done to DoP samples
        return ESP_ERR_INVALID_ARG;
    }
    if (!audio_state.initialised) {
        return ESP_ERR_INVALID_STATE;
    }
    control_lock();
    esp_err_t err = ESP_OK;
    bool was_open = audio_state.open;
    bool same = was_open && rate == audio_state.rate && bits == audio_state.bits &&
                flags == audio_state.flags;
    if (was_open && !same) {
        err = drain_output();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "old stream not played out rc=%s", esp_err_to_name(err));
            err = ESP_OK; // the new format may well work
        }
        audio_crc_report(); // that playback has stopped
    }
    if (!same) {
        audio_crc_reset();
    }
    state_lock();
    audio_state.rate = rate;
    audio_state.bits = bits;
    audio_state.flags = flags;
    audio_state.open = true;
    audio_state.paused = false;
    quiesced = false;
    if (!same) {
        audio_state.ring.tail = audio_state.ring.head;
        audio_state.starved = false;
    }
    state_unlock();
    if (same && audio_buffered_frames() > 0) {
        err = start_output(AUDIO_REQ_NONE); // resumed from a pause
    }
    control_unlock();
    return err;
}

esp_err_t aka_audio_flush(void)
{
    control_lock();
    esp_err_t err = audio_state.open ? ESP_OK : ESP_ERR_INVALID_STATE;
    if (err == ESP_OK) {
        stop_output(AUDIO_REQ_STOP);
        drop_buffered();
    }
    control_unlock();
    return err;
}

esp_err_t aka_audio_close(void)
{
    control_lock();
    esp_err_t err = ESP_OK;
    if (audio_state.open) {
        err = drain_output();
        state_lock();
        audio_state.open = false;
        audio_state.paused = false;
        state_unlock();
        drop_buffered();
        audio_crc_report();
    }
    control_unlock();
    return err;
}

bool aka_audio_is_open(void)
{
    state_lock();
    bool open = audio_state.open;
    state_unlock();
    return open;
}

esp_err_t aka_audio_pause(bool pause)
{
    control_lock();
    esp_err_t err = audio_state.open ? ESP_OK : ESP_ERR_INVALID_STATE;
    if (err == ESP_OK) {
        state_lock();
        audio_state.paused = pause;
        quiesced = quiesced && pause;
        state_unlock();
        if (pause) {
            stop_output(AUDIO_REQ_STOP);
        } else if (audio_buffered_frames() > 0) {
            err = start_output(AUDIO_REQ_NONE);
        }
    }
    control_unlock();
    return err;
}

static void set_quiesce_waiting(bool waiting)
{
    state_lock();
    quiesce_waiting = waiting;
    state_unlock();
}

esp_err_t aka_audio_quiesce(void)
{
    if (!audio_state.initialised) {
        return ESP_OK;
    }
    set_quiesce_waiting(true); // a close() in progress stops draining
    control_lock();
    state_lock();
    quiesced = true;
    state_unlock();
    stop_output(AUDIO_REQ_STOP);
    set_quiesce_waiting(false);
    control_unlock();
    return ESP_OK;
}

esp_err_t aka_audio_restart(void)
{
    if (!audio_state.initialised) {
        return ESP_ERR_INVALID_STATE;
    }
    control_lock();
    stop_output(AUDIO_REQ_ABORT); // the clock may be gone: no fade
    esp_err_t err = aka_audio_port_dac_restart();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "dac restart rc=%s", esp_err_to_name(err));
    }
    state_lock();
    quiesced = err != ESP_OK; // the DAC may be at its defaults: stay silent
    state_unlock();
    if (err == ESP_OK && may_play() && audio_buffered_frames() > 0) {
        err = start_output(AUDIO_REQ_NONE);
    }
    control_unlock();
    return err;
}

esp_err_t aka_audio_set_sink(const aka_audio_sink_t *next)
{
    if (next != NULL && (next->open == NULL || next->write == NULL || next->close == NULL)) {
        return ESP_ERR_INVALID_ARG;
    }
    control_lock();
    bool was_playing = sink_open;
    stop_output(AUDIO_REQ_STOP);
    sink = next != NULL ? next : &audio_i2s_sink;
    esp_err_t err = was_playing && may_play() ? start_output(AUDIO_REQ_NONE) : ESP_OK;
    control_unlock();
    return err;
}

esp_err_t aka_audio_stats(aka_audio_stats_t *stats)
{
    if (stats == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    state_lock();
    uint64_t level = audio_state.ring.head - audio_state.ring.tail;
    *stats = (aka_audio_stats_t){
        .frames_out = audio_state.frames_out,
        .underruns = audio_state.underruns,
        .buffered_ms =
            audio_state.rate > 0 ? (uint32_t)(level * 1000 / (uint64_t)audio_state.rate) : 0,
    };
    state_unlock();
    return ESP_OK;
}

// ---------------- boot and power-off ----------------

esp_err_t audio_engine_init(size_t ring_bytes)
{
    if (audio_state.initialised) {
        return ESP_OK;
    }
    int32_t *data = aka_audio_port_alloc_ring(ring_bytes);
    if (data == NULL) {
        ESP_LOGE(TAG, "no PSRAM for the ring buffer");
        return ESP_ERR_NO_MEM;
    }
    audio_state.ring = (audio_ring_t){.data = data, .capacity = ring_bytes / AUDIO_FRAME_BYTES};
    esp_err_t err = aka_audio_port_start_tasks();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "tasks rc=%s", esp_err_to_name(err));
        return err;
    }
    audio_state.initialised = true;
    ESP_LOGI(TAG, "ring_kb=%u psram=1 feed core=1", (unsigned)(ring_bytes / BYTES_PER_KB));
    return ESP_OK;
}

static esp_err_t audio_init(void)
{
    return audio_engine_init((size_t)CONFIG_AKA_AUDIO_BUFFER_KB * BYTES_PER_KB);
}

AKA_MODULE(audio, audio_init, MODULE_PRIORITY);
AKA_SHUTDOWN(audio, aka_audio_quiesce, SHUTDOWN_PRIORITY);

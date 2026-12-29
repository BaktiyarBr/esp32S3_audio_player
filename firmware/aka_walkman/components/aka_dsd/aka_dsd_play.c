// The work behind the `dsd` command: one file from the card into the engine.
// An engine tap counts and checksums the frames of the file as they leave for
// the output, so the CRC covers the whole path. Plain C, tested on the host.
#include <inttypes.h>
#include <stdatomic.h>

#include "aka_audio.h"
#include "aka_dsd_port.h"
#include "aka_dsd_priv.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_crc.h"

#define BLOCK_FRAMES 2048
#define BUFFER_BYTES (BLOCK_FRAMES * AKA_DSD_CHANNELS * sizeof(int32_t))
#define WRITE_TIMEOUT_MS 5000
#define CRC_WORDS 100000u // one word is one channel of one frame

// Written by the feed task while the tap is added, read after its removal.
typedef struct {
    uint64_t seen;  // frames of the stream so far
    uint64_t start; // the file's frames are [start, end) of the stream
    uint64_t end;
    uint64_t frames; // of the file, sent to the output
    uint32_t words;  // of those, in the CRC
    uint32_t crc;
} meter_t;

// One file at a time: begin() fills it, run() empties it.
static struct {
    atomic_bool taken;
    aka_src_t *src;
    aka_dsd_stream_t *stream;
    int32_t *buffer;
    size_t got; // frames in `buffer`
    esp_err_t read_err;
    meter_t meter;
    bool tapped;
    uint32_t underruns; // of the engine when the file started
} session;

static void meter_tap(void *ctx, const int32_t *frames, size_t n)
{
    meter_t *meter = ctx;
    const uint64_t at = meter->seen;
    meter->seen += n;
    const uint64_t from = at > meter->start ? at : meter->start;
    const uint64_t to = meter->seen < meter->end ? meter->seen : meter->end;
    if (from >= to) {
        return;
    }
    meter->frames += to - from;
    uint64_t words = (to - from) * AKA_DSD_CHANNELS;
    words = words < CRC_WORDS - meter->words ? words : CRC_WORDS - meter->words;
    const int32_t *first = &frames[(from - at) * AKA_DSD_CHANNELS];
    meter->crc = esp_rom_crc32_le(meter->crc, (const uint8_t *)first,
                                  (uint32_t)(words * sizeof(*first)));
    meter->words += (uint32_t)words;
}

static uint32_t engine_underruns(void)
{
    aka_audio_stats_t stats = {0};
    (void)aka_audio_stats(&stats); // cannot fail with a valid pointer
    return stats.underruns;
}

static void remove_tap(void)
{
    if (!session.tapped) {
        return;
    }
    esp_err_t err = aka_audio_remove_tap(meter_tap, &session.meter);
    if (err != ESP_OK) {
        ESP_LOGW(AKA_DSD_TAG, "tap remove rc=%s", esp_err_to_name(err));
    }
    session.tapped = false;
}

static void release(void)
{
    remove_tap();
    heap_caps_free(session.buffer);
    session.buffer = NULL;
    if (session.stream != NULL) {
        aka_dsd_stream_close(session.stream);
        session.stream = NULL;
    }
    if (session.src != NULL) {
        session.src->close(session.src);
        session.src = NULL;
    }
}

// The file, its headers and its first block.
static esp_err_t load(const char *path, const char **why)
{
    esp_err_t err = aka_src_file_open(path, &session.src);
    if (err != ESP_OK) {
        return err;
    }
    err = aka_dsd_stream_open(session.src, &session.stream, why);
    if (err != ESP_OK) {
        return err;
    }
    session.buffer = heap_caps_malloc(BUFFER_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (session.buffer == NULL) {
        session.buffer = heap_caps_malloc(BUFFER_BYTES, MALLOC_CAP_DEFAULT);
    }
    if (session.buffer == NULL) {
        return ESP_ERR_NO_MEM;
    }
    session.read_err = aka_dsd_stream_read(session.stream, session.buffer, BLOCK_FRAMES,
                                           &session.got);
    if (session.got == 0) { // no sound at all
        return session.read_err != ESP_OK ? session.read_err : ESP_ERR_INVALID_SIZE;
    }
    return ESP_OK;
}

static void add_tap(const aka_dsd_info_t *info)
{
    const uint64_t start = aka_dsd_lead_frames(aka_dsd_carrier_rate(info));
    session.meter = (meter_t){.start = start, .end = start + aka_dsd_total_frames(info)};
    esp_err_t err = aka_audio_add_tap(meter_tap, &session.meter);
    session.tapped = err == ESP_OK;
    if (err != ESP_OK) { // it plays all the same, without count and CRC
        ESP_LOGW(AKA_DSD_TAG, "tap add rc=%s", esp_err_to_name(err));
    }
}

static esp_err_t start(const char *path, const char **why)
{
    esp_err_t err = load(path, why);
    if (err != ESP_OK) {
        return err;
    }
    const aka_dsd_info_t *info = aka_dsd_stream_info(session.stream);
    const uint32_t rate = aka_dsd_carrier_rate(info);
    session.underruns = engine_underruns();
    add_tap(info);
    err = aka_dsd_output_open(rate);
    if (err != ESP_OK) {
        return err;
    }
    ESP_LOGI(AKA_DSD_TAG, "dop rate=%" PRIu32 " channels=%d marker_ok=%d", rate, AKA_DSD_CHANNELS,
             aka_dsd_markers_ok(session.buffer, session.got) ? 1 : 0);
    return ESP_OK;
}

esp_err_t aka_dsd_play_begin(const char *path, const char **why)
{
    *why = NULL;
    const bool taken = atomic_exchange(&session.taken, true);
    if (taken || aka_dsd_port_audio_busy()) {
        if (!taken) {
            atomic_store(&session.taken, false);
        }
        *why = "audio is busy";
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = start(path, why);
    if (err != ESP_OK) {
        release();
        atomic_store(&session.taken, false);
    }
    return err;
}

// Writes the file into the open stream. Returns the first failed write.
static esp_err_t write_file(uint64_t *written)
{
    esp_err_t err = ESP_OK;
    while (session.got > 0 && err == ESP_OK) {
        err = aka_audio_write(session.buffer, session.got, WRITE_TIMEOUT_MS);
        if (err != ESP_OK) {
            break;
        }
        *written += session.got;
        session.got = 0;
        if (session.read_err == ESP_OK) {
            session.read_err = aka_dsd_stream_read(session.stream, session.buffer, BLOCK_FRAMES,
                                                   &session.got);
        }
    }
    return err;
}

static void report(esp_err_t output_err)
{
    if (session.read_err == ESP_ERR_INVALID_SIZE) {
        ESP_LOGE(AKA_DSD_TAG, "truncated");
    } else if (session.read_err != ESP_OK) {
        ESP_LOGE(AKA_DSD_TAG, "read failed rc=%s", esp_err_to_name(session.read_err));
    }
    if (output_err != ESP_OK) {
        ESP_LOGE(AKA_DSD_TAG, "output failed rc=%s", esp_err_to_name(output_err));
    }
    if (session.meter.words > 0) {
        ESP_LOGI(AKA_DSD_TAG, "crc32_first100k=%08" PRIx32, session.meter.crc);
    }
    ESP_LOGI(AKA_DSD_TAG, "done frames=%" PRIu64 " underruns=%" PRIu32, session.meter.frames,
             engine_underruns() - session.underruns);
}

void aka_dsd_play_run(void)
{
    uint64_t written = 0;
    esp_err_t err = write_file(&written);
    esp_err_t closed = err == ESP_OK ? aka_dsd_output_close(written) : aka_dsd_output_abort();
    remove_tap(); // before its numbers are read
    report(err != ESP_OK ? err : closed);
    release();
    atomic_store(&session.taken, false);
}

void aka_dsd_play_cancel(void)
{
    (void)aka_dsd_output_abort(); // it logs what fails
    release();
    atomic_store(&session.taken, false);
}

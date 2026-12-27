// The way in and out of DoP. The DAC changes mode only while it is muted and
// the engine's output is stopped:
//
//   in:  claim the engine, mute, set the format, DoP on, send DoP silence, and
//        once the DAC is receiving it, mute and unmute again
//   out: send DoP silence, mute while it plays, stop, DoP off, close
//
// A player also pauses and seeks. Both stop the output, muted first, and each
// time it starts again the DAC is muted until it receives DoP again.
//
// Samples are only ever passed on as they are: there is no maths on them. The
// volume is the DAC's own, which its driver puts on the DSD registers with every
// change of volume and again with every DoP switch.
//
// Plain C, tested on the host.
#include "aka_audio.h"
#include "aka_cs43131.h"
#include "aka_dsd_port.h"
#include "aka_dsd_priv.h"
#include "esp_log.h"

#define RATE_DOP64 (AKA_DSD_RATE_64 / AKA_DSD_BITS_PER_FRAME)
#define RATE_DOP128 (AKA_DSD_RATE_128 / AKA_DSD_BITS_PER_FRAME)
#define DOP_BITS 24
#define SILENCE_MS 200 // longer than the DMA holds, plus the waits below
#define LOCK_MS 50     // for the DAC to see DoP after the output started
#define RAMP_MS 20     // for the DAC's mute to take hold, while DoP still runs
#define DRAIN_LEFT_MS (SILENCE_MS / 2) // of the closing silence, when muting
#define DRAIN_STALL_MS 1000 // without any progress: the output is stuck
#define DRAIN_POLL_MS 10
// The driver asks for a failed format or DoP switch to be repeated: after one
// the DAC is left with the old settings or stays muted.
#define DAC_TRIES 3
#define WRITE_TIMEOUT_MS 5000
#define SILENCE_BLOCK 256

// One stream at a time, used by one task at a time.
static uint32_t rate;
static bool lead_owed; // the next write starts anew: DoP silence goes first
static bool paused;
static bool next_odd;  // the next frame after those written carries 0xFA
static bool dop_owed;  // DoP could not be switched off: no PCM until it is
static int32_t silence[SILENCE_BLOCK * AKA_DSD_CHANNELS];

static void keep_first(esp_err_t *first, esp_err_t err)
{
    if (*first == ESP_OK) {
        *first = err;
    }
}

static bool worth_repeating(esp_err_t err)
{
    return err != ESP_OK && err != ESP_ERR_INVALID_STATE && err != ESP_ERR_INVALID_ARG;
}

static esp_err_t report(const char *what, esp_err_t err)
{
    if (err != ESP_OK) {
        ESP_LOGE(AKA_DSD_TAG, "%s rc=%s", what, esp_err_to_name(err));
    }
    return err;
}

static esp_err_t dac_mute(bool mute)
{
    esp_err_t err = ESP_OK;
    int tries = 0;
    do {
        err = report(mute ? "dac mute" : "dac unmute", aka_cs43131_mute(mute));
    } while (worth_repeating(err) && ++tries < DAC_TRIES);
    return err;
}

static esp_err_t dac_format(int carrier)
{
    esp_err_t err = ESP_OK;
    int tries = 0;
    do {
        err = report("dac format", aka_cs43131_set_format(carrier, DOP_BITS));
    } while (worth_repeating(err) && ++tries < DAC_TRIES);
    return err;
}

static esp_err_t dac_dop(bool dop)
{
    esp_err_t err = ESP_OK;
    int tries = 0;
    do {
        err = report(dop ? "dac dop on" : "dac dop off", aka_cs43131_set_dop(dop));
    } while (worth_repeating(err) && ++tries < DAC_TRIES);
    return err;
}

uint32_t aka_dsd_lead_frames(uint32_t carrier_rate)
{
    return (uint32_t)((uint64_t)carrier_rate * SILENCE_MS / 1000);
}

// DoP silence numbered from `first`, so that the markers go on alternating.
static esp_err_t write_silence(uint64_t first)
{
    const uint32_t total = aka_dsd_lead_frames(rate);
    esp_err_t err = ESP_OK;
    for (uint32_t done = 0; err == ESP_OK && done < total; done += SILENCE_BLOCK) {
        const size_t n = total - done < SILENCE_BLOCK ? total - done : SILENCE_BLOCK;
        aka_dsd_fill_silence(silence, n, first + done);
        err = report("write", aka_audio_write(silence, n, WRITE_TIMEOUT_MS));
    }
    return err;
}

static esp_err_t enter_dop(void)
{
    esp_err_t err = dac_mute(true);
    if (err == ESP_OK) {
        err = dac_format((int)rate);
    }
    if (err == ESP_OK) {
        err = dac_dop(true);
    }
    return err;
}

// The engine unmutes when it starts its output, before the DAC has seen any
// DoP. So it is muted again until it has. A DAC that is still muted was not
// unmuted by the output (resume at boot loads a track into a silent one): it
// stays as it is.
static esp_err_t settle(void)
{
    if (aka_dsd_port_dac_muted()) {
        return ESP_OK;
    }
    esp_err_t err = dac_mute(true);
    if (err == ESP_OK) {
        aka_dsd_port_delay_ms(LOCK_MS);
        err = dac_mute(false);
    }
    return err;
}

// Writing the silence starts the output.
static esp_err_t start_silent(uint64_t first)
{
    esp_err_t err = write_silence(first);
    if (err == ESP_OK) {
        err = settle();
    }
    return err;
}

esp_err_t aka_dsd_output_prepare(uint32_t carrier_rate)
{
    if (carrier_rate != RATE_DOP64 && carrier_rate != RATE_DOP128) {
        return ESP_ERR_INVALID_ARG;
    }
    if (aka_dsd_port_audio_busy()) {
        return ESP_ERR_INVALID_STATE;
    }
    // First, so that nothing else starts a stream while the DAC changes.
    esp_err_t err = report("open", aka_audio_open((int)carrier_rate, DOP_BITS,
                                                  AKA_DSD_CHANNELS, AKA_AUDIO_BITPERFECT));
    if (err != ESP_OK) {
        return err;
    }
    rate = carrier_rate;
    lead_owed = true;
    paused = false;
    next_odd = false;
    err = enter_dop();
    if (err != ESP_OK) {
        (void)aka_dsd_output_abort(); // the first failure is the one to report
    }
    return err;
}

esp_err_t aka_dsd_output_open(uint32_t carrier_rate)
{
    esp_err_t err = aka_dsd_output_prepare(carrier_rate);
    if (err != ESP_OK) {
        return err;
    }
    lead_owed = false;
    err = start_silent(0);
    if (err != ESP_OK) {
        (void)aka_dsd_output_abort();
    }
    return err;
}

esp_err_t aka_dsd_output_abort(void)
{
    // A mute that fails does not stop the rest: the engine mutes as well.
    esp_err_t first = dac_mute(true);
    keep_first(&first, report("flush", aka_audio_flush())); // the output stops here
    const esp_err_t off = dac_dop(false);
    // A DAC that is off comes back in PCM: nothing is owed then.
    dop_owed = off != ESP_OK && off != ESP_ERR_INVALID_STATE;
    keep_first(&first, off);
    keep_first(&first, report("close", aka_audio_close()));
    return first;
}

// Waits until only the end of the closing silence is left in the ring buffer:
// the sound is out of the DMA buffers then, and DoP is still going. How long
// that takes depends on the size of the buffer, so only progress is timed.
static esp_err_t wait_for_silence(void)
{
    uint32_t level = UINT32_MAX;
    uint32_t stalled = 0;
    for (;;) {
        aka_audio_stats_t stats = {0};
        esp_err_t err = report("stats", aka_audio_stats(&stats));
        if (err != ESP_OK || stats.buffered_ms < DRAIN_LEFT_MS) {
            return err;
        }
        stalled = stats.buffered_ms < level ? 0 : stalled + DRAIN_POLL_MS;
        if (stalled >= DRAIN_STALL_MS) {
            return report("drain", ESP_ERR_TIMEOUT);
        }
        level = stats.buffered_ms;
        aka_dsd_port_delay_ms(DRAIN_POLL_MS);
    }
}

esp_err_t aka_dsd_output_close(uint64_t frames_written)
{
    // Numbered on from the lead-in and the file.
    esp_err_t first = write_silence(aka_dsd_lead_frames(rate) + frames_written);
    if (first == ESP_OK) {
        first = wait_for_silence();
    }
    keep_first(&first, aka_dsd_output_abort());
    return first;
}

// ---------------- for a player ----------------

static bool odd_marker(int32_t word)
{
    return (uint32_t)word >> 24 == 0xFAu;
}

// The silence in front of `frames` is numbered so that its markers lead into
// theirs. While paused it only goes into the buffer: resuming settles the DAC.
static esp_err_t lead_in(const int32_t *frames)
{
    const uint64_t first = odd_marker(frames[0]) ? 1 : 0;
    esp_err_t err = paused ? write_silence(first) : start_silent(first);
    lead_owed = err != ESP_OK;
    // Never ESP_ERR_TIMEOUT, which a caller of write() takes to mean "full".
    return err == ESP_OK ? ESP_OK : ESP_FAIL;
}

esp_err_t aka_dsd_output_write(const int32_t *frames, size_t n, uint32_t timeout_ms)
{
    if (frames == NULL || n == 0) {
        return n == 0 ? ESP_OK : ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = lead_owed ? lead_in(frames) : ESP_OK;
    if (err == ESP_OK) {
        err = aka_audio_write(frames, n, timeout_ms);
    }
    if (err == ESP_OK) {
        next_odd = !odd_marker(frames[(n - 1) * AKA_DSD_CHANNELS]);
    }
    return err;
}

esp_err_t aka_dsd_output_pause(bool pause)
{
    if (pause) {
        // Muted while DoP still runs. If that fails the engine mutes as it stops.
        if (dac_mute(true) == ESP_OK) {
            aka_dsd_port_delay_ms(RAMP_MS);
        }
        const esp_err_t err = report("pause", aka_audio_pause(true));
        paused = paused || err == ESP_OK;
        return err;
    }
    esp_err_t err = report("resume", aka_audio_pause(false)); // unmutes
    if (err == ESP_OK && !lead_owed) {
        err = settle();
        if (err != ESP_OK) {
            (void)report("pause", aka_audio_pause(true)); // stays paused, silent
        }
    }
    paused = paused && err != ESP_OK;
    return err;
}

esp_err_t aka_dsd_output_flush(void)
{
    (void)dac_mute(true); // the engine mutes as well
    lead_owed = true;
    return report("flush", aka_audio_flush());
}

esp_err_t aka_dsd_output_finish(void)
{
    // Nothing to play out: nothing written since the start or a flush, or paused.
    if (lead_owed || paused) {
        return aka_dsd_output_abort();
    }
    return aka_dsd_output_close(next_odd ? 1 : 0); // only the parity counts
}

esp_err_t aka_dsd_output_release(void)
{
    if (!dop_owed) {
        return ESP_OK;
    }
    esp_err_t err = dac_mute(true);
    if (err == ESP_OK) {
        err = dac_dop(false);
    }
    dop_owed = err != ESP_OK && err != ESP_ERR_INVALID_STATE;
    return err;
}

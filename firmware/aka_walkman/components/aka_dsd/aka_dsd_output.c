// The way in and out of DoP. The DAC changes mode only while it is muted and
// the engine's output is stopped:
//
//   in:  claim the engine, mute, set the format, DoP on, send DoP silence, and
//        once the DAC is receiving it, mute and unmute again
//   out: send DoP silence, mute while it plays, stop, DoP off, close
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

// The output starts while the silence is written, and the engine unmutes then,
// before the DAC has seen any DoP. So it is muted again until it has.
static esp_err_t start_silent(void)
{
    esp_err_t err = write_silence(0);
    if (err == ESP_OK) {
        err = dac_mute(true);
    }
    if (err == ESP_OK) {
        aka_dsd_port_delay_ms(LOCK_MS);
        err = dac_mute(false);
    }
    return err;
}

esp_err_t aka_dsd_output_open(uint32_t carrier_rate)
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
    err = enter_dop();
    if (err == ESP_OK) {
        err = start_silent();
    }
    if (err != ESP_OK) {
        (void)aka_dsd_output_abort(); // the first failure is the one to report
    }
    return err;
}

esp_err_t aka_dsd_output_abort(void)
{
    // A mute that fails does not stop the rest: the engine mutes as well.
    esp_err_t first = dac_mute(true);
    keep_first(&first, report("flush", aka_audio_flush())); // the output stops here
    keep_first(&first, dac_dop(false));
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

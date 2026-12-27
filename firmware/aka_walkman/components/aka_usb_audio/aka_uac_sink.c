// I2S0 as slave transmitter, as in aka_audio's own output (the DAC drives the
// clocks), with small DMA buffers. The DAC stays muted while it is set up, and
// its volume is set before it is unmuted.
#include <stdatomic.h>

#include "aka_cs43131.h"
#include "aka_uac_sink.h"
#include "board_pins.h"
#include "driver/i2s_std.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TAG "usb"
#define I2S_PORT I2S_NUM_0
// In slave mode the rate only sets the module clock, which samples the DAC's
// clocks: 8 times the bit clock given here, 120 MHz.
#define NOMINAL_RATE 234375
#define BCLK_DIVIDER 8
#define DMA_FRAMES 120
#define DMA_MS 15
#define SETTLE_MS 10
#define FRAME_BYTES (2 * sizeof(int32_t))
#define SILENT_DB (-80.0f)

static i2s_chan_handle_t channel; // NULL while closed
static size_t partial_bytes;      // of the next frame, already taken by the driver
static atomic_bool host_muted;
static _Atomic float volume_db = SILENT_DB;

static void warn(const char *what, esp_err_t err)
{
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "%s rc=%s", what, esp_err_to_name(err));
    }
}

static esp_err_t create_channel(int rate)
{
    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_PORT, I2S_ROLE_SLAVE);
    chan.dma_desc_num = (uint32_t)((rate * DMA_MS / 1000 + DMA_FRAMES - 1) / DMA_FRAMES);
    chan.dma_frame_num = DMA_FRAMES;
    chan.auto_clear = true; // silence, not repeats, if starved
    esp_err_t err = i2s_new_channel(&chan, &channel, NULL);
    if (err != ESP_OK) {
        channel = NULL;
        return err;
    }
    i2s_std_config_t config = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(NOMINAL_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT,
                                                        I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {.mclk = I2S_GPIO_UNUSED,
                     .bclk = PIN_I2S_BCLK,
                     .ws = PIN_I2S_LRCK,
                     .dout = PIN_I2S_DOUT,
                     .din = I2S_GPIO_UNUSED},
    };
    config.clk_cfg.clk_src = I2S_CLK_SRC_PLL_240M;
    config.clk_cfg.bclk_div = BCLK_DIVIDER;
    config.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_512;
    err = i2s_channel_init_std_mode(channel, &config);
    if (err == ESP_OK) {
        err = i2s_channel_enable(channel);
    }
    if (err != ESP_OK) {
        warn("i2s delete", i2s_del_channel(channel));
        channel = NULL;
    }
    return err;
}

static esp_err_t prepare_dac(int rate, int bits)
{
    esp_err_t err = aka_cs43131_mute(true);
    if (err == ESP_OK) {
        err = aka_cs43131_set_format((uint32_t)rate, (uint8_t)bits);
    }
    if (err == ESP_OK) {
        err = aka_cs43131_set_dop(false);
    }
    if (err == ESP_OK) {
        err = aka_cs43131_set_volume_db(atomic_load(&volume_db));
    }
    return err;
}

static void delete_channel(void)
{
    warn("i2s disable", i2s_channel_disable(channel));
    warn("i2s delete", i2s_del_channel(channel));
    channel = NULL;
}

// On failure nothing stays open (the engine does not call close then) and the
// DAC stays muted.
static esp_err_t sink_open(void *ctx, int rate, int bits)
{
    (void)ctx;
    esp_err_t err = prepare_dac(rate, bits);
    if (err == ESP_OK) {
        partial_bytes = 0;
        err = create_channel(rate);
    }
    if (err != ESP_OK) {
        return err;
    }
    vTaskDelay(pdMS_TO_TICKS(SETTLE_MS));
    err = atomic_load(&host_muted) ? ESP_OK : aka_cs43131_mute(false);
    if (err != ESP_OK) {
        delete_channel();
    }
    return err;
}

static esp_err_t sink_write(void *ctx, const int32_t *frames, size_t n, size_t *written,
                            uint32_t timeout_ms)
{
    (void)ctx;
    *written = 0;
    if (channel == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    size_t taken = 0;
    const uint8_t *data = (const uint8_t *)frames;
    const esp_err_t err = i2s_channel_write(channel, data + partial_bytes,
                                            n * FRAME_BYTES - partial_bytes, &taken, timeout_ms);
    const size_t total = partial_bytes + taken;
    *written = total / FRAME_BYTES;
    partial_bytes = total % FRAME_BYTES; // the rest of that frame goes next time
    return err;
}

static void sink_close(void *ctx)
{
    (void)ctx;
    if (channel == NULL) {
        return;
    }
    warn("dac mute", aka_cs43131_mute(true));
    vTaskDelay(pdMS_TO_TICKS(SETTLE_MS));
    delete_channel();
}

static const aka_audio_sink_t SINK = {
    .open = sink_open,
    .write = sink_write,
    .close = sink_close,
};

void aka_uac_sink_reset(void)
{
    atomic_store(&host_muted, false);
    atomic_store(&volume_db, SILENT_DB);
}

const aka_audio_sink_t *aka_uac_sink(void)
{
    return &SINK;
}

void aka_uac_sink_mute(bool muted)
{
    if (atomic_exchange(&host_muted, muted) != muted && channel != NULL) {
        warn("dac mute", aka_cs43131_mute(muted));
    }
}

void aka_uac_sink_volume(float db)
{
    atomic_store(&volume_db, db);
    warn("dac volume", aka_cs43131_set_volume_db(db));
}

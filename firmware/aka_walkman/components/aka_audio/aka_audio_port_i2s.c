// I2S0 as slave transmitter: the DAC drives the bit and word clocks.
#include "aka_audio_port.h"
#include "aka_audio_priv.h"
#include "board_pins.h"
#include "driver/i2s_std.h"
#include "esp_attr.h"
#include "esp_log.h"

#define I2S_PORT I2S_NUM_0
// At 352800 Hz the DAC sends 24-bit slots; every other rate has 32-bit slots.
#define RATE_24BIT_SLOTS 352800
// In slave mode the rate only sets the module clock, which samples the DAC's
// clocks: 8 times the bit clock given here. Both nominal rates give 120 MHz,
// the highest this source allows, whatever the real rate is.
#define NOMINAL_RATE_32BIT 234375
#define NOMINAL_RATE_24BIT 312500
#define BCLK_DIVIDER 8
#define PACKED_FRAME_BYTES 6 // two 24-bit samples

static const char *TAG = "audio";

static i2s_chan_handle_t channel; // NULL while closed
static bool packed24;
static bool first_write;
static size_t partial_bytes; // of the next frame, already taken by the driver
static volatile uint32_t underflows;
static uint8_t packed[AUDIO_BLOCK_FRAMES * PACKED_FRAME_BYTES]; // internal RAM

static bool IRAM_ATTR on_underflow(i2s_chan_handle_t handle, i2s_event_data_t *event, void *ctx)
{
    (void)handle;
    (void)event;
    (void)ctx;
    underflows = underflows + 1;
    return false;
}

static i2s_std_config_t make_config(int rate)
{
    bool narrow = rate == RATE_24BIT_SLOTS;
    i2s_data_bit_width_t width = narrow ? I2S_DATA_BIT_WIDTH_24BIT : I2S_DATA_BIT_WIDTH_32BIT;
    i2s_std_config_t config = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(narrow ? NOMINAL_RATE_24BIT : NOMINAL_RATE_32BIT),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(width, I2S_SLOT_MODE_STEREO),
        .gpio_cfg =
            {
                .mclk = I2S_GPIO_UNUSED,
                .bclk = PIN_I2S_BCLK,
                .ws = PIN_I2S_LRCK,
                .dout = PIN_I2S_DOUT,
                .din = I2S_GPIO_UNUSED,
            },
    };
    config.clk_cfg.clk_src = I2S_CLK_SRC_PLL_240M;
    config.clk_cfg.bclk_div = BCLK_DIVIDER;
    config.clk_cfg.mclk_multiple = narrow ? I2S_MCLK_MULTIPLE_384 : I2S_MCLK_MULTIPLE_512;
    return config;
}

// Deleted on close, so that no old audio is left in its buffers and the next
// open may pick another slot width.
static void delete_channel(void)
{
    esp_err_t err = i2s_del_channel(channel);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "i2s delete rc=%s", esp_err_to_name(err));
    }
    channel = NULL;
}

static esp_err_t create_channel(const i2s_std_config_t *config)
{
    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_PORT, I2S_ROLE_SLAVE);
    chan.dma_desc_num = AKA_AUDIO_DMA_BUFFERS;
    chan.dma_frame_num = AKA_AUDIO_DMA_FRAMES;
    chan.auto_clear = true; // silence, not repeats, if starved
    esp_err_t err = i2s_new_channel(&chan, &channel, NULL);
    if (err != ESP_OK) {
        channel = NULL;
        return err;
    }
    const i2s_event_callbacks_t callbacks = {.on_send_q_ovf = on_underflow};
    err = i2s_channel_init_std_mode(channel, config);
    if (err == ESP_OK) {
        err = i2s_channel_register_event_callback(channel, &callbacks, NULL);
    }
    if (err != ESP_OK) {
        delete_channel();
    }
    return err;
}

esp_err_t aka_audio_port_i2s_open(int rate, int bits)
{
    (void)bits; // samples are left-aligned; the DAC takes as many as it needs
    const i2s_std_config_t config = make_config(rate);
    esp_err_t err = create_channel(&config);
    if (err != ESP_OK) {
        return err;
    }
    packed24 = rate == RATE_24BIT_SLOTS;
    partial_bytes = 0;
    first_write = true;
    underflows = 0;
    err = i2s_channel_enable(channel);
    if (err != ESP_OK) {
        delete_channel();
    }
    return err;
}

// Little-endian, the top three bytes of every sample.
static void pack24(const int32_t *frames, size_t n)
{
    for (size_t i = 0; i < n * AKA_AUDIO_CHANNELS; i++) {
        uint32_t sample = (uint32_t)frames[i];
        packed[i * 3] = (uint8_t)(sample >> 8);
        packed[i * 3 + 1] = (uint8_t)(sample >> 16);
        packed[i * 3 + 2] = (uint8_t)(sample >> 24);
    }
}

esp_err_t aka_audio_port_i2s_write(const int32_t *frames, size_t n, size_t *written,
                                   uint32_t timeout_ms)
{
    *written = 0;
    if (channel == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (first_write) {
        // The DMA ran empty while the DAC was being unmuted: not an underrun.
        underflows = 0;
        first_write = false;
    }
    size_t frame_bytes = AUDIO_FRAME_BYTES;
    const uint8_t *data = (const uint8_t *)frames;
    if (packed24) {
        n = n < AUDIO_BLOCK_FRAMES ? n : AUDIO_BLOCK_FRAMES;
        pack24(frames, n);
        frame_bytes = PACKED_FRAME_BYTES;
        data = packed;
    }
    size_t taken = 0;
    esp_err_t err = i2s_channel_write(channel, data + partial_bytes,
                                      n * frame_bytes - partial_bytes, &taken, timeout_ms);
    size_t total = partial_bytes + taken;
    *written = total / frame_bytes;
    partial_bytes = total % frame_bytes; // the rest of that frame goes next time
    return err;
}

void aka_audio_port_i2s_close(void)
{
    if (channel == NULL) {
        return;
    }
    esp_err_t err = i2s_channel_disable(channel);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "i2s disable rc=%s", esp_err_to_name(err));
    }
    delete_channel();
}

uint32_t aka_audio_port_i2s_underflows(void)
{
    return underflows;
}

// The FAAD2 side of the AAC decoder. Plain C, tested on the host.
#include <string.h>

#include "aka_aac_priv.h"
#include "aka_faad.h"
#include "aka_stack.h"
#include "esp_log.h"
#include "neaacdec.h"

#define MAX_CHANNELS 8
// FAAD2 does not check every allocation it makes, so there has to be room for
// the largest set (HE-AAC v2, about 200 KB) before it starts.
#define HEADROOM_BYTES (512 * 1024)
// The deepest chain of FAAD2 calls (HE-AAC v2) takes about 94 KB.
#define STACK_BYTES (128 * 1024)

struct aka_faad {
    aka_stack_t *stack; // FAAD2 is initialised and run on it
    NeAACDecHandle handle;
    float *samples; // FAAD2's interleaved output, up to MAX_CHANNELS
    aka_faad_format_t format;
    unsigned left;  // the output channels that are kept
    unsigned right;
};

#define SAMPLES_BYTES (MAX_CHANNELS * AKA_FAAD_FRAMES_MAX * sizeof(float))

// The arguments and results of the two calls made on the deep stack.
typedef struct {
    aka_faad_t *faad;
    uint8_t *data;
    size_t len;
    bool adts;
    bool implicit_sbr;
    esp_err_t err;          // of the init
    NeAACDecFrameInfo info; // of the decode
} call_t;

static void call_init(void *arg)
{
    call_t *call = arg;
    NeAACDecHandle handle = call->faad->handle;
    NeAACDecConfigurationPtr settings = NeAACDecGetCurrentConfiguration(handle);
    settings->outputFormat = FAAD_FMT_FLOAT;
    settings->downMatrix = 0;
    settings->dontUpSampleImplicitSBR = !call->implicit_sbr;
    if (!NeAACDecSetConfiguration(handle, settings)) {
        call->err = ESP_FAIL;
        return;
    }
    unsigned long rate = 0;
    unsigned char channels = 0;
    const bool ready =
        call->adts ? NeAACDecInit(handle, call->data, call->len, &rate, &channels) >= 0
                   : NeAACDecInit2(handle, call->data, call->len, &rate, &channels) == 0;
    call->err = ready && rate > 0 ? ESP_OK : ESP_ERR_NOT_SUPPORTED;
}

static void call_decode(void *arg)
{
    call_t *call = arg;
    void *samples = call->faad->samples;
    NeAACDecDecode2(call->faad->handle, &call->info, call->data, call->len, &samples,
                    SAMPLES_BYTES);
}

esp_err_t aka_faad_open(uint8_t *config, size_t len, bool adts, bool implicit_sbr,
                        aka_faad_t **out)
{
    *out = NULL;
    void *headroom = aka_aac_alloc(HEADROOM_BYTES);
    if (headroom == NULL) {
        return ESP_ERR_NO_MEM;
    }
    heap_caps_free(headroom);
    aka_faad_t *faad = aka_aac_alloc(sizeof(*faad));
    if (faad == NULL) {
        return ESP_ERR_NO_MEM;
    }
    *faad = (aka_faad_t){
        .stack = aka_stack_create(STACK_BYTES),
        .handle = NeAACDecOpen(),
        .samples = aka_aac_alloc(SAMPLES_BYTES),
    };
    esp_err_t err = ESP_ERR_NO_MEM;
    if (faad->stack != NULL && faad->handle != NULL && faad->samples != NULL) {
        call_t call = {.faad = faad, .data = config, .len = len, .adts = adts,
                       .implicit_sbr = implicit_sbr};
        aka_stack_run(faad->stack, call_init, &call);
        err = call.err;
    }
    if (err != ESP_OK) {
        aka_faad_close(faad);
        return err;
    }
    *out = faad;
    return ESP_OK;
}

// The front pair if the stream says where it is, else the first two channels.
static void choose_channels(aka_faad_t *faad, const NeAACDecFrameInfo *info)
{
    faad->left = 0;
    faad->right = info->channels > 1 ? 1 : 0;
    if (info->channels <= 2) {
        return;
    }
    for (unsigned i = 0; i < info->channels; i++) {
        if (info->channel_position[i] == FRONT_CHANNEL_LEFT) {
            faad->left = i;
        } else if (info->channel_position[i] == FRONT_CHANNEL_RIGHT) {
            faad->right = i;
        }
    }
}

// Full scale is 1.0; louder peaks are clipped.
static int32_t to_s32(float sample)
{
    if (sample >= 1.0f) {
        return INT32_MAX;
    }
    if (sample > -1.0f) {
        return (int32_t)(sample * 2147483648.0f);
    }
    return sample <= -1.0f ? INT32_MIN : 0; // 0: not a number
}

esp_err_t aka_faad_decode(aka_faad_t *faad, uint8_t *packet, size_t len, int32_t *stereo,
                          size_t *frames)
{
    *frames = 0;
    call_t call = {.faad = faad, .data = packet, .len = len};
    aka_stack_run(faad->stack, call_decode, &call);
    const NeAACDecFrameInfo info = call.info;
    if (info.error != 0) {
        ESP_LOGD(AKA_AAC_TAG, "faad: %s", NeAACDecGetErrorMessage(info.error));
        return ESP_FAIL;
    }
    if (info.channels == 0 || info.channels > MAX_CHANNELS
        || info.samples > (unsigned long)info.channels * AKA_FAAD_FRAMES_MAX) {
        return ESP_FAIL;
    }
    faad->format = (aka_faad_format_t){
        .sample_rate = (uint32_t)info.samplerate,
        .sbr = info.sbr == SBR_UPSAMPLED || info.sbr == SBR_DOWNSAMPLED,
        .upsampled = info.sbr == NO_SBR_UPSAMPLED,
        .channels = info.channels,
    };
    choose_channels(faad, &info);
    const size_t count = info.samples / info.channels;
    for (size_t i = 0; i < count; i++) {
        stereo[i * 2] = to_s32(faad->samples[i * info.channels + faad->left]);
        stereo[i * 2 + 1] = to_s32(faad->samples[i * info.channels + faad->right]);
    }
    *frames = count;
    return ESP_OK;
}

const aka_faad_format_t *aka_faad_format(const aka_faad_t *faad)
{
    return &faad->format;
}

void aka_faad_reset(aka_faad_t *faad)
{
    // A count above 1 keeps FAAD2 from holding the packet's samples back.
    NeAACDecPostSeekReset(faad->handle, 2);
}

void aka_faad_close(aka_faad_t *faad)
{
    if (faad == NULL) {
        return;
    }
    if (faad->handle != NULL) {
        NeAACDecClose(faad->handle);
    }
    aka_stack_destroy(faad->stack);
    heap_caps_free(faad->samples);
    heap_caps_free(faad);
}

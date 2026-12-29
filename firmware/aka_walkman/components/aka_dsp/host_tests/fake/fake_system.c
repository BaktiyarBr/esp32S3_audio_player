#include <string.h>

#include "aka_cs43131.h"
#include "aka_dsp_port.h"
#include "aka_dsp_priv.h"
#include "fake_system.h"

fake_system_t fake;

void fake_system_reset(void)
{
    memset(&fake, 0, sizeof(fake));
}

void fake_tag(const char *name, float gain_db, float peak)
{
    for (size_t i = 0; i < FAKE_FILES_MAX; i++) {
        if (fake.files[i].name == NULL || strcmp(fake.files[i].name, name) == 0) {
            fake.files[i] = (fake_file_t){
                .name = name,
                .track = {.gain_db = gain_db, .peak = peak, .has_gain = true, .has_peak = true},
            };
            return;
        }
    }
}

esp_err_t aka_cs43131_set_volume_db(float db)
{
    if (fake.volume_err == ESP_OK) {
        fake.volume_db = db;
        fake.volume_writes++;
    }
    return fake.volume_err;
}

// Weak: a test that links the real engine gets its hook instead.
__attribute__((weak)) esp_err_t aka_audio_set_process(aka_audio_process_fn fn, void *ctx)
{
    (void)ctx;
    fake.process = fn;
    return ESP_OK;
}

// Weak, as above. False: sound is playing.
__attribute__((weak)) bool aka_audio_block_fades_in(void)
{
    return false;
}

esp_err_t aka_tags_read(const char *path, aka_tags_t *out)
{
    fake.tags_reads++;
    memset(out, 0, sizeof(*out));
    for (size_t i = 0; fake.tags_err == ESP_OK && i < FAKE_FILES_MAX; i++) {
        if (fake.files[i].name != NULL && strstr(path, fake.files[i].name) != NULL) {
            out->track_gain = fake.files[i].track;
            out->album_gain = fake.files[i].album;
        }
    }
    return fake.tags_err;
}

void aka_dsp_port_lock(void) {}
void aka_dsp_port_unlock(void) {}
void aka_dsp_port_shared_lock(void) {}
void aka_dsp_port_shared_unlock(void) {}

int64_t aka_dsp_port_now_us(void)
{
    fake.now_us += fake.tick_us;
    return fake.now_us;
}

esp_err_t aka_dsp_port_lookup_start(void)
{
    return fake.lookup_start_err;
}

// The lookup task runs at once, unless the test holds it back.
void aka_dsp_port_lookup_post(void)
{
    if (!fake.lookup_held) {
        aka_dsp_lookup_serve();
    }
}

void aka_dsp_port_lookup_done(void)
{
    fake.lookup_done = true;
}

bool aka_dsp_port_lookup_wait(uint32_t ms)
{
    if (fake.lookup_done) {
        fake.lookup_done = false;
        return true;
    }
    fake.waited_ms += ms;
    fake.now_us += (int64_t)ms * 1000;
    return false;
}

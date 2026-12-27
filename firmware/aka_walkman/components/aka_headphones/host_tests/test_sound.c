// A profile's bands and preamp, and the way back to the user's equaliser.
#include <stdio.h>
#include <string.h>

#include "aka_hp_sound.h"
#include "aka_settings.h"
#include "unity.h"

static struct {
    aka_dsp_band_t custom[AKA_DSP_BANDS];
    aka_dsp_preset_t preset;
    bool on;
    float loudest_preamp; // seen while the bands changed
    char hp_profile[64];
    char hp_eq_band[64];
    char eq_bands[64];
    int32_t hp_preamp, hp_eq_on, hp_eq_pre, hp_eq_held;
} fake;

void aka_setting_register(aka_setting_t *setting) { (void)setting; }

// The preamp the DAC's DSD volume was last told of.
static float dsd_preamp;

void aka_hp_dsd_follow_preamp(void) { dsd_preamp = aka_hp_preamp_db(); }

static bool abandoned; // a wake is no longer waited for
bool aka_hp_port_abandoned(void) { return abandoned; }

static int32_t *number_of(const char *key)
{
    return strcmp(key, "hp_preamp") == 0   ? &fake.hp_preamp
           : strcmp(key, "hp_eq_on") == 0  ? &fake.hp_eq_on
           : strcmp(key, "hp_eq_pre") == 0 ? &fake.hp_eq_pre
           : strcmp(key, "hp_eq_held") == 0 ? &fake.hp_eq_held
                                           : NULL;
}

static char *text_of(const char *key)
{
    return strcmp(key, "hp_profile") == 0   ? fake.hp_profile
           : strcmp(key, "hp_eq_band") == 0 ? fake.hp_eq_band
                                            : fake.eq_bands;
}

esp_err_t aka_settings_get_int(const char *key, int32_t *out)
{
    *out = *number_of(key);
    return ESP_OK;
}

esp_err_t aka_settings_set_int(const char *key, int32_t value)
{
    if (strcmp(key, "eq_preset") == 0) {
        fake.preset = (aka_dsp_preset_t)value;
    } else {
        *number_of(key) = value;
    }
    return ESP_OK;
}

esp_err_t aka_settings_get_str(const char *key, char *out, size_t size)
{
    snprintf(out, size, "%s", text_of(key));
    return ESP_OK;
}

esp_err_t aka_settings_set_str(const char *key, const char *value)
{
    snprintf(text_of(key), 64, "%s", value);
    return ESP_OK;
}

esp_err_t aka_dsp_set_eq_band(size_t index, const aka_dsp_band_t *band)
{
    fake.custom[index] = *band;
    fake.preset = AKA_DSP_PRESET_CUSTOM;
    if (aka_hp_preamp_db() > fake.loudest_preamp) {
        fake.loudest_preamp = aka_hp_preamp_db();
    }
    return ESP_OK;
}

esp_err_t aka_dsp_eq_band(size_t index, aka_dsp_band_t *out)
{
    *out = fake.custom[index];
    return ESP_OK;
}

esp_err_t aka_dsp_set_eq_preset(aka_dsp_preset_t preset)
{
    fake.preset = preset;
    return ESP_OK;
}

aka_dsp_preset_t aka_dsp_eq_preset(void) { return fake.preset; }
void aka_dsp_set_eq_enabled(bool on) { fake.on = on; }
bool aka_dsp_eq_enabled(void) { return fake.on; }

static const aka_hp_profile_t QUIET = {
    .name = "quiet", .preamp_db = -6.0f, .bands = 1, .band = {{100, 6, 1}}};
static const aka_hp_profile_t QUIETER = {
    .name = "quieter", .preamp_db = -12.0f, .bands = 1, .band = {{200, 12, 1}}};

void setUp(void)
{
    abandoned = false;
    aka_hp_sound_off();
    memset(&fake, 0, sizeof(fake));
    fake.preset = AKA_DSP_PRESET_WARM;
    fake.loudest_preamp = -100.0f;
    aka_hp_preamp_set(0.0f);
}

void tearDown(void) {}

static void test_use_and_off(void)
{
    aka_hp_sound_use(&QUIET);
    TEST_ASSERT_EQUAL(AKA_DSP_PRESET_CUSTOM, fake.preset);
    TEST_ASSERT_TRUE(fake.on);
    TEST_ASSERT_EQUAL_FLOAT(6, fake.custom[0].gain_db);
    TEST_ASSERT_EQUAL_FLOAT(0, fake.custom[1].gain_db);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, -6, aka_hp_preamp_db());
    TEST_ASSERT_EQUAL_STRING("quiet", fake.hp_profile);
    TEST_ASSERT_EQUAL(-60, fake.hp_preamp);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, -6, dsd_preamp);
    // The preamp was down before the first band changed.
    TEST_ASSERT_FLOAT_WITHIN(0.01f, -6, fake.loudest_preamp);

    aka_hp_sound_off();
    TEST_ASSERT_EQUAL(AKA_DSP_PRESET_WARM, fake.preset);
    TEST_ASSERT_FALSE(fake.on); // as it was
    TEST_ASSERT_EQUAL_FLOAT(0, aka_hp_preamp_db());
    TEST_ASSERT_EQUAL_STRING("", fake.hp_profile);
    TEST_ASSERT_EQUAL_FLOAT(0, dsd_preamp);
}

static void test_the_lower_preamp_covers_a_switch(void)
{
    aka_hp_sound_use(&QUIETER);
    fake.loudest_preamp = -100.0f;
    aka_hp_sound_use(&QUIET);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, -12, fake.loudest_preamp);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, -6, aka_hp_preamp_db());
    fake.loudest_preamp = -100.0f;
    aka_hp_sound_use(&QUIETER);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, -12, fake.loudest_preamp);
    aka_hp_sound_off(); // back to the equaliser from before both
    TEST_ASSERT_EQUAL(AKA_DSP_PRESET_WARM, fake.preset);
}

static void test_a_preset_picked_over_a_profile_is_kept(void)
{
    aka_hp_sound_use(&QUIET);
    fake.preset = AKA_DSP_PRESET_FLAT;
    // The preamp stays: without it the sound would get louder.
    TEST_ASSERT_FLOAT_WITHIN(0.01f, -6, aka_hp_preamp_db());
    aka_hp_sound_off();
    TEST_ASSERT_EQUAL(AKA_DSP_PRESET_FLAT, fake.preset);
    TEST_ASSERT_EQUAL_FLOAT(0, aka_hp_preamp_db());
}

static void test_off_brings_back_the_latest_own_equaliser(void)
{
    static const aka_hp_profile_t PREAMP_ONLY = {.name = "pre", .preamp_db = -3.0f};
    aka_hp_sound_use(&PREAMP_ONLY);
    fake.preset = AKA_DSP_PRESET_BASS; // changed with the preamp-only profile on
    aka_hp_sound_use(&QUIET);
    aka_hp_sound_off();
    TEST_ASSERT_EQUAL(AKA_DSP_PRESET_BASS, fake.preset);
}

static void test_eq_switched_off_over_a_profile_stays_off(void)
{
    aka_hp_sound_use(&QUIET);
    fake.on = false; // eq off
    aka_hp_sound_off();
    TEST_ASSERT_FALSE(fake.on);

}

static void test_bands_moved_over_a_profile_never_become_the_users(void)
{
    fake.preset = AKA_DSP_PRESET_CUSTOM;
    (void)aka_settings_set_str("eq_bands", "mine");
    aka_hp_sound_use(&QUIET);
    fake.custom[3].gain_db = 2; // a band moved
    (void)aka_settings_set_str("eq_bands", "profile's"); // as aka_settings records it
    aka_hp_sound_use(&QUIETER);
    aka_hp_sound_off();
    TEST_ASSERT_EQUAL_STRING("mine", fake.eq_bands);
    TEST_ASSERT_FALSE(fake.on);
}

static void test_a_boost_preamp_is_not_applied(void)
{
    static const aka_hp_profile_t BOOST = {
        .name = "boost", .preamp_db = 6.0f, .bands = 1, .band = {{100, -6, 1}}};
    aka_hp_sound_use(&BOOST);
    TEST_ASSERT_EQUAL_FLOAT(0, aka_hp_preamp_db());
}

static void test_restart_puts_the_preamp_back(void)
{
    aka_hp_sound_use(&QUIET);
    aka_hp_preamp_set(0.0f);
    dsd_preamp = 0;
    aka_hp_sound_restore();
    TEST_ASSERT_FLOAT_WITHIN(0.01f, -6, aka_hp_preamp_db());
    TEST_ASSERT_FLOAT_WITHIN(0.01f, -6, dsd_preamp);
}

// Sound is running that did not wait: no change may take attenuation away.
static void test_a_late_change_never_takes_the_preamp_off(void)
{
    aka_hp_sound_use(&QUIETER);
    abandoned = true;
    aka_hp_sound_use(&QUIET);
    TEST_ASSERT_FLOAT_WITHIN(0.05f, -12.0f, aka_hp_preamp_db());
    aka_hp_sound_off();
    TEST_ASSERT_FLOAT_WITHIN(0.05f, -12.0f, aka_hp_preamp_db());
    abandoned = false;
    aka_hp_sound_off(); // the next look takes it out
    TEST_ASSERT_EQUAL_FLOAT(0.0f, aka_hp_preamp_db());
}

static void test_a_late_change_may_turn_it_down(void)
{
    aka_hp_sound_use(&QUIET);
    abandoned = true;
    aka_hp_sound_use(&QUIETER);
    TEST_ASSERT_FLOAT_WITHIN(0.05f, -12.0f, aka_hp_preamp_db());
}

static void test_louder_means_less_preamp(void)
{
    TEST_ASSERT_FALSE(aka_hp_sound_louder(NULL)); // nothing in force
    aka_hp_sound_use(&QUIET);
    TEST_ASSERT_TRUE(aka_hp_sound_louder(NULL));
    TEST_ASSERT_FALSE(aka_hp_sound_louder(&QUIET));
    TEST_ASSERT_FALSE(aka_hp_sound_louder(&QUIETER));
    aka_hp_sound_use(&QUIETER);
    TEST_ASSERT_TRUE(aka_hp_sound_louder(&QUIET));
}

static void test_preamp_samples(void)
{
    int32_t frames[4] = {1000000, -1000000, INT32_MAX, INT32_MIN};
    aka_hp_preamp_apply(frames, 2);
    TEST_ASSERT_EQUAL_INT32(1000000, frames[0]); // no preamp: untouched
    aka_hp_preamp_set(-6.0206f);
    aka_hp_preamp_apply(frames, 1);
    TEST_ASSERT_INT32_WITHIN(10, 500000, frames[0]);
    TEST_ASSERT_INT32_WITHIN(10, -500000, frames[1]);
    aka_hp_preamp_set(12.0f);
    aka_hp_preamp_apply(&frames[2], 1);
    TEST_ASSERT_EQUAL_INT32(INT32_MAX, frames[2]); // saturates, no wrap
    TEST_ASSERT_EQUAL_INT32(INT32_MIN, frames[3]);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_use_and_off);
    RUN_TEST(test_the_lower_preamp_covers_a_switch);
    RUN_TEST(test_a_preset_picked_over_a_profile_is_kept);
    RUN_TEST(test_off_brings_back_the_latest_own_equaliser);
    RUN_TEST(test_eq_switched_off_over_a_profile_stays_off);
    RUN_TEST(test_bands_moved_over_a_profile_never_become_the_users);
    RUN_TEST(test_a_boost_preamp_is_not_applied);
    RUN_TEST(test_restart_puts_the_preamp_back);
    RUN_TEST(test_a_late_change_never_takes_the_preamp_off);
    RUN_TEST(test_a_late_change_may_turn_it_down);
    RUN_TEST(test_louder_means_less_preamp);
    RUN_TEST(test_preamp_samples);
    return UNITY_END();
}

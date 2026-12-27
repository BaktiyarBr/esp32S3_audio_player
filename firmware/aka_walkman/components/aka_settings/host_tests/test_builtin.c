// What the saved settings do to the devices, above all to the loudness, and how
// changes made elsewhere are noticed (FR-1, FR-4).
#include <stdio.h>
#include <string.h>

#include "aka_cs43131.h"
#include "aka_queue.h"
#include "aka_settings.h"
#include "aka_settings_builtin.h"
#include "aka_settings_eq.h"
#include "aka_settings_priv.h"
#include "fake_settings.h"
#include "host_log.h"
#include "unity.h"

void setUp(void)
{
    fake_store_reset();
    fake_devices_reset();
    fake_play_reset();
    aka_settings_store_reset();
    aka_settings_builtin_reset();
    aka_settings_state_reset();
    aka_host_log_reset();
}

void tearDown(void) {}

static void test_the_saved_volume_is_applied_at_boot(void)
{
    fake_nvs_put_int("volume", 85);
    aka_settings_builtin_apply();
    TEST_ASSERT_EQUAL(85, fake_devices.volume);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_HIGH, fake_devices.gain);
}

static void assert_boot_volume_is_30(void)
{
    fake_devices_reset();
    fake_devices.volume = 99; // whatever was there
    aka_settings_store_reset();
    aka_settings_builtin_reset();
    aka_settings_builtin_apply();
    TEST_ASSERT_EQUAL(30, fake_devices.volume);
}

static void test_a_missing_damaged_or_wild_volume_is_30(void)
{
    assert_boot_volume_is_30(); // missing

    fake_nvs_put_int("volume", 101);
    assert_boot_volume_is_30();
    fake_nvs_put_int("volume", -1);
    assert_boot_volume_is_30();
    fake_nvs_put_int("volume", INT32_MAX);
    assert_boot_volume_is_30();
    fake_nvs_put_str("volume", "100"); // another type
    assert_boot_volume_is_30();

    fake_nvs_put_int("volume", 100);
    fake_store.read_error = ESP_FAIL;
    assert_boot_volume_is_30();
    fake_store.open_error = ESP_FAIL;
    assert_boot_volume_is_30();
}

static void test_a_volume_the_dac_did_not_take_is_kept_and_tried_again(void)
{
    fake_nvs_put_int("volume", 12);
    fake_devices.volume_error = ESP_ERR_INVALID_STATE;
    aka_settings_builtin_apply();
    for (int i = 0; i < 25; i++) {
        aka_settings_builtin_observe();
    }
    TEST_ASSERT_EQUAL(12, aka_settings_int("volume", -1)); // not overwritten by 30

    fake_devices.volume_error = ESP_OK;
    for (int i = 0; i < 10; i++) {
        aka_settings_builtin_observe();
    }
    TEST_ASSERT_EQUAL(12, fake_devices.volume);
}

static void test_changes_made_elsewhere_are_saved(void)
{
    aka_settings_builtin_apply();
    fake_store.events = 0;
    aka_settings_builtin_observe();
    TEST_ASSERT_EQUAL(0, fake_store.events); // nothing changed, nothing written
    TEST_ASSERT_FALSE(fake_nvs_has("volume"));

    fake_devices.volume = 22; // the knob
    fake_devices.rg = 2;      // the console
    fake_devices.eq_on = false;
    fake_devices.preset = AKA_DSP_PRESET_BASS;
    aka_queue_set_repeat(AKA_REPEAT_ALL);
    aka_queue_set_shuffle(true, 1);
    aka_settings_gapless_was(false);
    aka_settings_builtin_observe();

    aka_settings_store_reset(); // from NVS
    TEST_ASSERT_EQUAL(22, aka_settings_int("volume", -1));
    TEST_ASSERT_EQUAL(2, aka_settings_int("rg", -1));
    TEST_ASSERT_EQUAL(0, aka_settings_int("eq_on", -1));
    TEST_ASSERT_EQUAL(AKA_DSP_PRESET_BASS, aka_settings_int("eq_preset", -1));
    TEST_ASSERT_EQUAL(AKA_REPEAT_ALL, aka_settings_int("repeat", -1));
    TEST_ASSERT_EQUAL(1, aka_settings_int("shuffle", -1));
    TEST_ASSERT_EQUAL(0, aka_settings_int("gapless", -1));
}

static void test_custom_bands_come_back_and_the_chosen_preset_stays(void)
{
    aka_settings_builtin_apply();
    const aka_dsp_band_t band = {.hz = 31.5f, .gain_db = -4.5f, .q = 1.41f};
    TEST_ASSERT_EQUAL(ESP_OK, aka_dsp_set_eq_band(2, &band)); // as `eq band` does
    aka_settings_builtin_observe();
    TEST_ASSERT_EQUAL(ESP_OK, aka_settings_set_int("eq_preset", AKA_DSP_PRESET_WARM));

    fake_devices_reset();
    aka_settings_store_reset();
    aka_settings_builtin_reset();
    aka_settings_builtin_apply();

    TEST_ASSERT_FLOAT_WITHIN(0.01f, 31.5f, fake_devices.bands[2].hz);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, -4.5f, fake_devices.bands[2].gain_db);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.41f, fake_devices.bands[2].q);
    TEST_ASSERT_EQUAL(AKA_DSP_PRESET_WARM, fake_devices.preset);
}

static void test_bands_that_are_not_ten_bands_are_ignored(void)
{
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_settings_eq_apply("10000,0,100;"));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_settings_eq_apply("nonsense"));
    TEST_ASSERT_EQUAL(AKA_DSP_PRESET_FLAT, fake_devices.preset);
}

static void test_bands_that_cannot_be_set_are_refused_and_change_nothing(void)
{
    aka_settings_builtin_apply();
    const aka_dsp_band_t band = {.hz = 1000.0f, .gain_db = 3.0f, .q = 1.0f};
    TEST_ASSERT_EQUAL(ESP_OK, aka_dsp_set_eq_band(0, &band));
    aka_settings_builtin_observe();
    static char before[AKA_SETTING_TEXT_MAX];
    static char after[AKA_SETTING_TEXT_MAX];
    TEST_ASSERT_EQUAL(ESP_OK, aka_settings_get_str("eq_bands", before, sizeof(before)));
    fake_devices.preset = AKA_DSP_PRESET_FLAT;

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_settings_set_str("eq_bands", "typo"));
    // Nine good bands and a tenth that is 99 dB.
    static char one_bad[AKA_SETTING_TEXT_MAX];
    size_t used = 0;
    for (int i = 0; i < 9; i++) {
        used += (size_t)snprintf(one_bad + used, sizeof(one_bad) - used, "5000,10,100;");
    }
    snprintf(one_bad + used, sizeof(one_bad) - used, "5000,990,100;");
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_settings_set_str("eq_bands", one_bad));

    TEST_ASSERT_EQUAL(ESP_OK, aka_settings_get_str("eq_bands", after, sizeof(after)));
    TEST_ASSERT_EQUAL_STRING(before, after);
    TEST_ASSERT_EQUAL(AKA_DSP_PRESET_FLAT, fake_devices.preset);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 1000.0f, fake_devices.bands[0].hz);
}

static void test_set_applies_at_once(void)
{
    aka_settings_builtin_apply();
    TEST_ASSERT_EQUAL(ESP_OK, aka_settings_set_int("gain", AKA_CS43131_GAIN_LOW));
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW, fake_devices.gain);
    TEST_ASSERT_EQUAL(ESP_OK, aka_settings_set_int("contrast", 55));
    TEST_ASSERT_EQUAL(55, fake_devices.contrast);
    TEST_ASSERT_EQUAL(ESP_OK, aka_settings_set_int("shuffle", 1));
    TEST_ASSERT_TRUE(aka_queue_shuffle());
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_settings_set_int("volume", 101));
    TEST_ASSERT_EQUAL(30, fake_devices.volume);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_saved_volume_is_applied_at_boot);
    RUN_TEST(test_a_missing_damaged_or_wild_volume_is_30);
    RUN_TEST(test_a_volume_the_dac_did_not_take_is_kept_and_tried_again);
    RUN_TEST(test_changes_made_elsewhere_are_saved);
    RUN_TEST(test_custom_bands_come_back_and_the_chosen_preset_stays);
    RUN_TEST(test_bands_that_are_not_ten_bands_are_ignored);
    RUN_TEST(test_bands_that_cannot_be_set_are_refused_and_change_nothing);
    RUN_TEST(test_set_applies_at_once);
    return UNITY_END();
}

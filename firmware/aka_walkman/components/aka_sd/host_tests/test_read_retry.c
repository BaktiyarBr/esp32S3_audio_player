// A fake block device that fails a set number of times.
#include <string.h>

#include "aka_sd_priv.h"
#include "esp_event.h"
#include "host_log.h"
#include "unity.h"

typedef struct {
    int failures_left;
    esp_err_t error;
    int reads;
    int slow_downs;
    int gave_ups;
} fake_dev_t;

static esp_err_t fake_read(void *ctx, void *dst, uint32_t sector, uint32_t count)
{
    (void)dst;
    (void)sector;
    (void)count;
    fake_dev_t *fake = ctx;
    fake->reads++;
    if (fake->failures_left > 0) {
        fake->failures_left--;
        return fake->error;
    }
    return ESP_OK;
}

static void fake_slow_down(void *ctx)
{
    ((fake_dev_t *)ctx)->slow_downs++;
}

static void fake_gave_up(void *ctx)
{
    ((fake_dev_t *)ctx)->gave_ups++;
}

static esp_err_t read_from(fake_dev_t *fake)
{
    const aka_sd_blockdev_t dev = {
        .read = fake_read, .slow_down = fake_slow_down, .gave_up = fake_gave_up, .ctx = fake};
    char sector[512];
    return aka_sd_read_retry(&dev, sector, 0, 1);
}

static bool logged(const char *text)
{
    return strstr(aka_host_log_text(), text) != NULL;
}

void setUp(void)
{
    fake_events_reset();
    aka_host_log_reset();
}

void tearDown(void) {}

static void test_two_failures_then_success(void)
{
    fake_dev_t fake = {.failures_left = 2, .error = ESP_ERR_TIMEOUT};

    TEST_ASSERT_EQUAL_INT(ESP_OK, read_from(&fake));

    TEST_ASSERT_EQUAL_INT(3, fake.reads);
    TEST_ASSERT_TRUE(logged("sd: read error rc=ESP_ERR_TIMEOUT retry=1"));
    TEST_ASSERT_TRUE(logged("sd: read error rc=ESP_ERR_TIMEOUT retry=2"));
    TEST_ASSERT_FALSE(logged("retry=3"));
    TEST_ASSERT_EQUAL_INT(0, fake_event_count(AKA_EVENT_SD_ERROR));
    TEST_ASSERT_EQUAL_INT(0, fake.gave_ups);
}

static void test_four_failures_post_the_error(void)
{
    fake_dev_t fake = {.failures_left = 4, .error = ESP_ERR_TIMEOUT};

    TEST_ASSERT_EQUAL_INT(ESP_ERR_TIMEOUT, read_from(&fake));

    TEST_ASSERT_EQUAL_INT(4, fake.reads); // the read and 3 retries
    TEST_ASSERT_TRUE(logged("sd: read error rc=ESP_ERR_TIMEOUT retry=3"));
    TEST_ASSERT_FALSE(logged("retry=4"));
    TEST_ASSERT_EQUAL_INT(1, fake_event_count(AKA_EVENT_SD_ERROR));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_TIMEOUT, fake_event_last_err(AKA_EVENT_SD_ERROR));
    TEST_ASSERT_EQUAL_INT(1, fake.gave_ups);
    TEST_ASSERT_EQUAL_INT(0, fake.slow_downs);
}

static void test_crc_errors_slow_the_clock_before_each_retry(void)
{
    fake_dev_t fake = {.failures_left = 2, .error = ESP_ERR_INVALID_CRC};

    TEST_ASSERT_EQUAL_INT(ESP_OK, read_from(&fake));

    TEST_ASSERT_EQUAL_INT(2, fake.slow_downs);
}

static void test_clock_steps(void)
{
    TEST_ASSERT_EQUAL_UINT32(20000, aka_sd_lower_khz(40000));
    TEST_ASSERT_EQUAL_UINT32(10000, aka_sd_lower_khz(20000));
    TEST_ASSERT_EQUAL_UINT32(10000, aka_sd_lower_khz(10000));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_two_failures_then_success);
    RUN_TEST(test_four_failures_post_the_error);
    RUN_TEST(test_crc_errors_slow_the_clock_before_each_retry);
    RUN_TEST(test_clock_steps);
    return UNITY_END();
}

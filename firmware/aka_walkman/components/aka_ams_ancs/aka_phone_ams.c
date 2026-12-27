// Subscribes to the iPhone's player, queue and track, and passes what comes on
// to the session.
#include "aka_phone_priv.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "ams";

static const uint8_t NOTIFY_ON[] = {1, 0};
// Each: the entity and the attributes that are wanted.
static const uint8_t PLAYER[] = {0, 0, 1, 2};    // name, playback, volume
static const uint8_t QUEUE[] = {1, 0, 1, 2, 3};  // index, count, shuffle, repeat
static const uint8_t TRACK[] = {2, 0, 1, 2, 3};  // artist, album, title, duration

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

void aka_phone_ams_publish(aka_phone_t *phone)
{
    aka_ams_session_info(&phone->ams, now_ms(), &phone->info);
    aka_phone_publish(&phone->info);
}

void aka_phone_ams_start(aka_phone_t *phone)
{
    const aka_phone_chr_t *update = &phone->gatt.chr[AKA_PHONE_AMS_UPDATE];
    const aka_phone_chr_t *command = &phone->gatt.chr[AKA_PHONE_AMS_COMMAND];
    if (update->value == 0 || update->config == 0) {
        ESP_LOGI(TAG, "not offered");
        return;
    }
    bool queued = true;
    if (command->config != 0) {
        queued = aka_phone_gatt_write(command->config, AKA_PHONE_WRITE_SUBSCRIBE, NOTIFY_ON,
                                      sizeof(NOTIFY_ON));
    }
    queued = queued &&
             aka_phone_gatt_write(update->config, AKA_PHONE_WRITE_SUBSCRIBE, NOTIFY_ON,
                                  sizeof(NOTIFY_ON)) &&
             aka_phone_gatt_write(update->value, AKA_PHONE_WRITE_ENTITY, PLAYER,
                                  sizeof(PLAYER)) &&
             aka_phone_gatt_write(update->value, AKA_PHONE_WRITE_ENTITY, QUEUE,
                                  sizeof(QUEUE)) &&
             aka_phone_gatt_write(update->value, AKA_PHONE_WRITE_ENTITY, TRACK, sizeof(TRACK));
    if (!queued) {
        ESP_LOGW(TAG, "subscribe: queue full");
        return;
    }
    ESP_LOGI(TAG, "subscribing");
}

void aka_phone_ams_notified(aka_phone_t *phone, uint16_t handle, const uint8_t *data,
                            size_t length)
{
    if (handle == phone->gatt.chr[AKA_PHONE_AMS_COMMAND].value) {
        phone->offered = aka_ams_commands(data, length);
        ESP_LOGI(TAG, "commands=0x%x", (unsigned)phone->offered);
    } else if (handle == phone->gatt.chr[AKA_PHONE_AMS_UPDATE].value &&
               aka_ams_apply(&phone->ams, data, length, now_ms())) {
        aka_phone_ams_publish(phone);
    }
}

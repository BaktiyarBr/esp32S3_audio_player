// Mount state: what to try, what to log and which events to post. The hardware
// is behind aka_sd_port.h, so the host tests run this unchanged.
#include <inttypes.h>
#include <stdatomic.h>

#include "aka_sd.h"
#include "aka_sd_port.h"
#include "aka_sd_priv.h"
#include "aka_shutdown.h"
#include "esp_log.h"

#define ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))
// A card being pushed in can fail at first; a damaged one fails for good.
#define MAX_FAILED_PROBES 3

// Last outcome logged, so that the poll does not repeat itself every 2 s.
typedef enum {
    OUTCOME_NONE,
    OUTCOME_MOUNTED,
    OUTCOME_NO_CARD,
    OUTCOME_UNSUPPORTED,
    OUTCOME_FAILED,
} outcome_t;

static atomic_bool mounted;
static bool wanted;           // guarded by the port lock
static outcome_t last_logged; // guarded by the port lock
static int failed_probes;     // in a row, guarded by the port lock

// Widest bus first. The card init raises the clock to 40 MHz only if the card
// supports high speed; signal errors step down.
static esp_err_t open_card(void)
{
    static const int widths[] = {4, 1};
    static const uint32_t clocks[] = {AKA_SD_KHZ_HIGH, AKA_SD_KHZ_DEFAULT, AKA_SD_KHZ_LOW};
    esp_err_t err = ESP_FAIL;
    for (size_t w = 0; w < ARRAY_LEN(widths); w++) {
        for (size_t c = 0; c < ARRAY_LEN(clocks); c++) {
            err = aka_sd_port_card_open(widths[w], clocks[c]);
            if (err == ESP_OK) {
                return ESP_OK;
            }
            if (!aka_sd_is_signal_error(err)) {
                break;
            }
        }
    }
    return err == ESP_ERR_TIMEOUT ? ESP_ERR_NOT_FOUND : err;
}

static outcome_t outcome_of(esp_err_t err)
{
    switch (err) {
    case ESP_OK: return OUTCOME_MOUNTED;
    case ESP_ERR_NOT_FOUND: return OUTCOME_NO_CARD;
    case ESP_ERR_NOT_SUPPORTED: return OUTCOME_UNSUPPORTED;
    default: return OUTCOME_FAILED;
    }
}

static void report(esp_err_t err, const aka_sd_card_info_t *info)
{
    switch (outcome_of(err)) {
    case OUTCOME_MOUNTED:
        ESP_LOGI(AKA_SD_TAG, "mounted fs=%s size_mb=%" PRIu32 " bus=%dbit khz=%" PRIu32,
                 info->exfat ? "exFAT" : "FAT", info->size_mb, info->bus_width, info->khz);
        aka_sd_post(AKA_EVENT_SD_MOUNTED, ESP_OK);
        break;
    case OUTCOME_NO_CARD:
        ESP_LOGW(AKA_SD_TAG, "no card");
        break;
    case OUTCOME_UNSUPPORTED:
        ESP_LOGE(AKA_SD_TAG, "unsupported fs");
        aka_sd_post(AKA_EVENT_SD_ERROR, err);
        break;
    default:
        ESP_LOGE(AKA_SD_TAG, "mount failed rc=%s", esp_err_to_name(err));
        aka_sd_post(AKA_EVENT_SD_ERROR, err);
        break;
    }
}

// Call with the port lock held. A probe by the poll only logs news.
static esp_err_t mount_locked(bool probe)
{
    aka_sd_card_info_t info = {0};
    esp_err_t err = open_card();
    if (err == ESP_OK) {
        err = aka_sd_port_fs_mount(&info);
        if (err != ESP_OK) {
            aka_sd_port_close();
        }
    }
    atomic_store(&mounted, err == ESP_OK);
    if (!probe || outcome_of(err) != last_logged) {
        last_logged = outcome_of(err);
        report(err, &info);
    }
    return err;
}

// One look for a card to mount, with the port lock held. A card that cannot be
// used is left alone until it is pulled, or every probe would log it again.
static void probe_locked(void)
{
    if (!aka_sd_port_card_answers()) {
        last_logged = OUTCOME_NO_CARD; // whatever comes next is news
        failed_probes = 0;
    } else if (last_logged != OUTCOME_UNSUPPORTED && failed_probes < MAX_FAILED_PROBES) {
        const esp_err_t err = mount_locked(true); // logged there
        // The card answered, so a time-out here counts against it too.
        failed_probes = err == ESP_OK ? 0 : failed_probes + 1;
    }
}

esp_err_t aka_sd_mount(void)
{
    aka_sd_port_lock();
    wanted = true;
    failed_probes = 0;
    esp_err_t err = atomic_load(&mounted) ? ESP_OK : mount_locked(false);
    aka_sd_port_unlock();
    return err;
}

esp_err_t aka_sd_unmount(void)
{
    aka_sd_port_lock();
    wanted = false;
    esp_err_t err = ESP_OK;
    if (atomic_load(&mounted)) {
        err = aka_sd_port_flush();
        if (err != ESP_OK) {
            ESP_LOGE(AKA_SD_TAG, "flush rc=%s", esp_err_to_name(err));
        }
        aka_sd_port_close();
        atomic_store(&mounted, false);
        ESP_LOGI(AKA_SD_TAG, "unmounted");
    }
    aka_sd_port_unlock();
    return err;
}

bool aka_sd_is_mounted(void)
{
    return atomic_load(&mounted);
}

void aka_sd_poll(void)
{
    aka_sd_port_lock();
    if (atomic_load(&mounted)) {
        if (!aka_sd_port_card_present()) {
            atomic_store(&mounted, false);
            aka_sd_port_close();
            ESP_LOGW(AKA_SD_TAG, "card removed");
            last_logged = OUTCOME_NO_CARD;
            aka_sd_post(AKA_EVENT_SD_REMOVED, ESP_ERR_NOT_FOUND);
        }
    } else if (wanted) {
        aka_sd_port_quiet(true);
        probe_locked();
        aka_sd_port_quiet(false);
    }
    aka_sd_port_unlock();
}

AKA_SHUTDOWN(aka_sd, aka_sd_unmount, 200);

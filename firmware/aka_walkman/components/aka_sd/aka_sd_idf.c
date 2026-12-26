// SDMMC and FatFs behind aka_sd_port.h. The /sdcard VFS path, the FatFs drive
// and its volume object are registered once and stay: unmounting only marks the
// volume as not mounted. So files left open across a removal fail instead of
// touching freed memory, and the volume lock is never deleted under a task that
// waits for it, as f_mount(NULL) would.
#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdio.h>
#include <sys/param.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <unistd.h>

#include "aka_sd.h"
#include "aka_sd_idf.h"
#include "aka_sd_port.h"
#include "aka_sd_priv.h"
#include "board_pins.h"
#include "diskio_impl.h"
#include "driver/sdmmc_host.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sd_protocol_defs.h"
#include "sdmmc_cmd.h"

#define SD_SLOT SDMMC_HOST_SLOT_1
#define MAX_OPEN_FILES 8
#define POLL_PERIOD_MS 2000
#define POLL_STACK_BYTES 6144
#define POLL_PRIORITY 2
#define STATUS_TRIES 3
#define GO_IDLE_DELAY_MS 20
#define IF_COND_ARG 0x1aa // 2.7-3.6 V and the check pattern
#define BYTES_PER_MB (1024 * 1024)
// Short limits keep the four tries of a failing read within 1 s: reads go to
// the card in pieces of at most 32 KB, the SD spec gives it 100 ms to start
// answering, and a status request needs no data at all.
#define READ_CHUNK_SECTORS 64
#define READ_TIMEOUT_MS 150
#define BYTES_PER_EXTRA_MS 1024
#define STATUS_TIMEOUT_MS 50

static StaticSemaphore_t state_lock_storage;
static StaticSemaphore_t io_lock_storage;
static SemaphoreHandle_t state_lock; // mount state (aka_sd.c)
static SemaphoreHandle_t io_lock;    // the card and the three fields below
static sdmmc_card_t card;
static bool host_open;
static bool card_ready;
// Whether FatFs may start an operation. Cleared before card_ready, so that a
// running one can finish while new ones are refused.
static atomic_bool accepting;

static FATFS *fatfs;
static BYTE pdrv = FF_DRV_NOT_USED;
static char drive[8];
static TaskHandle_t poll_task;

// Created before app_main so that the first callers cannot race for them.
__attribute__((constructor)) static void create_locks(void)
{
    state_lock = xSemaphoreCreateMutexStatic(&state_lock_storage);
    io_lock = xSemaphoreCreateMutexStatic(&io_lock_storage);
}

void aka_sd_port_lock(void)
{
    xSemaphoreTake(state_lock, portMAX_DELAY);
}

void aka_sd_port_unlock(void)
{
    xSemaphoreGive(state_lock);
}

static void io_take(void)
{
    xSemaphoreTake(io_lock, portMAX_DELAY);
}

static void io_give(void)
{
    xSemaphoreGive(io_lock);
}

static void wake_poll(void)
{
    // Not from the poll itself, or a card that mounts badly is probed non-stop.
    if (poll_task != NULL && xTaskGetCurrentTaskHandle() != poll_task) {
        xTaskNotifyGive(poll_task);
    }
}

// ---- card access, with the io lock held ----

static esp_err_t do_transaction(int slot, sdmmc_command_t *command)
{
    if (command->opcode == MMC_READ_BLOCK_SINGLE || command->opcode == MMC_READ_BLOCK_MULTIPLE) {
        command->timeout_ms = READ_TIMEOUT_MS + command->datalen / BYTES_PER_EXTRA_MS;
    } else if (command->opcode == MMC_SEND_STATUS && command->data == NULL) {
        command->timeout_ms = STATUS_TIMEOUT_MS; // ACMD13 shares the number but reads data
    }
    return sdmmc_host_do_transaction(slot, command);
}

static esp_err_t card_read(void *ctx, void *dst, uint32_t sector, uint32_t count)
{
    return sdmmc_read_sectors(ctx, dst, sector, count);
}

static void card_slow_down(void *ctx)
{
    sdmmc_card_t *target = ctx;
    const uint32_t khz = aka_sd_lower_khz(target->real_freq_khz);
    if (khz == (uint32_t)target->real_freq_khz) {
        return;
    }
    esp_err_t err = target->host.set_card_clk(target->host.slot, khz);
    if (err == ESP_OK) {
        err = target->host.get_real_freq(target->host.slot, &target->real_freq_khz);
    }
    if (err != ESP_OK) {
        ESP_LOGE(AKA_SD_TAG, "clock change rc=%s", esp_err_to_name(err));
        return;
    }
    target->max_freq_khz = khz;
    ESP_LOGW(AKA_SD_TAG, "clock lowered khz=%d", target->real_freq_khz);
}

static void card_gave_up(void *ctx)
{
    (void)ctx;
    wake_poll(); // the card may be gone
}

// ---- FatFs disk layer ----

static DSTATUS disk_state(BYTE drive_number)
{
    (void)drive_number;
    return atomic_load(&accepting) ? 0 : STA_NOINIT;
}

static DRESULT disk_read_sectors(BYTE drive_number, BYTE *buffer, DWORD sector, UINT count)
{
    (void)drive_number;
    const aka_sd_blockdev_t dev = {
        .read = card_read,
        .slow_down = card_slow_down,
        .gave_up = card_gave_up,
        .ctx = &card,
    };
    DRESULT result = RES_NOTRDY;
    io_take();
    if (card_ready) {
        result = RES_OK;
        for (UINT done = 0; done < count && result == RES_OK; done += READ_CHUNK_SECTORS) {
            const UINT piece = MIN(count - done, READ_CHUNK_SECTORS);
            BYTE *target = buffer + (size_t)done * card.csd.sector_size;
            if (aka_sd_read_retry(&dev, target, sector + done, piece) != ESP_OK) {
                result = RES_ERROR;
            }
        }
    }
    io_give();
    return result;
}

static DRESULT disk_write_sectors(BYTE drive_number, const BYTE *buffer, DWORD sector, UINT count)
{
    (void)drive_number;
    DRESULT result = RES_NOTRDY;
    io_take();
    if (card_ready) {
        esp_err_t err = sdmmc_write_sectors(&card, buffer, sector, count);
        result = err == ESP_OK ? RES_OK : RES_ERROR;
        if (err != ESP_OK) {
            ESP_LOGE(AKA_SD_TAG, "write error rc=%s", esp_err_to_name(err));
            if (aka_sd_is_signal_error(err)) {
                card_slow_down(&card);
            }
            aka_sd_post(AKA_EVENT_SD_ERROR, err);
            wake_poll();
        }
    }
    io_give();
    return result;
}

static DRESULT disk_control(BYTE drive_number, BYTE command, void *buffer)
{
    (void)drive_number;
    switch (command) {
    case CTRL_SYNC: // writes are complete when sdmmc_write_sectors returns
        return RES_OK;
    case GET_SECTOR_COUNT:
        *((DWORD *)buffer) = card.csd.capacity;
        return RES_OK;
    case GET_SECTOR_SIZE:
        *((WORD *)buffer) = card.csd.sector_size;
        return RES_OK;
    default:
        return RES_ERROR;
    }
}

// ---- setup ----

static void poll_loop(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(POLL_PERIOD_MS));
        aka_sd_poll();
    }
}

static esp_err_t register_volume(void)
{
    static const ff_diskio_impl_t disk = {
        .init = disk_state,
        .status = disk_state,
        .read = disk_read_sectors,
        .write = disk_write_sectors,
        .ioctl = disk_control,
    };
    esp_err_t err = ff_diskio_get_drive(&pdrv);
    if (err != ESP_OK) {
        return err;
    }
    ff_diskio_register(pdrv, &disk);
    snprintf(drive, sizeof(drive), "%u:", pdrv);
    const esp_vfs_fat_conf_t config = {
        .base_path = AKA_SD_MOUNT_POINT,
        .fat_drive = drive,
        .max_files = MAX_OPEN_FILES,
    };
    err = esp_vfs_fat_register(&config, &fatfs);
    if (err == ESP_OK) {
        // Creates the volume lock; the card is mounted later.
        const FRESULT result = f_mount(fatfs, drive, 0);
        if (result != FR_OK) {
            ESP_LOGE(AKA_SD_TAG, "f_mount result=%d", (int)result);
            (void)esp_vfs_fat_unregister_path(AKA_SD_MOUNT_POINT);
            err = ESP_FAIL;
        }
    }
    if (err != ESP_OK) {
        ff_diskio_unregister(pdrv);
    }
    return err;
}

esp_err_t aka_sd_idf_setup(void)
{
    static bool volume_registered; // guarded by the state lock
    esp_err_t err = ESP_OK;
    if (!volume_registered) {
        err = register_volume();
        volume_registered = err == ESP_OK;
    }
    if (err == ESP_OK && poll_task == NULL
        && xTaskCreate(poll_loop, "aka_sd", POLL_STACK_BYTES, NULL, POLL_PRIORITY,
                       &poll_task) != pdPASS) {
        err = ESP_ERR_NO_MEM;
    }
    if (err != ESP_OK) {
        ESP_LOGE(AKA_SD_TAG, "setup rc=%s", esp_err_to_name(err));
    }
    return err;
}

// ---- port ----

static void release_host(void)
{
    if (!host_open) {
        return;
    }
    // Not sdmmc_host_deinit_slot(): it fails if the slot never got set up.
    esp_err_t err = sdmmc_host_deinit();
    if (err != ESP_OK) {
        ESP_LOGE(AKA_SD_TAG, "host deinit rc=%s", esp_err_to_name(err));
    }
    host_open = false;
}

// The pins and all four data lines; the host flags pick the width used.
static esp_err_t open_host(void)
{
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 4;
    slot.clk = PIN_SD_CLK;
    slot.cmd = PIN_SD_CMD;
    slot.d0 = PIN_SD_D0;
    slot.d1 = PIN_SD_D1;
    slot.d2 = PIN_SD_D2;
    slot.d3 = PIN_SD_D3;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP; // on top of the board's own

    esp_err_t err = sdmmc_host_init();
    if (err != ESP_OK) {
        ESP_LOGE(AKA_SD_TAG, "host init rc=%s", esp_err_to_name(err));
        return err;
    }
    host_open = true;
    err = sdmmc_host_init_slot(SD_SLOT, &slot);
    if (err != ESP_OK) {
        ESP_LOGE(AKA_SD_TAG, "slot init rc=%s", esp_err_to_name(err));
        release_host();
    }
    return err;
}

// False if the controller, not the card, failed the command.
static bool send_command(sdmmc_command_t *command)
{
    command->timeout_ms = STATUS_TIMEOUT_MS;
    return sdmmc_host_do_transaction(SD_SLOT, command) == ESP_OK;
}

// CMD0. A board reset in the middle of a transfer leaves the card busy, and the
// controller then fails its first command: spend that failure here and start the
// controller again.
static bool go_idle(void)
{
    sdmmc_command_t command = {.opcode = MMC_GO_IDLE_STATE, .flags = SCF_CMD_BC | SCF_RSP_R0};
    if (send_command(&command)) {
        return true;
    }
    release_host();
    return false;
}

static esp_err_t init_card(int bus_width, uint32_t max_khz)
{
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SD_SLOT;
    host.max_freq_khz = (int)max_khz;
    host.flags = SDMMC_HOST_FLAG_1BIT | SDMMC_HOST_FLAG_DEINIT_ARG;
    if (bus_width == 4) {
        host.flags |= SDMMC_HOST_FLAG_4BIT;
    }
    host.do_transaction = do_transaction;

    release_host(); // start from the reset state: 400 kHz, 1-bit
    esp_err_t err = open_host();
    if (err == ESP_OK && !go_idle()) {
        err = open_host();
    }
    if (err != ESP_OK) {
        return err;
    }
    err = sdmmc_card_init(&host, &card);
    if (err != ESP_OK) { // expected with an empty socket
        ESP_LOGD(AKA_SD_TAG, "card init bus=%dbit rc=%s", bus_width, esp_err_to_name(err));
        release_host();
    }
    return err;
}

static bool answers(uint32_t opcode, uint32_t arg, int flags)
{
    sdmmc_command_t command = {.opcode = opcode, .arg = arg, .flags = flags};
    return send_command(&command) && command.error == ESP_OK;
}

esp_err_t aka_sd_port_card_open(int bus_width, uint32_t max_khz)
{
    esp_err_t err = aka_sd_idf_setup();
    if (err != ESP_OK) {
        return err;
    }
    io_take();
    err = init_card(bus_width, max_khz);
    io_give();
    return err;
}

esp_err_t aka_sd_port_fs_mount(aka_sd_card_info_t *info)
{
    io_take();
    card_ready = true;
    io_give();
    atomic_store(&accepting, true);

    // FatFs mounts a volume that is marked as not mounted on its next access.
    char root_path[sizeof(drive) + 1];
    snprintf(root_path, sizeof(root_path), "%s/", drive);
    FF_DIR root = {0};
    FRESULT result = f_opendir(&root, root_path);
    if (result == FR_NO_FILESYSTEM) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (result == FR_OK) {
        result = f_closedir(&root);
    }
    if (result != FR_OK) {
        ESP_LOGE(AKA_SD_TAG, "mount result=%d", (int)result);
        return ESP_FAIL;
    }
    *info = (aka_sd_card_info_t){
        .exfat = fatfs->fs_type == FS_EXFAT,
        .size_mb = (uint32_t)((uint64_t)card.csd.capacity * card.csd.sector_size / BYTES_PER_MB),
        .bus_width = card.log_bus_width == 2 ? 4 : 1,
        .khz = (uint32_t)card.real_freq_khz,
    };
    return ESP_OK;
}

bool aka_sd_port_card_present(void)
{
    bool present = false;
    io_take();
    for (int i = 0; i < STATUS_TRIES && !present && card_ready; i++) {
        present = sdmmc_get_status(&card) == ESP_OK;
    }
    io_give();
    return present;
}

// The slot stays set up between calls: tearing it down prints driver lines. It
// is only ever left open here or by a mount, so a kept slot is still at the
// 400 kHz probing clock and 1 bit that the driver gives a new one.
bool aka_sd_port_card_answers(void)
{
    bool found = false;
    io_take();
    if ((host_open || open_host() == ESP_OK) && go_idle()) {
        vTaskDelay(pdMS_TO_TICKS(GO_IDLE_DELAY_MS));
        // Cards since SD 2.0 answer the first, older ones the second.
        found = answers(SD_SEND_IF_COND, IF_COND_ARG, SCF_CMD_BCR | SCF_RSP_R7)
                || answers(MMC_APP_CMD, 0, SCF_CMD_AC | SCF_RSP_R1);
    }
    io_give();
    return found;
}

// VFS keeps no list of open files, so look at every descriptor. Syncing a
// writable file of another file system does no harm.
esp_err_t aka_sd_port_flush(void)
{
    esp_err_t err = ESP_OK;
    for (int fd = 0; fd < FD_SETSIZE; fd++) {
        struct stat info;
        if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode)) {
            continue;
        }
        const int flags = fcntl(fd, F_GETFL);
        if (flags < 0 || (flags & O_ACCMODE) == O_RDONLY) {
            continue;
        }
        if (fsync(fd) != 0) {
            ESP_LOGE(AKA_SD_TAG, "fsync fd=%d errno=%d", fd, errno);
            err = ESP_FAIL;
        }
    }
    return err;
}

void aka_sd_port_close(void)
{
    // Refuse new operations, then wait for the volume lock, so that one already
    // inside FatFs, a write above all, finishes while the card is still usable.
    // Operations take the two locks in the same order.
    atomic_store(&accepting, false);
    while (!ff_mutex_take(pdrv)) {
        ESP_LOGW(AKA_SD_TAG, "waiting to unmount");
    }
    io_take();
    card_ready = false; // every file operation fails from here on
    release_host();
    io_give();
    // Open files and directories stay dead: the next mount has a new id.
    fatfs->fs_type = 0;
    ff_mutex_give(pdrv);
}

void aka_sd_port_quiet(bool quiet)
{
    static const char *const tags[] = {"sdmmc_common", "sdmmc_init", "sdmmc_sd",     "sdmmc_cmd",
                                       "sdmmc_io",     "sdmmc_mmc",  "sdmmc_req",    "sdmmc_periph",
                                       "SD_HOST",      "SD_TRANS"};
    static esp_log_level_t saved[sizeof(tags) / sizeof(tags[0])];
    for (size_t i = 0; i < sizeof(tags) / sizeof(tags[0]); i++) {
        if (quiet) {
            saved[i] = esp_log_level_get(tags[i]);
            esp_log_level_set(tags[i], ESP_LOG_NONE);
        } else {
            esp_log_level_set(tags[i], saved[i]);
        }
    }
}

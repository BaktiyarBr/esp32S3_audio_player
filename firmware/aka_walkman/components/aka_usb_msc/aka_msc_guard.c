// Three calls of aka_sd, wrapped at link time (CMakeLists.txt) because that
// component has no way to hand the card to someone else:
//
// - While the computer has the card nothing else may mount it, or both would
//   write to it: aka_sd_mount() then does nothing. It says ESP_OK, as the card
//   is there; aka_sd_is_mounted() says false, so no file is touched.
// - aka_sd_is_mounted() says false already while the card is being given up, so
//   that the library scan and the savers stop before the unmount.
// - Every mount, at boot, after a new card and after USB, clears the dirty flag
//   that a computer left behind, before any file is opened.
#include <stdatomic.h>
#include <string.h>

#include "aka_msc_dirty.h"
#include "aka_msc_guard.h"
#include "aka_msc_session.h"
#include "aka_sd.h"
#include "aka_sd_port.h"
#include "diskio.h"
#include "diskio_impl.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "ff.h"

#define SD_TAG "sd"
#define SECTOR_BYTES 512
#define SECTORS_PER_MB 2048u

static atomic_bool not_ejected;

esp_err_t __real_aka_sd_mount(void);
bool __real_aka_sd_is_mounted(void);
esp_err_t __real_aka_sd_port_fs_mount(aka_sd_card_info_t *info);
esp_err_t __wrap_aka_sd_mount(void);
bool __wrap_aka_sd_is_mounted(void);
esp_err_t __wrap_aka_sd_port_fs_mount(aka_sd_card_info_t *info);

esp_err_t __wrap_aka_sd_mount(void)
{
    return aka_msc_session_owns_card() ? ESP_OK : __real_aka_sd_mount();
}

bool __wrap_aka_sd_is_mounted(void)
{
    return !aka_msc_session_owns_card() && __real_aka_sd_is_mounted();
}

static bool sector_read(void *ctx, uint8_t *sector, uint32_t lba)
{
    return disk_read(*(const BYTE *)ctx, sector, lba, 1) == RES_OK;
}

static bool sector_write(void *ctx, const uint8_t *sector, uint32_t lba)
{
    return disk_write(*(const BYTE *)ctx, sector, lba, 1) == RES_OK;
}

// The FatFs volume of the card that was just mounted, or NULL. FatFs tells it
// with an open folder; the size says that it is the card and not another volume.
static FATFS *card_volume(uint32_t size_mb)
{
    for (int number = 0; number < FF_VOLUMES; number++) {
        const char root[] = {(char)('0' + number), ':', '/', '\0'};
        FF_DIR dir = {0};
        if (f_opendir(&dir, root) != FR_OK) {
            continue;
        }
        FATFS *volume = dir.obj.fs;
        (void)f_closedir(&dir);
        DWORD sectors = 0;
        if (disk_ioctl(volume->pdrv, GET_SECTOR_COUNT, &sectors) == RES_OK
            && sectors / SECTORS_PER_MB == size_mb) {
            return volume;
        }
    }
    return NULL;
}

static void check_dirty(FATFS *fs)
{
    if (fs->fs_type != FS_FAT32 && fs->fs_type != FS_EXFAT) {
        return;
    }
    uint8_t *sector = heap_caps_malloc(SECTOR_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (sector == NULL) {
        ESP_LOGE(SD_TAG, "dirty bit not checked: no memory");
        return;
    }
    BYTE drive = fs->pdrv;
    const aka_msc_blocks_t blocks = {.read = sector_read, .write = sector_write, .ctx = &drive};
    const aka_msc_volume_t volume = {
        .exfat = fs->fs_type == FS_EXFAT,
        .boot_sector = (uint32_t)fs->volbase,
        .fat_sector = (uint32_t)fs->fatbase,
        .fats = fs->n_fats,
        .fat_sectors = fs->fsize,
    };
    // Under the volume's lock, as FatFs shares the card with whoever opens a
    // file next; what it has buffered of these sectors is read again.
    if (ff_mutex_take(fs->ldrv)) {
        const aka_msc_dirty_t result = aka_msc_dirty_clear(&blocks, &volume, sector);
        if (fs->wflag == 0) {
            fs->winsect = (LBA_t)0 - 1;
        }
        ff_mutex_give(fs->ldrv);
        if (result == AKA_MSC_CLEARED) {
            ESP_LOGW(SD_TAG, "dirty bit cleared");
            atomic_store(&not_ejected, true);
        } else if (result == AKA_MSC_FAILED) {
            ESP_LOGE(SD_TAG, "dirty bit check failed");
        }
    }
    heap_caps_free(sector);
}

esp_err_t __wrap_aka_sd_port_fs_mount(aka_sd_card_info_t *info)
{
    const esp_err_t err = __real_aka_sd_port_fs_mount(info);
    if (err == ESP_OK) {
        FATFS *volume = card_volume(info->size_mb);
        if (volume != NULL) {
            check_dirty(volume);
        }
    }
    return err;
}

bool aka_msc_guard_take_not_ejected(void)
{
    return atomic_exchange(&not_ejected, false);
}

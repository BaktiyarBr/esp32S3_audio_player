// Where the flag is: exFAT keeps VolumeDirty in the boot sector (outside its
// checksum). FAT32 has two marks, a bit in the boot sector (Windows and Linux)
// and the "clean shutdown" bit of FAT entry 1 (Windows).
#include <string.h>

#include "aka_msc_dirty.h"

#define EXFAT_NAME_AT 3
#define EXFAT_FLAGS_AT 106
#define EXFAT_VOLUME_DIRTY 0x02
#define FAT32_STATE_AT 65
#define FAT32_DIRTY 0x01
#define FAT32_NAME_AT 82
#define FAT32_ENTRY_1_HIGH 7   // the top byte of entry 1
#define FAT32_CLEAN_SHUTDOWN 0x08
#define SIGNATURE_AT 510

static bool boot_sector_is(const uint8_t *sector, int at, const char *name)
{
    return sector[SIGNATURE_AT] == 0x55 && sector[SIGNATURE_AT + 1] == 0xAA
           && memcmp(sector + at, name, strlen(name)) == 0;
}

static aka_msc_dirty_t clear_exfat(const aka_msc_blocks_t *blocks,
                                   const aka_msc_volume_t *volume, uint8_t *sector)
{
    if (!blocks->read(blocks->ctx, sector, volume->boot_sector)
        || !boot_sector_is(sector, EXFAT_NAME_AT, "EXFAT   ")) {
        return AKA_MSC_FAILED;
    }
    if ((sector[EXFAT_FLAGS_AT] & EXFAT_VOLUME_DIRTY) == 0) {
        return AKA_MSC_CLEAN;
    }
    sector[EXFAT_FLAGS_AT] &= (uint8_t)~EXFAT_VOLUME_DIRTY;
    return blocks->write(blocks->ctx, sector, volume->boot_sector) ? AKA_MSC_CLEARED
                                                                   : AKA_MSC_FAILED;
}

// Sets the clean shutdown bit in one copy of the FAT if it is not set.
static aka_msc_dirty_t clean_fat(const aka_msc_blocks_t *blocks, uint32_t lba, uint8_t *sector)
{
    if (!blocks->read(blocks->ctx, sector, lba)) {
        return AKA_MSC_FAILED;
    }
    if ((sector[FAT32_ENTRY_1_HIGH] & FAT32_CLEAN_SHUTDOWN) != 0) {
        return AKA_MSC_CLEAN;
    }
    sector[FAT32_ENTRY_1_HIGH] |= FAT32_CLEAN_SHUTDOWN;
    return blocks->write(blocks->ctx, sector, lba) ? AKA_MSC_CLEARED : AKA_MSC_FAILED;
}

// The boot sector last: a cut in between leaves the volume marked.
static aka_msc_dirty_t clear_fat32(const aka_msc_blocks_t *blocks,
                                   const aka_msc_volume_t *volume, uint8_t *sector)
{
    if (!blocks->read(blocks->ctx, sector, volume->boot_sector)
        || !boot_sector_is(sector, FAT32_NAME_AT, "FAT32")) {
        return AKA_MSC_FAILED;
    }
    bool marked = (sector[FAT32_STATE_AT] & FAT32_DIRTY) != 0;
    for (uint32_t i = 0; i < volume->fats; i++) {
        const aka_msc_dirty_t result =
            clean_fat(blocks, volume->fat_sector + i * volume->fat_sectors, sector);
        if (result == AKA_MSC_FAILED) {
            return AKA_MSC_FAILED;
        }
        marked = marked || result == AKA_MSC_CLEARED;
    }
    if (!marked) {
        return AKA_MSC_CLEAN;
    }
    if (!blocks->read(blocks->ctx, sector, volume->boot_sector)) {
        return AKA_MSC_FAILED;
    }
    if ((sector[FAT32_STATE_AT] & FAT32_DIRTY) != 0) {
        sector[FAT32_STATE_AT] &= (uint8_t)~FAT32_DIRTY;
        if (!blocks->write(blocks->ctx, sector, volume->boot_sector)) {
            return AKA_MSC_FAILED;
        }
    }
    return AKA_MSC_CLEARED;
}

aka_msc_dirty_t aka_msc_dirty_clear(const aka_msc_blocks_t *blocks,
                                    const aka_msc_volume_t *volume, uint8_t *sector)
{
    return volume->exfat ? clear_exfat(blocks, volume, sector)
                         : clear_fat32(blocks, volume, sector);
}

// The "volume is in use" flag that a computer sets when it mounts a FAT32 or
// exFAT volume and clears when it ejects it. Nothing else is looked at or
// repaired. Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stdint.h>

// One sector of 512 bytes, by its number on the whole card.
typedef struct {
    bool (*read)(void *ctx, uint8_t *sector, uint32_t lba);
    bool (*write)(void *ctx, const uint8_t *sector, uint32_t lba);
    void *ctx;
} aka_msc_blocks_t;

typedef struct {
    bool exfat;            // else FAT32
    uint32_t boot_sector;  // the volume's first sector
    uint32_t fat_sector;   // the first sector of the first FAT
    uint32_t fats;         // FAT32: number of copies,
    uint32_t fat_sectors;  // and the sectors of each
} aka_msc_volume_t;

typedef enum {
    AKA_MSC_CLEAN,   // not written to
    AKA_MSC_CLEARED, // the flag was set and is cleared now
    AKA_MSC_FAILED,  // a sector could not be read or written, or is not a boot sector
} aka_msc_dirty_t;

// `sector` is 512 bytes of scratch that the two functions can transfer.
aka_msc_dirty_t aka_msc_dirty_clear(const aka_msc_blocks_t *blocks,
                                    const aka_msc_volume_t *volume, uint8_t *sector);

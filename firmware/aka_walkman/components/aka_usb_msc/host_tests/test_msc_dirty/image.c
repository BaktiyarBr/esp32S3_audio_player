// A RAM disk of 64 MB (FAT32 needs that many clusters) and the OS hooks for
// FatFs. One thread, so the locks do nothing.
#include <stdlib.h>
#include <string.h>

#include "diskio.h"
#include "ff.h"
#include "image.h"

unsigned char image[IMAGE_SECTORS][IMAGE_SECTOR_BYTES];
int image_writes;

// Volume n is on drive n, partition found by itself (as in diskio.c).
PARTITION VolToPart[FF_VOLUMES] = {{0, 0}, {1, 0}};

DSTATUS ff_disk_initialize(BYTE pdrv)
{
    (void)pdrv;
    return 0;
}

DSTATUS ff_disk_status(BYTE pdrv)
{
    (void)pdrv;
    return 0;
}

DRESULT ff_disk_read(BYTE pdrv, BYTE *buffer, LBA_t sector, UINT count)
{
    (void)pdrv;
    if (sector + count > IMAGE_SECTORS) {
        return RES_PARERR;
    }
    memcpy(buffer, image[sector], (size_t)count * IMAGE_SECTOR_BYTES);
    return RES_OK;
}

DRESULT ff_disk_write(BYTE pdrv, const BYTE *buffer, LBA_t sector, UINT count)
{
    (void)pdrv;
    if (sector + count > IMAGE_SECTORS) {
        return RES_PARERR;
    }
    image_writes++;
    memcpy(image[sector], buffer, (size_t)count * IMAGE_SECTOR_BYTES);
    return RES_OK;
}

DRESULT ff_disk_ioctl(BYTE pdrv, BYTE command, void *buffer)
{
    (void)pdrv;
    switch (command) {
    case CTRL_SYNC:
    case CTRL_TRIM:
        return RES_OK;
    case GET_SECTOR_COUNT:
        *(LBA_t *)buffer = IMAGE_SECTORS;
        return RES_OK;
    case GET_SECTOR_SIZE:
        *(WORD *)buffer = IMAGE_SECTOR_BYTES;
        return RES_OK;
    case GET_BLOCK_SIZE:
        *(DWORD *)buffer = 1;
        return RES_OK;
    default:
        return RES_PARERR;
    }
}

DWORD get_fattime(void)
{
    return ((DWORD)(2026 - 1980) << 25) | (1UL << 21) | (1UL << 16);
}

void *ff_memalloc(UINT size)
{
    return malloc(size);
}

void ff_memfree(void *block)
{
    free(block);
}

int ff_mutex_create(int volume)
{
    (void)volume;
    return 1;
}

void ff_mutex_delete(int volume)
{
    (void)volume;
}

int ff_mutex_take(int volume)
{
    (void)volume;
    return 1;
}

void ff_mutex_give(int volume)
{
    (void)volume;
}

// The card of test_msc_dirty.c, and how often it was written.
#pragma once

#define IMAGE_SECTORS 131072u
#define IMAGE_SECTOR_BYTES 512

extern unsigned char image[IMAGE_SECTORS][IMAGE_SECTOR_BYTES];
extern int image_writes;

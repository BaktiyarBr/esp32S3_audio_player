// The two screens: "usb_storage" while the computer has the card, and
// "usbshare", the menu entry that asks for the mode.
#pragma once

#include <stdbool.h>

// Opens or closes "usb_storage" and sets the status icons. From any task.
void aka_msc_screen_show(bool on);
// Puts it back on top. From any task.
void aka_msc_screen_raise(void);

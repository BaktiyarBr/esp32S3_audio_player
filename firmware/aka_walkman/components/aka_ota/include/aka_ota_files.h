// The update files on the card: <dir>/aka_walkman.bin and aka_walkman.sig,
// renamed to *.done once installed. Plain C with stdio, tested on the host.
#pragma once

#include "aka_ota_image.h"

#define AKA_OTA_UPDATE_DIR "/sdcard/update"
#define AKA_OTA_IMAGE_NAME "aka_walkman.bin"
#define AKA_OTA_SIG_NAME "aka_walkman.sig"
#define AKA_OTA_DONE_SUFFIX ".done"

// Whether there is an image to look at (its .sig is checked by the install).
bool aka_ota_files_present(const char *dir);

// Installs the files of `dir` with job (job->source is ignored) and renames them
// after a success. `info` (may be NULL) gets the .sig fields when they parsed.
aka_ota_result_t aka_ota_files_install(const char *dir, const aka_ota_install_t *job,
                                       aka_ota_sig_t *info);

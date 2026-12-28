// Folding tables of aka_lib_fold_table.c.
#pragma once

#define AKA_LIB_LATIN_FIRST 0x00C0
#define AKA_LIB_LATIN_LAST 0x024F
#define AKA_LIB_ADDITIONAL_FIRST 0x1E00
#define AKA_LIB_ADDITIONAL_LAST 0x1EFF

extern const char aka_lib_fold_latin[AKA_LIB_LATIN_LAST - AKA_LIB_LATIN_FIRST + 1][2];
extern const char aka_lib_fold_additional[AKA_LIB_ADDITIONAL_LAST - AKA_LIB_ADDITIONAL_FIRST + 1]
                                         [2];

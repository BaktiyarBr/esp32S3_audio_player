# The real mount wrapper on the FatFs copy the firmware uses (its warnings off),
# on a RAM disk formatted as exFAT or FAT32.
set(FATFS_SRC "${AKA_COMPONENT_DIR}/../fatfs/src")
set(SD_DIR "${AKA_COMPONENT_DIR}/../aka_sd")
set_source_files_properties("${FATFS_SRC}/ff.c" "${FATFS_SRC}/ffunicode.c"
                            PROPERTIES COMPILE_OPTIONS "-w")
list(PREPEND AKA_TEST_INCLUDES
    "${AKA_COMPONENT_DIR}/host_tests/test_msc_dirty"
    "${AKA_COMPONENT_DIR}/host_tests/stubs"
    "${SD_DIR}/host_tests/test_exfat/include")
list(APPEND AKA_TEST_INCLUDES "${SD_DIR}" "${SD_DIR}/include" "${FATFS_SRC}")
list(APPEND AKA_TEST_SOURCES
    "${AKA_COMPONENT_DIR}/aka_msc_dirty.c"
    "${AKA_COMPONENT_DIR}/aka_msc_guard.c"
    "${FATFS_SRC}/ff.c"
    "${FATFS_SRC}/ffunicode.c")

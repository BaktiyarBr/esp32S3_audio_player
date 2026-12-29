# Builds the FatFs copy the firmware uses, with its upstream warnings off.
set(FATFS_SRC "${AKA_COMPONENT_DIR}/../fatfs/src")
set_source_files_properties("${FATFS_SRC}/ff.c" "${FATFS_SRC}/ffunicode.c"
                            PROPERTIES COMPILE_OPTIONS "-w")
list(PREPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/host_tests/test_exfat/include")
list(APPEND AKA_TEST_INCLUDES "${FATFS_SRC}")
list(APPEND AKA_TEST_SOURCES "${FATFS_SRC}/ff.c" "${FATFS_SRC}/ffunicode.c")

# Only the writer and its resampler.
list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/aka_snap_play.c"
     "${AKA_COMPONENT_DIR}/aka_snap_resample.c")
list(APPEND AKA_TEST_LIBS m)

# The setting airplay_48k (E-7): the filter with upstream's resampler.
set(resampler "${AKA_COMPONENT_DIR}/../../third_party/airplay-esp32/components/audio-resampler")
list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/aka_ap_resample.c" "${resampler}/resampler.c")
list(APPEND AKA_TEST_INCLUDES "${resampler}")
list(APPEND AKA_TEST_LIBS m)
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/host_tests/stubs")
# Its warnings are upstream's.
set_source_files_properties("${resampler}/resampler.c" PROPERTIES COMPILE_OPTIONS "-w")

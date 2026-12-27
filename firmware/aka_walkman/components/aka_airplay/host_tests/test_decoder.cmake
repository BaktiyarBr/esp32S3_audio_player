# aka_ap_decoder.c over the real ALAC and AAC decoders, with the streams that
# aka_codec_aac tests itself with.
set(airplay "${AKA_COMPONENT_DIR}")
set(upstream "${airplay}/../../third_party/airplay-esp32/main")
set(AKA_COMPONENT_DIR "${airplay}/../aka_codec_aac")
include("${AKA_COMPONENT_DIR}/host_tests/support/sources.cmake")
list(PREPEND AKA_TEST_INCLUDES "${airplay}/host_tests/stubs")
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}" "${upstream}" "${upstream}/audio")
list(APPEND AKA_TEST_INCLUDES "${airplay}/../aka_player/include")
list(APPEND AKA_TEST_SOURCES "${airplay}/aka_ap_decoder.c" "${upstream}/alac_magic_cookie.c")
# Its warnings are upstream's.
set_source_files_properties("${upstream}/alac_magic_cookie.c" PROPERTIES COMPILE_OPTIONS "-w")
set(AKA_COMPONENT_DIR "${airplay}")

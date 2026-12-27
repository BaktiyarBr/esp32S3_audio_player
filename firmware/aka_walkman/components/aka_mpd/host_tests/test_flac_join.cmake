# The joined FLAC stream against the player's decoder core, with what the FLAC
# component's own test links.
set(components "${AKA_COMPONENT_DIR}/..")
set(mpd_dir "${AKA_COMPONENT_DIR}")
set(AKA_COMPONENT_DIR "${components}/aka_codec")
include("${AKA_COMPONENT_DIR}/host_tests/support/sources.cmake")
set(AKA_COMPONENT_DIR "${mpd_dir}")
list(PREPEND AKA_TEST_INCLUDES "${components}/aka_codec_flac/host_tests/stubs"
     "${components}/aka_codec_flac/vendor")
list(APPEND AKA_TEST_INCLUDES "${components}/aka_codec_flac" "${components}/aka_codec"
     "${components}/aka_codec/include" "${components}/aka_codec_flac/include"
     "${components}/aka_player/include" "${components}/aka_stream/include")
list(APPEND AKA_TEST_SOURCES "${components}/aka_codec_flac/aka_flac_core.c"
     "${mpd_dir}/aka_mpd_flac.c")

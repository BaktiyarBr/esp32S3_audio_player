# What every aka_codec test links: the portable sources, the stubs and helpers.
list(PREPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/host_tests/stubs")
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/host_tests/support")
foreach(source aka_aiff aka_codec aka_codec_registry aka_decode_run aka_pcm_chunks
        aka_pcm_convert aka_pcm_stream aka_src aka_src_file aka_wav)
    list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/${source}.c")
endforeach()
list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/host_tests/support/audio_files.c")
list(APPEND AKA_TEST_LIBS m)

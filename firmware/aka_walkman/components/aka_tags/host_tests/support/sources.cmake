# What every aka_tags test links: the portable sources, the WAV decoder of
# aka_codec (for durations), the stubs and the helpers.
list(PREPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/host_tests/stubs"
     "${AKA_COMPONENT_DIR}/../aka_codec/host_tests/stubs")
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/host_tests/support"
     "${AKA_COMPONENT_DIR}/../aka_codec" "${AKA_COMPONENT_DIR}/../aka_codec/include")
foreach(source aka_jpeg aka_jpeg_huff aka_jpeg_idct aka_jpeg_scan aka_png aka_tags
        aka_tags_ape aka_tags_cover aka_tags_fields aka_tags_id3v1 aka_tags_id3v2
        aka_tags_io aka_tags_mp4 aka_tags_ogg aka_tags_report aka_tags_text
        aka_tags_vorbis aka_thumb)
    list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/${source}.c")
endforeach()
foreach(source aka_aiff aka_codec aka_codec_registry aka_pcm_chunks aka_pcm_convert
        aka_pcm_stream aka_src aka_src_file aka_wav)
    list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/../aka_codec/${source}.c")
endforeach()
list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/host_tests/support/host_port.c"
     "${AKA_COMPONENT_DIR}/host_tests/support/tag_files.c"
     "${AKA_COMPONENT_DIR}/host_tests/support/inflate_zlib.c"
     "${AKA_COMPONENT_DIR}/../aka_codec/host_tests/support/audio_files.c")
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/../aka_codec/host_tests/support")
list(APPEND AKA_TEST_LIBS z m)

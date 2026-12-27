# The client with the real decoders, against tools/fake_lms.py.
set(lyrion_dir "${AKA_COMPONENT_DIR}")
set(components "${lyrion_dir}/..")
set(lyrion_includes ${AKA_TEST_INCLUDES})
set(lyrion_sources ${AKA_TEST_SOURCES})

# AAC with its libraries, as that component's tests build them.
set(AKA_COMPONENT_DIR "${components}/aka_codec_aac")
include("${AKA_COMPONENT_DIR}/host_tests/support/sources.cmake")
# Vorbis and Opus likewise, second so that its stubs are searched first;
# aka_codec's own sources are in both lists.
set(AKA_COMPONENT_DIR "${components}/aka_codec_vorbis")
include("${AKA_COMPONENT_DIR}/host_tests/support/sources.cmake")
set(AKA_COMPONENT_DIR "${lyrion_dir}")

set(codec_dir "${components}/aka_codec")
foreach(source aka_aiff aka_pcm_chunks aka_pcm_convert aka_pcm_stream aka_wav)
    list(APPEND AKA_TEST_SOURCES "${codec_dir}/${source}.c")
endforeach()
list(APPEND AKA_TEST_SOURCES "${components}/aka_codec_flac/aka_flac_decoder.c")
foreach(source aka_codec_mp3 aka_mp3_frame aka_mp3_stream minimp3_impl)
    list(APPEND AKA_TEST_SOURCES "${components}/aka_codec_mp3/${source}.c")
endforeach()
list(APPEND AKA_TEST_INCLUDES "${components}/aka_codec_aac" "${components}/aka_codec_vorbis"
     "${components}/aka_codec_mp3/minimp3"
     "${components}/aka_audio/include" "${components}/aka_dsd/include"
     "${components}/aka_dsp/include" "${components}/aka_player/include")

foreach(source lyrion_core lyrion_report lyrion_proto lyrion_volume lyrion_ring lyrion_text
        lyrion_socket lyrion_query lyrion_net lyrion_source lyrion_decode)
    list(APPEND AKA_TEST_SOURCES "${lyrion_dir}/${source}.c")
endforeach()
list(APPEND AKA_TEST_SOURCES "${components}/aka_dsp/aka_dsp_volume.c")
list(APPEND AKA_TEST_SOURCES ${lyrion_sources})
list(APPEND AKA_TEST_INCLUDES ${lyrion_includes} "${lyrion_dir}/host_tests/test_session")
list(REMOVE_DUPLICATES AKA_TEST_SOURCES)
set_source_files_properties("${lyrion_dir}/host_tests/test_session.c" PROPERTIES
    COMPILE_DEFINITIONS "FAKE_LMS=\"${lyrion_dir}/tools/fake_lms.py\"")
list(APPEND AKA_TEST_INCLUDES "${PROJECT_ROOT}/tests/host/fixtures")

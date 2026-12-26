# What every aka_dsd test links: the portable sources, the parts of aka_codec
# they use, its host stubs and the file builders.
set(codec_dir "${AKA_COMPONENT_DIR}/../aka_codec")
# The MP3 decoder's heap stub has the PSRAM flag; it goes before aka_codec's.
list(PREPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/../aka_codec_mp3/host_tests/stubs"
     "${codec_dir}/host_tests/stubs")
list(APPEND AKA_TEST_INCLUDES "${AKA_COMPONENT_DIR}/host_tests/support" "${codec_dir}"
     "${codec_dir}/include")
foreach(source aka_codec aka_codec_registry aka_src aka_src_file)
    list(APPEND AKA_TEST_SOURCES "${codec_dir}/${source}.c")
endforeach()
foreach(source decoder parse stream)
    list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/aka_dsd_${source}.c")
endforeach()
list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/host_tests/support/dsd_files.c")

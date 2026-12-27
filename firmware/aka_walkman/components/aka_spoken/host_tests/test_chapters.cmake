foreach(name chapters chapters_cue chapters_id3 chapters_mp4)
    list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/spk_${name}.c")
endforeach()

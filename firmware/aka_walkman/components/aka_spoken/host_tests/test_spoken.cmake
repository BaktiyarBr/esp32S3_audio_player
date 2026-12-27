# Spoken mode behind the real player and the real aka_dsp, as in the firmware.
set(spoken_dir "${AKA_COMPONENT_DIR}")
set(AKA_COMPONENT_DIR "${spoken_dir}/../aka_dsp")
include("${AKA_COMPONENT_DIR}/host_tests/control.cmake")
set(AKA_COMPONENT_DIR "${spoken_dir}/../aka_player")
include("${AKA_COMPONENT_DIR}/host_tests/support/sources.cmake")
set(AKA_COMPONENT_DIR "${spoken_dir}")
foreach(name chain chapters chapters_cue chapters_id3 chapters_mp4 engine hooks keys library
             path store stretch)
    list(APPEND AKA_TEST_SOURCES "${spoken_dir}/spk_${name}.c")
endforeach()
list(APPEND AKA_TEST_INCLUDES "${spoken_dir}/include" "${spoken_dir}/../aka_dsp"
     "${spoken_dir}/../aka_dsp/include" "${spoken_dir}/../aka_player/include"
     "${spoken_dir}/../aka_player")
set(dsd_support "${spoken_dir}/../aka_dsd/host_tests/support")
list(APPEND AKA_TEST_SOURCES "${dsd_support}/dsd_files.c")
list(APPEND AKA_TEST_INCLUDES "${dsd_support}")
list(APPEND AKA_TEST_LIBS "-Wl,--wrap=aka_audio_open"
     "-Wl,--wrap=aka_player_track_duration_ms" "-Wl,--wrap=aka_session_cmd")

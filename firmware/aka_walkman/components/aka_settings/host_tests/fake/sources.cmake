# The portable parts of aka_settings with the real play queue, on fakes of NVS,
# the devices and the player.
set(settings_dir "${AKA_COMPONENT_DIR}")
foreach(name builtin eq queue registry resume state store)
    list(APPEND AKA_TEST_SOURCES "${settings_dir}/aka_settings_${name}.c")
endforeach()
list(APPEND AKA_TEST_SOURCES
    "${settings_dir}/aka_str.c"
    "${settings_dir}/../aka_player/aka_queue.c"
    "${settings_dir}/host_tests/fake/fake_store.c"
    "${settings_dir}/host_tests/fake/fake_devices.c"
    "${settings_dir}/host_tests/fake/fake_play.c")
list(APPEND AKA_TEST_INCLUDES
    "${settings_dir}"
    "${settings_dir}/include"
    "${settings_dir}/host_tests/fake"
    "${settings_dir}/../aka_player"
    "${settings_dir}/../aka_player/include")
foreach(neighbour aka_audio aka_codec aka_cs43131 aka_dsp aka_lcd)
    list(APPEND AKA_TEST_INCLUDES "${settings_dir}/../${neighbour}/include")
endforeach()
list(PREPEND AKA_TEST_INCLUDES "${settings_dir}/host_tests/fake/stubs")
list(APPEND AKA_TEST_LIBS m)

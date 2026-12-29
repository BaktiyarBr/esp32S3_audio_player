# The files component: favourites, playlists and their console commands, on a
# card that is a folder.
set(screen_dir "${AKA_COMPONENT_DIR}")
set(components_dir "${screen_dir}/../..")
foreach(name console fav lines playlists)
    list(APPEND AKA_TEST_SOURCES "${screen_dir}/browse_${name}.c")
endforeach()
list(APPEND AKA_TEST_SOURCES "${screen_dir}/host_tests/support/host_port.c")
list(APPEND AKA_TEST_INCLUDES
    "${components_dir}/aka_codec/host_tests/stubs"
    "${screen_dir}/host_tests/support"
    "${components_dir}/aka_player/include"
    "${components_dir}/aka_codec/include"
    "${components_dir}/aka_console/include")

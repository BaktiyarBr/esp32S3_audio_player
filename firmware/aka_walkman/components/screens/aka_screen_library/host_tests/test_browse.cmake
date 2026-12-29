# The screens on the real UI core and display, with the real queue and the real
# queries on an index built in memory. The player and the card are stand-ins.
include("${tests_dir}/support/sources.cmake")
set(AKA_COMPONENT_DIR "${components_dir}/aka_ui")
include("${AKA_COMPONENT_DIR}/host_tests/fake/sources.cmake")
set(AKA_COMPONENT_DIR "${screen_dir}")
foreach(name actions data draw letter picker play screens view)
    list(APPEND AKA_TEST_SOURCES "${screen_dir}/browse_${name}.c")
endforeach()
set(library_dir "${components_dir}/aka_library")
foreach(name builder finish fold_table index letters mem query text)
    list(APPEND AKA_TEST_SOURCES "${library_dir}/aka_lib_${name}.c")
endforeach()
list(APPEND AKA_TEST_SOURCES
    "${components_dir}/aka_player/aka_queue.c"
    "${components_dir}/aka_ui/aka_ui_console.c"
    "${components_dir}/aka_console/aka_console_exec.c"
    "${components_dir}/aka_console/aka_console_split.c")
# The library's codes come on top of the shared ones, so its folder is first.
list(PREPEND AKA_TEST_INCLUDES "${library_dir}/host_tests/stubs"
     "${components_dir}/aka_tags/host_tests/stubs")
list(APPEND AKA_TEST_INCLUDES
    "${library_dir}"
    "${library_dir}/include"
    "${components_dir}/aka_player"
    "${components_dir}/aka_ui"
    "${components_dir}/aka_ui/include"
    "${components_dir}/aka_console"
    "${components_dir}/aka_input/include")

include("${screen_dir}/host_tests/support/look_spy.cmake")

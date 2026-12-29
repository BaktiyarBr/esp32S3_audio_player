# What every aka_library test links: the portable sources on top of what reading
# tags takes (the sources and stubs of aka_tags and aka_codec).
set(library_dir "${AKA_COMPONENT_DIR}")
set(AKA_COMPONENT_DIR "${library_dir}/../aka_tags")
include("${AKA_COMPONENT_DIR}/host_tests/support/sources.cmake")
set(AKA_COMPONENT_DIR "${library_dir}")

list(APPEND AKA_TEST_INCLUDES "${library_dir}" "${library_dir}/include"
     "${library_dir}/../aka_tags" "${library_dir}/../aka_tags/include")
list(PREPEND AKA_TEST_INCLUDES "${library_dir}/host_tests/stubs")
foreach(source aka_lib_args aka_lib_builder aka_lib_finish aka_lib_fold_table aka_lib_index
        aka_lib_letters aka_lib_mem aka_lib_query aka_lib_scan aka_lib_text)
    list(APPEND AKA_TEST_SOURCES "${library_dir}/${source}.c")
endforeach()

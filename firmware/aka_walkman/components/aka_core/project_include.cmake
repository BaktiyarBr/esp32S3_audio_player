# Call once, after project().
#
# AKA_MODULE and AKA_SHUTDOWN register from constructors, so nothing references
# their object files and the linker would drop them. Link every component that
# belongs to this repository as a whole archive, so a new component registers
# itself without any other edit. The same components get -Wall -Wextra.
function(aka_link_modules)
    idf_build_get_property(components BUILD_COMPONENTS)
    idf_build_get_property(project_dir PROJECT_DIR)
    idf_build_get_property(elf EXECUTABLE GENERATOR_EXPRESSION)
    idf_component_get_property(core_dir aka_core COMPONENT_DIR)
    get_filename_component(shared_dir "${core_dir}" DIRECTORY)

    foreach(name ${components})
        idf_component_get_property(dir ${name} COMPONENT_DIR)
        idf_component_get_property(lib ${name} COMPONENT_LIB)
        cmake_path(IS_PREFIX shared_dir "${dir}" NORMALIZE is_shared)
        cmake_path(IS_PREFIX project_dir "${dir}" NORMALIZE is_local)
        if(NOT (is_shared OR is_local) OR dir MATCHES "/managed_components/")
            continue()
        endif()

        get_target_property(type ${lib} TYPE)
        if(NOT type STREQUAL "STATIC_LIBRARY")
            continue()
        endif()
        target_compile_options(${lib} PRIVATE -Wall -Wextra)

        # A component that asked for WHOLE_ARCHIVE itself is already handled.
        idf_component_get_property(whole ${name} WHOLE_ARCHIVE)
        if(NOT whole)
            target_link_options(${CMAKE_PROJECT_NAME}.elf PRIVATE
                "SHELL:-Wl,--whole-archive $<TARGET_FILE:${lib}> -Wl,--no-whole-archive")
        endif()
    endforeach()
endfunction()

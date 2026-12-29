idf_component_register(SRCS
        aka_lib_args.c
        aka_lib_builder.c
        aka_lib_console.c
        aka_lib_finish.c
        aka_lib_fold_table.c
        aka_lib_index.c
        aka_lib_letters.c
        aka_lib_mem.c
        aka_lib_query.c
        aka_lib_scan.c
        aka_lib_task.c
        aka_lib_text.c
    INCLUDE_DIRS include
    PRIV_REQUIRES aka_console aka_core aka_sd aka_tags esp_event esp_rom esp_timer)

# Sorting and searching 20000 tracks; the default debug build is too slow.
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)

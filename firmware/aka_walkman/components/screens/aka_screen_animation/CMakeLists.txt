set(srcs)
set(frames)
if(CONFIG_AKA_HIDDEN_ANIMATION)
    list(APPEND srcs aka_screen_animation.c)
    # Your own animation, which git ignores, goes before the built-in one. Run
    # `idf.py reconfigure` after adding or removing it. Both have the same file
    # name, because the symbol in the image is named after it.
    if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/local/animation.1bpp")
        list(APPEND frames local/animation.1bpp)
    else()
        list(APPEND frames animation.1bpp)
    endif()
endif()

idf_component_register(SRCS ${srcs}
    PRIV_REQUIRES aka_core aka_lcd aka_ui
    EMBED_FILES ${frames})

# Adds look_spy.c to a test that runs the real UI: the calls of the kit and of
# the type go through it. aka_ui is where aka_look_priv.h is.
list(APPEND AKA_TEST_SOURCES "${CMAKE_CURRENT_LIST_DIR}/look_spy.c")
list(APPEND AKA_TEST_INCLUDES "${CMAKE_CURRENT_LIST_DIR}")
foreach(call look_frame_begin look_rows look_notice look_confirm look_progress look_picker
             look_letter look_poster look_toast_since type_mini type_bold type_stretch)
    list(APPEND AKA_TEST_LIBS "-Wl,--wrap=aka_${call}")
endforeach()

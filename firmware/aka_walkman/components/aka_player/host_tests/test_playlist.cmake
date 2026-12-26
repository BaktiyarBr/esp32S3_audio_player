include("${CMAKE_CURRENT_LIST_DIR}/support/sources.cmake")

# The playlists of the SD fixture pack, written by the pack's own builder.
set(pack "${CMAKE_CURRENT_BINARY_DIR}/playlist_pack")
execute_process(
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/support/make_playlists.py" "${pack}"
    RESULT_VARIABLE made)
if(NOT made EQUAL 0)
    message(FATAL_ERROR "could not write the playlist fixtures (needs the flac tool)")
endif()
file(WRITE "${pack}/include/playlist_pack.h" "#define PLAYLIST_PACK \"${pack}/pack\"\n")
list(APPEND AKA_TEST_INCLUDES "${pack}/include")

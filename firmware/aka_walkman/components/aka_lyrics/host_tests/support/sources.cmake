# The portable sources of aka_lyrics with fakes for its port, the player, the
# session and the queue. Included by every test that uses them.
set(AKA_LYRICS_DIR "${PROJECT_ROOT}/components/aka_lyrics")
foreach(name doc id3 load lrc service text)
    list(APPEND AKA_TEST_SOURCES "${AKA_LYRICS_DIR}/aka_lyrics_${name}.c")
endforeach()
list(APPEND AKA_TEST_SOURCES "${AKA_LYRICS_DIR}/host_tests/support/fake_lyrics.c")
list(APPEND AKA_TEST_INCLUDES
    "${PROJECT_ROOT}/components/aka_tags/host_tests/stubs"
    "${PROJECT_ROOT}/components/aka_codec/host_tests/stubs"
    "${PROJECT_ROOT}/components/aka_codec/include"
    "${PROJECT_ROOT}/components/aka_player/include"
    "${PROJECT_ROOT}/components/aka_console/include"
    "${AKA_LYRICS_DIR}"
    "${AKA_LYRICS_DIR}/include"
    "${AKA_LYRICS_DIR}/host_tests/support")

# The real socket code against a server: tools/fake_mpd.py, started by the test,
# or the one in AKA_MPD_FAKE or AKA_TEST_MPD.
foreach(source conn list net proto)
    list(APPEND AKA_TEST_SOURCES "${AKA_COMPONENT_DIR}/aka_mpd_${source}.c")
endforeach()

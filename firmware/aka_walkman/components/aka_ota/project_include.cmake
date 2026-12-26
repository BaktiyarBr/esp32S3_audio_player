# The firmware version can be given from outside, as x.y.z:
#   AKA_VERSION=1.2.0 idf.py reconfigure build     (or idf.py -DAKA_VERSION=1.2.0 build)
# Without it ESP-IDF takes it from git. Updates need the x.y.z form
# (docs/ota.md).
set(aka_version "$ENV{AKA_VERSION}")
if(DEFINED CACHE{AKA_VERSION})
    set(aka_version "$CACHE{AKA_VERSION}")
endif()
if(aka_version)
    idf_build_set_property(PROJECT_VER "${aka_version}")
endif()

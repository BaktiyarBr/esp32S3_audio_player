// aka_codec's host stub, plus the PSRAM capability this component asks for.
#pragma once

#include_next "esp_heap_caps.h"

#ifndef MALLOC_CAP_SPIRAM
#define MALLOC_CAP_SPIRAM 16
#endif

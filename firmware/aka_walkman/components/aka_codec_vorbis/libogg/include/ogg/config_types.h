/* What libogg's configure writes: the integer types of ogg/os_types.h.
   aka_walkman: written by hand, from stdint.h. */
#ifndef __CONFIG_TYPES_H__
#define __CONFIG_TYPES_H__

#include <stdint.h>

typedef int16_t ogg_int16_t;
typedef uint16_t ogg_uint16_t;
/* int and not int32_t, which is long on the ESP32: Tremor mixes the two. */
typedef int ogg_int32_t;
typedef unsigned int ogg_uint32_t;
typedef int64_t ogg_int64_t;
typedef uint64_t ogg_uint64_t;

_Static_assert(sizeof(ogg_int32_t) == sizeof(int32_t), "ogg_int32_t is 32 bits");

#endif

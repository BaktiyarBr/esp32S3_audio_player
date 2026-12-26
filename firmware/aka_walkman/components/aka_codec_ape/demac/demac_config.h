/*

libdemac - A Monkey's Audio decoder


Copyright (C) Dave Chapman 2007

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110, USA

*/

#ifndef _DEMAC_CONFIG_H
#define _DEMAC_CONFIG_H

/* Build-time choices for libdemac, cut down to the portable C ones. */

#include <inttypes.h>

#define MEM_ALIGN_ATTR __attribute__((aligned(16)))
#define ICODE_ATTR_DEMAC
#define ICONST_ATTR_DEMAC

/* Use to give gcc hints on which branch is most likely taken */
#define LIKELY(x)   __builtin_expect(!!(x), 1)
#define UNLIKELY(x) __builtin_expect(!!(x), 0)

#define FILTER_HISTORY_SIZE 512
#define PREDICTOR_HISTORY_SIZE 512
#define FILTER_BITS 16

#define UDIV32(a, b) ((a) / (b))

typedef int16_t filter_int;

#endif /* _DEMAC_CONFIG_H */

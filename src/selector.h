#ifndef BX_SELECTOR_H
#define BX_SELECTOR_H

#include "biox.h"

/* A nonempty run of ASCII digits is a position, anything else a name.
   Inspect the whole token before converting: an integer parser may report
   overflow before it reaches the byte that makes the selector a name.
   Callers own range checks, zero and grammar rules such as leading dashes. */
static inline int selector_is_position(bx_slice s)
{
    for (size_t i = 0; i < s.len; ++i)
        if (s.data[i] < '0' || s.data[i] > '9')
            return 0;
    return s.len != 0;
}

#endif

#ifndef BX_DECIMAL_H
#define BX_DECIMAL_H

/* Include first: expose the platform locale API before any libc headers. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "biox.h"
#include <fenv.h>
#include <locale.h>
#include <stdlib.h>
#ifdef __APPLE__
#include <xlocale.h>
#endif

bx_status bx_add_numeric_field(bx_moments *acc, bx_slice field, bx_slice missing_token,
                               locale_t locale);
/* NULL for a standalone conversion; otherwise reuse a checked scan's locale. */
bx_status bx_decimal_field(bx_slice s, locale_t *locale, double *result);
/* Any numeric field, for filters and sort keys: integers stay exact, as i64 if
   they fit and otherwise u64, and decimals become f64. locale is as above.
   A decimal of 128 bytes or more needs a temporary copy, unless after points to
   the byte that follows the field and may be changed during the call. */
bx_status bx_number_field(bx_slice field, uint8_t *after, locale_t *locale, bx_value *out);
/* Finite input, rounding already checked by the caller. */
bx_status bx_add_finite(bx_moments *acc, double value);

#endif

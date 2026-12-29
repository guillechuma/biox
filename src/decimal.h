#ifndef BX_DECIMAL_H
#define BX_DECIMAL_H

/* Include first: expose the platform locale API before any libc headers. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "biox.h"
#include <locale.h>
#include <stdlib.h>
#ifdef __APPLE__
#include <xlocale.h>
#endif

bx_status bx_add_numeric_field(bx_moments *acc, bx_slice field, bx_slice missing_token,
                               locale_t locale);
bx_status bx_decimal_parse(bx_slice s, locale_t locale, double *result);

#endif

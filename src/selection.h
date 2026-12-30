#ifndef BX_SELECTION_H
#define BX_SELECTION_H

#include "biox.h"

/* Start number at zero. It counts raw lines, including one that could not be
   read: report failures through bx_selected_error_line. */
bx_status bx_selected_next(bx_lines *lines, bx_selection selection,
                           uint64_t *number, bx_slice *value);
/* The error_line for a scan that failed with status, from bx_selected_next or
   from using its value: number if that line is at fault, otherwise zero. */
uint64_t bx_selected_error_line(const bx_lines *lines, bx_status status, uint64_t number);

#endif

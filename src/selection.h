#ifndef BX_SELECTION_H
#define BX_SELECTION_H

#include "biox.h"

/* Start number at zero. On row errors it identifies the failing raw line. */
bx_status bx_selected_next(bx_lines *lines, bx_selection selection,
                           uint64_t *number, bx_slice *value);

#endif

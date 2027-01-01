#ifndef BX_SEQ_H
#define BX_SEQ_H

#include "biox.h"

enum { BX_SCORES = 94 }; /* '!' to '~' */

/* What each byte is: one bit per bx_alphabet that accepts it, and two more. */
enum { BX_LETTER_GC = 1 << 4, BX_LETTER_OTHER = 1 << 5 }; /* other than A C G T U */
extern const uint8_t bx_letters[256];

/* Index of the first byte outside the alphabet or quality range, or len. */
size_t bx_find_nonletter(bx_slice sequence, bx_alphabet alphabet);
size_t bx_find_nonquality(bx_slice quality);

/* Split a title, without its first byte, at the first space or tab. */
void bx_split_title(bx_slice title, bx_slice *name, bx_slice *description);

/* Whether both exist as the lengths and has_quality say. Bytes are not checked. */
int bx_seq_lengths_valid(const bx_seq *record);

#endif

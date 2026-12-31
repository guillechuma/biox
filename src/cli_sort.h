#ifndef CLI_SORT_H
#define CLI_SORT_H

#include "biox.h"

/* What the options of bx sort ask for. Zero-initialize. */
typedef struct {
    bx_sort_key *keys; /* owned, in the order given; names borrow the arguments */
    size_t count;
    int named;
    size_t memory;        /* zero: the default */
    const char *temp_dir; /* NULL: the default */
} cli_sort;

/* Whether option adds a key. If so, set the key's type and direction. */
int cli_sort_key(const char *option, bx_sort_key *key);
/* Append a key. At most argc keys fit. */
bx_status cli_sort_add(cli_sort *sort, bx_sort_key key, int argc);
/* Digits and an optional K, M or G. Returns NULL, or what is wrong. */
const char *cli_sort_memory(cli_sort *sort, const char *size);
/* Fill in defaults, including TMPDIR, which the library never reads. */
void cli_sort_defaults(cli_sort *sort);
void cli_sort_free(cli_sort *sort);

/* A row over the limit, or temporary storage. Return the exit code.
   line is the last one that was read completely. */
int cli_sort_limit_error(const char *source, uint64_t line);
int cli_sort_temp_error(const char *dir, int err);

/* Whether a stream has an open descriptor: 0, or -1 with errno. */
int cli_sort_check_open(FILE *out);
/* Close the descriptor of a flushed stream, which nothing may use afterwards.
   Returns 0, or -1 with errno. */
int cli_sort_close(FILE *out);

#endif

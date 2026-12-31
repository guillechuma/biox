#ifndef BX_SORT_H
#define BX_SORT_H

/* Include first: decimal.h exposes platform APIs before any libc header. */
#include "decimal.h"

/* Tests of many runs lower these three, so that little data is enough. */
#ifndef SORT_MEMORY_MIN
#define SORT_MEMORY_MIN ((size_t)1 << 20)
#endif
#ifndef SORT_RUNS_MAX
#define SORT_RUNS_MAX 1024 /* at least 4 */
#endif
#ifndef SORT_BUFFER_MAX
#define SORT_BUFFER_MAX ((size_t)1 << 16)
#endif

/* sort_order.c: what the keys say about two rows. */

/* One key of one row. A number is its nearest binary64, as bits that order
   like the value, then what rounding to it lost. Text is an offset into the
   row and a length. Missing is SORT_MISSING in low, which neither reaches. */
typedef struct {
    uint64_t high, low;
} sort_value;
#define SORT_MISSING UINT64_MAX

typedef struct {
    const bx_sort_key *keys;
    size_t *columns; /* zero-based, resolved from keys */
    size_t count;
    uint8_t delimiter;
    bx_slice missing_token;
    locale_t locale; /* set if any key is numeric */
} sort_order;

/* Parse one key from text[offset, offset + len). The byte after it must be
   writable: it is changed for a moment so that no number needs a copy. */
bx_status bx_sort_value(const sort_order *order, size_t key, uint8_t *text,
                        size_t offset, size_t len, sort_value *out);
/* The same for every key of a raw row that was checked before. */
bx_status bx_sort_values(const sort_order *order, uint8_t *text, size_t len, sort_value *out);
/* Eight bytes that decide most comparisons: if they differ, so do the rows,
   in the same direction. If they are equal, use bx_sort_compare. */
uint64_t bx_sort_prefix(const sort_order *order, const sort_value *values, const uint8_t *text);
int bx_sort_compare(const sort_order *order, const sort_value *a, const uint8_t *a_text,
                    const sort_value *b, const uint8_t *b_text);

/* sort_rows.c: rows in memory. Records grow from start in input order. The
   space after them is kept large enough to index and sort them. */

typedef struct {
    size_t len;
    sort_value values[]; /* one per key, then the raw row and a spare byte */
} sort_record;

typedef struct {
    uint64_t prefix;
    sort_record *record;
} sort_entry;

typedef struct {
    const sort_order *order;
    uint8_t *start, *next, *end; /* start is aligned for a record */
    size_t count;
} sort_rows;

/* Bytes for one record. The longest row keeps this from overflowing. */
size_t bx_sort_record_size(const sort_order *order, size_t len);
uint8_t *bx_sort_record_text(const sort_order *order, const sort_record *record);
int bx_sort_rows_fit(const sort_rows *rows, size_t len);
/* Copy the current row of table, which must fit, and parse its keys. A bad
   number sets the table's error_column. */
bx_status bx_sort_rows_add(sort_rows *rows, bx_table *table);
/* Stable. Returns count entries, valid until the next add. */
sort_entry *bx_sort_rows_sort(const sort_rows *rows);

/* sort_temp.c: the only calls that touch temporary files. All return BX_OK or
   BX_TEMP with errno, and retry EINTR. */

/* Create a private file without a name. path is scratch space. */
bx_status bx_temp_open(const char *dir, char *path, size_t capacity, int *fd);
bx_status bx_temp_write(int fd, const uint8_t *data, size_t len, uint64_t offset);
/* Fewer bytes than asked for is a failure. */
bx_status bx_temp_read(int fd, uint8_t *data, size_t len, uint64_t offset);
bx_status bx_temp_close(int fd);

/* sort_runs.c: sorted runs in temporary files, and merging them.

   Runs are listed in input order and only neighbours are merged, so equal rows
   keep their order. New runs have level 0. Merging runs of one level makes
   runs of the next. Levels never increase along the list, and even levels
   live in file 0, odd ones in file 1. The last level is therefore at the end
   of its file, and merging it frees that space for reuse. Each file never
   holds more than the input and its row lengths. */

typedef struct {
    uint64_t start, end; /* offsets in its file */
    size_t longest;      /* bytes of its longest stored row, with the length */
    unsigned level;
} sort_run;

typedef struct {
    const sort_order *order;
    const char *dir;
    int files[2];      /* -1 until needed */
    uint64_t sizes[2]; /* bytes in use */
    size_t header;     /* bytes of the header, which starts file 0 */
    sort_run *runs;    /* room for SORT_RUNS_MAX */
    size_t count;
    uint8_t *buffer; /* for writing */
    size_t buffer_cap, buffer_len;
    size_t read_cap;  /* least buffer for each run being merged */
    bx_arena scratch; /* for merging; also holds the rows while reading */
} sort_runs;

/* What one run needs of the scratch space while it is merged. */
size_t bx_sort_run_memory(const sort_order *order, size_t read_cap, size_t longest);
/* Store the header before any run. */
bx_status bx_sort_runs_header(sort_runs *runs, bx_slice header);
/* Sort and store the rows as one run. The list must not be full. */
bx_status bx_sort_runs_add(sort_runs *runs, const sort_rows *rows);
/* Merge the runs of the last level. Overwrites the scratch space. */
bx_status bx_sort_runs_reduce(sort_runs *runs);
/* Whether one merge can take all runs. */
int bx_sort_runs_fit(const sort_runs *runs);
bx_status bx_sort_runs_copy_header(sort_runs *runs, FILE *out);
/* Close the files. Returns the first failure. */
bx_status bx_sort_runs_close(sort_runs *runs);

typedef struct sort_cursor sort_cursor;

/* A merge in progress. The heap's top holds the row returned last. */
typedef struct {
    const sort_order *order;
    sort_cursor **heap;
    size_t count;
    int started;
} sort_merge;

/* Start merging count neighbours, which must fit in the scratch space. */
bx_status bx_sort_merge_open(sort_merge *merge, sort_runs *runs, const sort_run *first,
                             size_t count);
/* The next row in order, valid until the next call, or BX_EOF. */
bx_status bx_sort_merge_next(sort_merge *merge, bx_slice *row);

#endif

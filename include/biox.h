#ifndef BIOX_H
#define BIOX_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BX_VERSION "0.1.0"

typedef enum {
    BX_OK, BX_EOF, BX_INVALID, BX_OVERFLOW, BX_NOMEM, BX_IO, BX_LIMIT, BX_NOT_FOUND, BX_RANGE,
    BX_NO_HEADER, BX_EMPTY_NAME, BX_DUPLICATE_NAME, BX_WIDTH, BX_FENV
} bx_status;

const char *bx_status_string(bx_status status);

/* Borrowed bytes, not necessarily NUL-terminated. NULL is valid only at len 0. */
typedef struct {
    const uint8_t *data;
    size_t len;
} bx_slice;

int bx_slice_equal(bx_slice a, bx_slice b);
/* Returns a zero-based byte index or s.len when absent. */
size_t bx_slice_find(bx_slice s, uint8_t byte);
/* Nonempty ASCII decimal digits only. On failure result is unchanged. */
bx_status bx_parse_u64(bx_slice s, uint64_t *result);
/* Optional +/- sign. Decimal floats accept dot and e/E exponents, no
   whitespace or nonfinite values. Outputs unchanged on failure. */
bx_status bx_parse_i64(bx_slice s, int64_t *result);
/* Floating-point contract (ADR 012): binary64 with gradual underflow,
   masked traps, dynamic environment support (Clang -ffp-model=strict,
   GCC -frounding-math), no unsafe optimizations and stable FE_TONEAREST, including
   during stream callbacks. Only rounding is checked. Calls may raise flags.
   Unsupported or unknown rounding returns BX_FENV without changing results
   or accumulators for decimal conversions (including values, literals and
   inference) and moment operations. Numeric, grouped and schema scans and
   numeric filters (even integer predicates) reject before I/O, including
   empty input, leaving fresh tables untouched and error_line zero.
   Integer parsing and comparisons of parsed values need no rounding mode. */
bx_status bx_parse_f64(bx_slice s, double *result);

/* Zero-initialize. Owns the descriptor array, never the bytes. Do not copy
   a live vector. Growth invalidates pointers into the descriptor array.
   Input bytes must not overlap that array. Capacity is in slices. */
typedef struct {
    bx_slice *data;
    size_t len, cap;
} bx_slices;

bx_status bx_slices_reserve(bx_slices *v, size_t capacity);
bx_status bx_slices_push(bx_slices *v, bx_slice item);
void bx_slices_clear(bx_slices *v);
void bx_slices_free(bx_slices *v);

/* Replace out with borrowed fields, preserving all empty fields (even for
   empty input). No quoting or trimming. SIZE_MAX disables the field limit.
   On failure out is empty but retains allocated storage. */
bx_status bx_split(bx_slice input, uint8_t delimiter, size_t max_fields, bx_slices *out);

/* Borrow one zero-based field without allocating. Empty is present;
   BX_NOT_FOUND leaves out unchanged. Same splitting rules as bx_split. */
bx_status bx_field(bx_slice input, uint8_t delimiter, size_t index, bx_slice *out);

/* Zero-initialize. Do not copy a live buffer. Growth invalidates views. */
typedef struct {
    uint8_t *data;
    size_t len, cap;
} bx_buf;

bx_slice bx_buf_view(const bx_buf *buf);
bx_status bx_buf_reserve(bx_buf *buf, size_t capacity);
/* src must not overlap the buffer's storage. */
bx_status bx_buf_append(bx_buf *buf, bx_slice src);
void bx_buf_clear(bx_buf *buf);
void bx_buf_free(bx_buf *buf);

/* Owned byte keys, uint64_t values. Zero-initialize, never shallow-copy.
   len counts distinct keys. Other fields are private. Empty keys are valid.
   Input to put/add must not overlap map storage. Failed writes preserve
   entries, but may change capacity and invalidate cursors. */
typedef struct {
    struct bx_map_slot *slots;
    size_t len, cap;
    bx_buf keys;
} bx_map;

/* Reserve for this many distinct entries, not their key bytes. */
bx_status bx_map_reserve(bx_map *map, size_t entries);
/* Missing: BX_NOT_FOUND. Output unchanged on failure. */
bx_status bx_map_get(const bx_map *map, bx_slice key, uint64_t *value);
/* Copy a new key, otherwise replace its value. */
bx_status bx_map_put(bx_map *map, bx_slice key, uint64_t value);
/* Insert delta if absent, otherwise add without wrapping. */
bx_status bx_map_add(bx_map *map, bx_slice key, uint64_t delta);
/* Start cursor at zero. Unspecified order, BX_EOF at end. A mutation
   invalidates cursors and borrowed keys. Do not modify during iteration. */
bx_status bx_map_next(const bx_map *map, size_t *cursor, bx_slice *key, uint64_t *value);
void bx_map_clear(bx_map *map);
void bx_map_free(bx_map *map);

/* Fixed caller-supplied storage. All allocations expire on reset. */
typedef struct {
    uint8_t *data;
    size_t cap, used;
} bx_arena;

bx_arena bx_arena_init(void *storage, size_t capacity);
/* Power-of-two alignment. Returns NULL on zero size, bad alignment or exhaustion. */
void *bx_arena_alloc(bx_arena *arena, size_t size, size_t alignment);
void bx_arena_reset(bx_arena *arena);

/* Borrow the FILE and nonempty scratch storage exclusively during iteration.
   Reads may run ahead. A returned chunk expires on the next read. */
typedef struct {
    FILE *stream;
    uint8_t *scratch;
    size_t capacity;
} bx_reader;

bx_reader bx_reader_init(FILE *stream, void *scratch, size_t capacity);
bx_status bx_reader_next(bx_reader *reader, bx_slice *chunk);
/* Does not flush or close. Caller checks final fflush/fclose. */
bx_status bx_write(FILE *out, bx_slice bytes);

/* Borrow reader exclusively. Do not copy. Always call bx_lines_free.
   max_bytes counts the full raw line, including LF; SIZE_MAX disables the cap. */
typedef struct {
    bx_reader *reader;
    bx_slice pending;
    bx_buf spill;
    size_t max_bytes;
    bx_status status;
} bx_lines;

bx_lines bx_lines_init(bx_reader *reader, size_t max_bytes);
/* BX_OK returns a nonempty raw line borrowed until next/free. Any other
   status is terminal, repeats on next(), and clears the output slice. */
bx_status bx_lines_next(bx_lines *it, bx_slice *line);
void bx_lines_free(bx_lines *it);
/* Borrow the same bytes excluding a final LF or CRLF. Lone CR is data. */
bx_slice bx_line_content(bx_slice line);

/* A table borrows lines exclusively. Do not copy. The first row fixes width.
   If header is true, the first returned row is a nonempty, unique-name
   header. Names are copied; row fields and ending expire at next/free.
   error_column and error_name describe the latest failure only. While status
   is BX_OK, next() clears both before reading, whatever it then returns, and
   resolve() replaces them. Free also clears them. error_name borrows the
   caller's selector bytes, not the table's: keep those bytes alive while
   reading it, and copy both fields to retain a diagnostic. */
typedef struct {
    bx_lines *lines;
    uint8_t delimiter;
    int header;
    uint64_t line;          /* physical, one-based */
    size_t width;
    bx_slices row;
    bx_slice raw;           /* borrowed current row, including its ending */
    bx_slice ending;
    bx_map names;
    size_t error_column;    /* one-based for column errors, otherwise zero */
    bx_slice error_name;    /* borrowed from an unresolved named selector */
    bx_status status;
} bx_table;

bx_table bx_table_init(bx_lines *lines, uint8_t delimiter, int header);
/* Any status but BX_OK is terminal: further calls repeat it and change no
   table field, diagnostics included. On BX_WIDTH, row.len is the observed width. */
bx_status bx_table_next(bx_table *table);
typedef struct {
    size_t index;           /* zero-based unless name is present */
    bx_slice name;          /* borrowed; requires a header */
} bx_column_ref;

/* Resolve after the first row. BX_NOT_FOUND records either error_column (the
   one-based position) or error_name, clearing the other. It is not terminal:
   retry or keep reading. Before the first row, on a terminal table, or for
   index SIZE_MAX without a name, returns BX_INVALID and leaves both unchanged.
   Every other outcome clears both. index is unchanged on failure. */
bx_status bx_table_resolve(bx_table *table, bx_column_ref ref, size_t *index);
/* After a valid header, resolve an exact name to a zero-based index.
   Never touches the table's diagnostics; index is unchanged on failure. */
bx_status bx_table_column(const bx_table *table, bx_slice name, size_t *index);
/* Project the current row in index order, preserving fields and delimiter.
   Preserve the ending except: use CRLF instead of LF if the projection ends
   in CR (field byte or delimiter), and add LF for a sole empty field at EOF.
   Checks all indices before writing. Caller flushes/closes out. */
bx_status bx_table_write(const bx_table *table, const size_t *indices, size_t count, FILE *out);
void bx_table_free(bx_table *table);

/* Inference describes bytes; it never converts or rewrites input. */
typedef enum {
    BX_TYPE_UNKNOWN, BX_TYPE_BOOL, BX_TYPE_I64, BX_TYPE_U64, BX_TYPE_F64, BX_TYPE_TEXT
} bx_type;

/* Tagged scalars. A zeroed value means missing. Text borrows its bytes. */
typedef struct {
    bx_type type;
    union {
        int boolean;
        int64_t i64;
        uint64_t u64;
        double f64;
        bx_slice text;
    } as;
} bx_value;

/* Strict conversion, without missing marker handling. */
bx_status bx_parse_bool(bx_slice field, int *out);
bx_status bx_value_parse(bx_slice field, bx_type type, bx_value *out);
/* Returns -1, 0 or 1 via order. Numeric types interoperate; other types
   must match. Missing, invalid and nonfinite scalars are not ordered. */
bx_status bx_compare(bx_value left, bx_value right, int *order);

typedef enum { BX_EQ, BX_NE, BX_LT, BX_LE, BX_GT, BX_GE } bx_operator;

typedef struct {
    size_t column;       /* zero-based unless name is present */
    bx_slice name;       /* optional borrowed header name */
    bx_operator op;
    bx_value rhs;
} bx_predicate;

/* Parse one comparison. A column of only ASCII digits is a 1-based position
   (BX_INVALID if zero or out of range), otherwise a name. The
   predicate borrows column names and text literals from expression. */
bx_status bx_predicate_parse(bx_slice expression, bx_predicate *out);
bx_status bx_predicate_test(const bx_predicate *predicate, bx_value value, int *matches);
/* Consume a fresh table. Preserve its header and matching raw rows.
   Errors may follow partial output. Caller flushes/closes out. */
bx_status bx_filter(bx_table *table, const bx_predicate *predicate,
                    bx_slice missing_token, FILE *out);

const char *bx_type_name(bx_type type);
/* One field. Empty means unknown; no missing marker is assumed.
   After an optional sign, digits followed by '.', 'e' or 'E', or a leading
   dot followed by a digit, trigger decimal conversion. Such candidates may
   return BX_FENV even if the remaining syntax is invalid. */
bx_status bx_type_infer(bx_slice field, bx_type *out);

typedef struct {
    bx_slice name;  /* borrowed from schema, empty without a header */
    bx_type type;
    uint64_t missing;
} bx_column;

/* Zero-initialize. Owns columns and header bytes. Never shallow-copy. */
typedef struct {
    bx_column *columns;
    size_t width;
    uint64_t rows;  /* excludes header */
    bx_buf names;
} bx_schema;

/* Consume a fresh table. Skip empty fields and exact missing_token matches.
   Replace result only on success. On structural failure inspect table as
   for bx_table_next. Result survives table destruction. */
bx_status bx_schema_read(bx_table *table, bx_slice missing_token, bx_schema *result);
void bx_schema_free(bx_schema *schema);

typedef struct {
    bx_slice value;
    uint64_t count;
} bx_freq_entry;

/* Zero-initialize. Entries borrow keys from counts. Do not copy or mutate.
   After success entries[0..counts.len) is ordered by descending count,
   then ascending unsigned bytes. Release with bx_freq_free. */
typedef struct {
    bx_map counts;
    bx_freq_entry *entries;
    uint64_t total;
} bx_freq;

typedef struct {
    size_t column;       /* zero-based, SIZE_MAX for whole line content */
    uint8_t delimiter;
    int header;          /* discard the first physical line */
} bx_selection;

typedef bx_selection bx_freq_options;

/* Consume lines to EOF. On failure result is unchanged; error_line is
   one-based (including header), or zero for non-row errors. On success
   replace the previous result. */
bx_status bx_freq_read(bx_lines *lines, bx_freq_options options,
                       bx_freq *result, uint64_t *error_line);
void bx_freq_free(bx_freq *result);

/* Zero-initialize. Value type; only count and missing are public counters.
   Updates and merges are transactional. Merge disjoint partitions only. */
typedef struct {
    uint64_t count, missing;
    double min, max, sum, correction;
    double origin, offset, scale, squares;
} bx_moments;

typedef struct {
    uint64_t count, missing;
    double min, max, sum, mean, variance, stddev;
} bx_summary;

bx_status bx_moments_add(bx_moments *acc, double value);
bx_status bx_moments_merge(bx_moments *acc, const bx_moments *other);
/* With zero observations only counts and sum are defined. Variance and
   stddev require count > (sample ? 1 : 0). Undefined fields are zeroed. */
bx_status bx_moments_summary(const bx_moments *acc, int sample, bx_summary *out);
/* Missing = empty or exact token match. Missing columns are errors.
   Replace result only on success. error_line follows bx_freq_read. */
bx_status bx_numeric_read(bx_lines *lines, bx_selection selection, bx_slice missing_token,
                          bx_moments *result, uint64_t *error_line);

typedef struct {
    bx_slice key;           /* borrowed from the result's index */
    bx_moments moments;
} bx_group;

/* Zero-initialize. Never shallow-copy or mutate. Entries [0, index.len)
   follow first appearance; index maps owned raw keys to entry positions. */
typedef struct {
    bx_map index;
    bx_group *entries;
    uint64_t rows;
} bx_groups;

/* Consume a fresh table. Missing rules apply only to the numeric value.
   Replace result only on success. Inspect table for row/column diagnostics. */
bx_status bx_groups_read(bx_table *table, bx_column_ref group, bx_column_ref value,
                         bx_slice missing_token, bx_groups *result);
void bx_groups_free(bx_groups *groups);

/* Zero-initialize. LF delimits lines; a final unterminated line counts. */
typedef struct {
    uint64_t bytes, newlines;
    int unterminated;
} bx_stats;

bx_status bx_stats_update(bx_stats *stats, bx_slice bytes);
uint64_t bx_stats_lines(const bx_stats *stats);
bx_status bx_inspect(bx_reader *reader, bx_stats *result);
bx_status bx_head(FILE *in, FILE *out, uint64_t lines);

#ifdef __cplusplus
}
#endif
#endif

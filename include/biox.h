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
    BX_NO_HEADER, BX_EMPTY_NAME, BX_DUPLICATE_NAME, BX_WIDTH, BX_FENV,
    BX_TRUNCATED, BX_CORRUPT, BX_TEMP, BX_MALFORMED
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
   inference) and moment operations. Numeric, grouped and schema scans, sorts
   with a numeric key and numeric filters (even integer predicates) reject
   before I/O, including empty input, leaving fresh tables untouched and
   error_line zero.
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
   Reads may run ahead. A returned chunk expires on the next read.
   If source is set, it replaces the FILE: it fills up to capacity bytes of
   scratch and returns BX_OK with a nonempty chunk, or another status with an
   empty one. The reader borrows context. Create readers with bx_reader_init
   or bx_gzip_reader. */
typedef struct {
    FILE *stream;
    uint8_t *scratch;
    size_t capacity;
    bx_status (*source)(void *context, void *scratch, size_t capacity, bx_slice *chunk);
    void *context;
} bx_reader;

bx_reader bx_reader_init(FILE *stream, void *scratch, size_t capacity);
bx_status bx_reader_next(bx_reader *reader, bx_slice *chunk);
/* Does not flush or close. Caller checks final fflush/fclose.
   For every function that writes to a FILE: open output streams before inputs. A
   file opened while stdout or another output descriptor is closed can take its
   number and be overwritten. Input and output must not be the same file. */
bx_status bx_write(FILE *out, bx_slice bytes);

/* Gzip and BGZF input (ADR 014). Programs that call these functions link with
   -lz; others need not. A member with a BC extra subfield of length 2 is a
   BGZF block and makes the whole input BGZF.
   BX_TRUNCATED: the input is empty, ends inside a member, or is BGZF whose
   last member is not an empty block. Bytes after the last member that begin a
   gzip header and then stop count as a cut member.
   BX_CORRUPT: anything else that is not a sequence of complete members. This
   includes other bytes after the last one, even zeros; a BGZF block that
   decodes to more than 65,536 bytes; an extra field that does not divide into
   subfields; and BC subfields that disagree.
   Plain gzip cut exactly between members is a valid file and cannot be
   detected.

   Unverified output: a member's checksum follows its data, so output can
   precede an error. Trust it only after BX_EOF.

   Memory: a few hundred bytes plus what zlib allocates, about 40 KiB, fixed
   however long the input or its lines are. Output has no size limit and a tiny
   file can hold one huge line: cap bx_lines for untrusted input. */

/* Decode memory, without I/O. Zero-initialize. Do not copy a live decoder.
   Fields are private. Allocates on first use; free it even after a failure. */
typedef struct {
    struct bx_gzip_state *state;
    bx_status status;
} bx_gzip_decoder;

/* Consume bytes from the front of input, advancing it, and write up to
   capacity bytes to out, which must not overlap input. end says that nothing
   follows this input.
   BX_OK, nonempty chunk: decoded bytes, borrowed from out. Call again with
   what is left of input, even if that is empty: more output may be held.
   BX_OK, empty chunk: all input was used and nothing is held. Supply more
   input or set end.
   BX_EOF: every member was verified and end was set.
   Any other status, BX_NOMEM included, is terminal like BX_EOF: it repeats
   and clears chunk. BX_INVALID has two causes. For an empty out or a NULL
   nonempty input it changes nothing: retry with valid arguments. With valid
   arguments, the zlib found at run time does not match the header biox was
   built with; that is terminal, on the first call. */
bx_status bx_gzip_decode(bx_gzip_decoder *decoder, bx_slice *input, int end,
                         void *out, size_t capacity, bx_slice *chunk);
/* Release and reset, ready for a new input. */
void bx_gzip_decoder_free(bx_gzip_decoder *decoder);

/* Decode a POSIX file descriptor through a bx_reader. Borrows the descriptor
   and the nonempty compressed buffer exclusively; the caller closes the
   descriptor. Do not copy a live source. Fields are private. */
typedef struct {
    bx_gzip_decoder decoder;
    int fd;
    uint8_t *buffer;
    size_t capacity;
    bx_slice pending;
    int end;
    int error;
} bx_gzip_source;

/* Decoding starts at the descriptor's current offset and reads ahead. Bytes
   already buffered in a FILE are not seen, so pass a descriptor that nothing
   else has read from, in blocking mode. */
bx_gzip_source bx_gzip_source_init(int fd, void *buffer, size_t capacity);
/* The source must stay in place and outlive the reader. Scratch receives
   decoded bytes and must not overlap the compressed buffer. The reader
   returns decoded bytes before it reads again, so a chunk may be short.
   Interrupted reads (EINTR) are retried. Other read failures, including
   EAGAIN from a nonblocking descriptor, return BX_IO and set errno. All
   statuses but BX_OK repeat, BX_IO with the same errno. */
bx_reader bx_gzip_reader(bx_gzip_source *source, void *scratch, size_t capacity);
/* Frees the decoder. Does not close the descriptor. */
void bx_gzip_source_free(bx_gzip_source *source);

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
   While status is BX_OK, next() clears error_column and error_name before
   reading, whatever it then returns. See bx_table_resolve for lookup rules.
   Free clears both fields. error_name borrows the caller's selector bytes:
   keep those bytes alive while reading it, or copy the bytes to retain it. */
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
   Errors may follow partial output. Caller flushes/closes out, which must not
   be the input file (see bx_write). */
bx_status bx_filter(bx_table *table, const bx_predicate *predicate,
                    bx_slice missing_token, FILE *out);

/* One sort key. Numbers follow bx_filter: integers in [-2^63, 2^64) are
   exact, decimals are binary64, and the two compare without rounding integers.
   Text compares unsigned bytes. */
typedef struct {
    bx_column_ref column;
    int numeric;
    int descending;
} bx_sort_key;

typedef struct {
    size_t memory;          /* bytes, at least 1 MiB */
    const char *temp_dir;   /* NULL: never use temporary files */
    bx_slice missing_token;
} bx_sort_options;

/* Consume a fresh table and write its header, then its rows in order (ADR 015).
   Later keys break ties; rows equal on every key keep their input order. Empty
   fields and exact missing_token matches come last in both directions, for
   text too. Bytes do not change, except that a last input row without a line
   ending gets LF if another row now follows it, or CRLF if it ends in CR.
   Borrows everything and frees all it allocated. Caller flushes/closes out.
   The descriptor of out must be open: a temporary file could otherwise get the
   same number and be overwritten.

   Memory: one block of options->memory bytes holds rows, keys, buffers and all
   bookkeeping. Pages are used only as rows arrive. Each row takes its length
   plus about 32 bytes and 16 per key. Outside the block are a C locale and what
   the table and its lines hold: up to about 3 times the longest row, 16-32
   bytes per column (more while growing) and the header names.

   Longest line, header and line ending included:
       memory / 2 - 50176 - 20 * count
   bytes, or none if that is not positive. The call lowers max_bytes of the
   table's lines to this, unless it is already smaller, and restores it.

   Temporary space: none if the rows fit in the block. Otherwise at most two
   files in temp_dir, together the input plus 1-2 bytes per row under 16 KiB
   (more for longer ones), or twice that if one merge is not enough. They are
   private and unlinked at once: a killed process can leave one empty file.

   Before reading: BX_INVALID for no keys, less than 1 MiB, an empty temp_dir or
   a table that is not fresh, BX_NO_HEADER for a name without a header, BX_FENV
   for a numeric key without nearest rounding, and BX_NOMEM for the block or the
   locale. All input is read and checked before the first byte of output.

   BX_LIMIT has two causes. If table->status is BX_LIMIT too, the line after
   table->line is too long. Otherwise the rows do not fit, starting with
   table->line, and temp_dir is NULL.
   A bad number, a missing column or a structural error is on table->line, with
   error_column or error_name as for bx_table_next and bx_table_resolve.
   BX_IO is the input if table->status is BX_IO, otherwise out. BX_TEMP is
   temporary storage, with errno. Once table->status is BX_EOF, BX_IO and
   BX_TEMP can follow partial output, and BX_TEMP from closing a file follows
   all of it. A file size limit can end the process by signal. */
bx_status bx_sort(bx_table *table, const bx_sort_key *keys, size_t count,
                  const bx_sort_options *options, FILE *out);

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

/* Consume lines to EOF. On failure result is unchanged. error_line is the
   one-based number of the line at fault, counted from the first line this call
   reads, header included: a missing column, an invalid or out-of-range number,
   an overflow caused by its value, or a line over the cap of lines. Otherwise
   it is zero, as for BX_NOMEM and any failure of the reader, even within a
   line. So BX_INVALID with a line is a bad number. On success replace the
   previous result. */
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

/* FASTQ and FASTA (ADR 018). Each alphabet accepts both cases.
   ANY: A-Z, '*', '-' and '.'. DNA: A C G T R Y S W K M B D H V N. RNA: the same
   with U instead of T. PROTEIN: A-Z and '*'. */
typedef enum {
    BX_ALPHABET_ANY, BX_ALPHABET_DNA, BX_ALPHABET_RNA, BX_ALPHABET_PROTEIN
} bx_alphabet;

/* Why a file is BX_MALFORMED. */
typedef enum {
    BX_SEQ_NONE,
    BX_SEQ_START,       /* a record does not start with '@' or '>' */
    BX_SEQ_NAME,        /* empty name */
    BX_SEQ_TITLE,       /* CR in a title or in the + line */
    BX_SEQ_LETTER,      /* byte outside the alphabet */
    BX_SEQ_PLUS,        /* the third line does not start with '+' */
    BX_SEQ_PLUS_NAME,   /* the name after '+' is not the record's */
    BX_SEQ_QUALITY,     /* quality byte outside '!' to '~' */
    BX_SEQ_LENGTH,      /* sequence and quality lengths differ */
    BX_SEQ_END          /* the file ends before the fourth line */
} bx_seq_error;

const char *bx_seq_error_string(bx_seq_error error);

/* A record with borrowed parts. The name ends at the first space or tab of the
   title; the description is all that follows that byte. Quality bytes are a
   score plus 33. An empty quality differs from none: has_quality tells. */
typedef struct {
    bx_slice name, description, sequence, quality;
    int has_quality;
} bx_seq;

/* Reads four-line FASTQ. Borrows lines exclusively, from their current position.
   Do not copy. Always call bx_fastq_free. The alphabet is the caller's choice. */
typedef struct {
    bx_lines *lines;
    bx_alphabet alphabet;
    bx_seq record;        /* borrowed until the next read or free */
    uint64_t number;      /* records started, one-based: their first line was read */
    uint64_t line;        /* last line read, one-based */
    bx_seq_error error;   /* set only with BX_MALFORMED */
    uint8_t byte;         /* the rejected byte, for BX_SEQ_LETTER and BX_SEQ_QUALITY */
    bx_status status;
    bx_buf storage;       /* private */
} bx_fastq;

bx_fastq bx_fastq_init(bx_lines *lines, bx_alphabet alphabet);
/* BX_OK sets record. Any other status is terminal, repeats and empties record.
   BX_EOF: every record was complete and valid.
   BX_MALFORMED: error is the cause, in record number, on line. Lines are checked
   in order; within a line, bytes come before the name or length. With BX_SEQ_END,
   line is the last one present. Repeated names are not checked.
   BX_INVALID: unknown alphabet, before reading, or from lines.
   Others come from lines or allocation. With BX_LIMIT the long line is line + 1.
   Memory: two buffers that at most double as they grow, one for the longest
   title and sequence together, and one in lines for the longest line. Cap lines
   for untrusted input. */
bx_status bx_fastq_next(bx_fastq *reads);
/* Does not free lines. */
void bx_fastq_free(bx_fastq *reads);

/* Write FASTQ if the record has quality, otherwise FASTA with at most width
   letters per line, or all on one line if width is 0. Writes LF, a bare '+' and
   a space before a nonempty description. An empty FASTA sequence has no line.
   BX_INVALID, with nothing written, if width is not 0 for FASTQ or if reading it
   back would differ: an empty name, a space or tab in it, CR or LF in the title,
   a byte outside BX_ALPHABET_ANY or '!' to '~', unequal lengths, or a quality
   without has_quality. After BX_IO part may have been written. Caller flushes
   and closes out (see bx_write). */
bx_status bx_seq_write(const bx_seq *record, size_t width, FILE *out);

/* Counts over records. Zero-initialize. Owns memory: never shallow-copy, and
   always call bx_seq_stats_free. Fields are private. Only integers are added, so
   neither order nor merging changes a result.
   Memory: fixed tables and one entry per distinct length.
   Failed calls leave all counts unchanged. BX_OVERFLOW: a count exceeds 64 bits. */
typedef struct {
    uint64_t records, letters, gc, other;
    uint64_t scores[94];
    bx_map lengths;
    struct { uint64_t letters, gc, other; } open;
} bx_seq_stats;

/* Add a whole record. Names are not looked at. BX_INVALID for a byte outside
   BX_ALPHABET_ANY or '!' to '~', unequal lengths, or a quality without
   has_quality. */
bx_status bx_seq_stats_add(bx_seq_stats *stats, const bx_seq *record);
/* Add part of a sequence without quality. Its letters are kept apart until
   bx_seq_stats_end counts the record. An empty piece changes nothing. Between a
   nonempty piece and the end, the other functions but free return BX_INVALID. */
bx_status bx_seq_stats_piece(bx_seq_stats *stats, bx_slice piece);
/* End a record given in pieces, or add an empty one if there were none. After a
   failure the record is still open. */
bx_status bx_seq_stats_end(bx_seq_stats *stats);
/* Add the counts of other records. from is not changed. */
bx_status bx_seq_stats_merge(bx_seq_stats *into, const bx_seq_stats *from);

/* Undefined values are zero. They are, without records: shortest to n50; if
   other_letters equals letters: gc; if scored is zero: all that follow it. */
typedef struct {
    uint64_t records, letters;
    uint64_t shortest, longest;
    double mean_length;
    uint64_t n50;           /* the largest length L such that records of length L
                               or more hold at least half of all letters */
    double gc;              /* (G + C) / (A + C + G + T + U) */
    uint64_t other_letters; /* not A, C, G, T or U */
    uint64_t scored;        /* letters that have a score */
    int lowest_score, highest_score;
    double q20, q30;        /* share of scores of at least 20, or 30 */
    double mean_error;      /* mean of 10^(-score/10); the mean quality is
                               -10 log10 of it */
} bx_seq_summary;

/* Needs round-to-nearest (ADR 012), even without records: otherwise BX_FENV.
   Allocates for the distinct lengths during the call. */
bx_status bx_seq_stats_summary(const bx_seq_stats *stats, bx_seq_summary *out);
/* Release and reset, ready for new records. */
void bx_seq_stats_free(bx_seq_stats *stats);

/* Zero-initialize. LF delimits lines; a final unterminated line counts. */
typedef struct {
    uint64_t bytes, newlines;
    int unterminated;
} bx_stats;

bx_status bx_stats_update(bx_stats *stats, bx_slice bytes);
uint64_t bx_stats_lines(const bx_stats *stats);
bx_status bx_inspect(bx_reader *reader, bx_stats *result);
/* Copy up to this many lines, stopping exactly after the last LF. Returns
   without waiting for more input on a live FILE. Other threads cannot use in
   during the call, or out from the first byte of a line to its last. Locks in,
   then out: a thread that holds out must not wait for in. Can run forever if
   out is the file of in: see bx_write. */
bx_status bx_head(FILE *in, FILE *out, uint64_t lines);
/* The same for any reader, such as gzip. Writes whole chunks up to the last
   requested LF and buffers no lines. Discards the rest of that chunk and does
   not check input past it. BX_OK at the last LF or at the end of input. On
   failure, earlier output may have been written. Zero lines reads nothing.
   Over a live FILE use bx_head: a plain reader may wait for a full chunk. */
bx_status bx_reader_head(bx_reader *reader, FILE *out, uint64_t lines);

#ifdef __cplusplus
}
#endif
#endif

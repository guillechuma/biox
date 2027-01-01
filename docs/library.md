# Use biox from C

Start with the [program in the README](../README.md#use-it-from-c): it shows how to
compile and link. [`include/biox.h`](../include/biox.h) documents every function.
This guide explains how the parts work together.

The library uses only the system libc and libm, plus zlib if you read gzip. Numeric
parsing requires `newlocale` and `strtod_l` (macOS or glibc Linux).

- [Read gzip and BGZF](#read-gzip-and-bgzf)
- [Iterate over lines](#iterate-over-lines)
- [Split plain delimited rows](#split-plain-delimited-rows)
- [Count distinct lines](#count-distinct-lines)
- [Read tables](#read-tables)
- [Filter a table](#filter-a-table)
- [Sort a table](#sort-a-table)
- [Infer types](#infer-types)
- [Rank frequencies](#rank-frequencies)
- [Summarize numbers](#summarize-numbers)
- [Read and write FASTQ](#read-and-write-fastq)
- [Summarize sequences](#summarize-sequences)

Pass valid pointers unless documented otherwise. Slices borrow bytes. Buffers own heap storage and must be freed. Arenas borrow fixed storage and never grow. Readers borrow both the stream and scratch space; callers close streams. The API is experimental.

## Read gzip and BGZF

A `bx_gzip_source` decodes a POSIX file descriptor. The reader made from it
works with `bx_inspect`, `bx_lines` and therefore tables. This program counts
the lines of compressed standard input. Add `-lz` to link it; programs that
do not use gzip need no zlib.

```c
#include "biox.h"
#include <inttypes.h>

int main(void)
{
    static uint8_t compressed[65536], scratch[65536];
    bx_gzip_source source = bx_gzip_source_init(0, compressed, sizeof compressed);
    bx_reader reader = bx_gzip_reader(&source, scratch, sizeof scratch);
    bx_stats stats;
    bx_status status = bx_inspect(&reader, &stats);
    bx_gzip_source_free(&source);
    if (status != BX_OK) {
        fprintf(stderr, "%s\n", bx_status_string(status));
        return 1;
    }
    printf("%" PRIu64 " lines\n", bx_stats_lines(&stats));
    return 0;
}
```

You choose gzip explicitly; nothing is detected. The caller owns both buffers
and closes the descriptor. Pass one that nothing else has read from, because
bytes already buffered in a `FILE` are not seen. The source must stay in
place and outlive its reader. Free it after the reader's last use.

- **`BX_TRUNCATED`:** the input is empty or ends inside a member, or BGZF
  lacks its final empty block. One BGZF block makes the whole input BGZF.
- **`BX_CORRUPT`:** any other damage, input that is not gzip, a BGZF block that
  decodes to more than 64 KiB, or bytes after the last member, even zeros.
  Only bytes that begin another gzip header count as truncated instead.
- **Not detectable:** plain gzip cut exactly between members is a valid file.
- **Trust results only after `BX_EOF`.** A checksum follows its data, so
  bytes can arrive before an error. Operations that return a result, such as
  `bx_inspect` and `bx_freq_read`, already keep the old one on failure.
- **Memory** is about 40 KiB plus your buffers, whatever the input size. Set
  a finite `bx_lines` limit for untrusted input: a 64 KiB file can hold one
  64 MiB line.

`bx_reader_head` copies the first lines from any reader. On a live pipe it
returns as soon as the producer has flushed them. It does not check input
beyond that point. For a plain `FILE`, keep using `bx_head`.

To decode memory, use the decoder alone. Given `bx_slice input` with the
whole compressed input:

```c
bx_gzip_decoder decoder = {0};
uint8_t out[4096];
bx_slice chunk;
bx_status status;
while ((status = bx_gzip_decode(&decoder, &input, 1, out, sizeof out, &chunk)) == BX_OK)
    fwrite(chunk.data, 1, chunk.len, stdout);
bx_gzip_decoder_free(&decoder);
if (status != BX_EOF)
    fprintf(stderr, "%s\n", bx_status_string(status));
```

The `1` says that no input follows. When input arrives in pieces, pass 0 and
call again until the chunk is empty, then supply the next piece. Pass 1 with
the last piece, or with an empty input afterwards. Without it you never get
`BX_EOF` or `BX_TRUNCATED`, so a cut file goes unnoticed.

## Iterate over lines

See the [glossary](glossary.md) for precise lifetime and text semantics.
Given an initialized `bx_reader reader`, use one iterator at a time:

```c
bx_lines it = bx_lines_init(&reader, 1024 * 1024); /* 1 MiB raw line limit */
bx_slice raw;
bx_status status;
while ((status = bx_lines_next(&it, &raw)) == BX_OK) {
    bx_slice content = bx_line_content(raw);
    printf("%zu bytes of content\n", content.len);
}
bx_lines_free(&it);
if (status != BX_EOF)
    fprintf(stderr, "%s\n", bx_status_string(status));
```

The iterator borrows complete LF-terminated lines directly from the chunk.
Other lines use a reusable buffer. Do not mix direct reads with iteration:
stopping early discards pending read-ahead. For untrusted inputs set a finite
limit. The iterator uses block reads, not interactive line buffering.

## Split plain delimited rows

Reuse a zero-initialized `bx_slices` across rows. The vector owns descriptors
only. Consume fields **before** advancing the line iterator, or copy the bytes
you need to keep. This is a byte splitter, not a quoted CSV parser.

```c
bx_slices fields = {0};
bx_lines rows = bx_lines_init(&reader, 1024 * 1024);
bx_slice row;
bx_status status;
while ((status = bx_lines_next(&rows, &row)) == BX_OK) {
    status = bx_split(bx_line_content(row), '\t', 4096, &fields);
    if (status != BX_OK)
        break;
    printf("%zu fields, first is %zu bytes\n", fields.len, fields.data[0].len);
}
bx_slices_free(&fields);
bx_lines_free(&rows);
if (status != BX_EOF)
    fprintf(stderr, "%s\n", bx_status_string(status));
```

Splitting takes linear time and stores one descriptor per field. Capacity
grows geometrically and is reused. The field limit rejects oversized rows
with `BX_LIMIT` and leaves no partial result. Empty fields count toward it.

## Count distinct lines

`bx_map` maps arbitrary byte strings to 64-bit unsigned values. It copies a
key on first insertion, so you can advance the reader immediately. Given an
initialized `bx_reader reader`:

```c
bx_map counts = {0};
bx_lines lines = bx_lines_init(&reader, 1024 * 1024);
bx_slice raw;
bx_status status;
while ((status = bx_lines_next(&lines, &raw)) == BX_OK) {
    status = bx_map_add(&counts, bx_line_content(raw), 1);
    if (status != BX_OK)
        break;
}
bx_lines_free(&lines);
if (status == BX_EOF)
    printf("%zu distinct lines\n", counts.len);
else
    fprintf(stderr, "%s\n", bx_status_string(status));
bx_map_free(&counts);
```

`bx_map_put` replaces a value. `bx_map_add` starts absent keys at zero and
rejects overflow without changing the value. `bx_map_get` distinguishes a
missing key (`BX_NOT_FOUND`) from a stored zero. To enumerate entries, pass a
zero-initialized `size_t` cursor to `bx_map_next` until `BX_EOF`. Order is
unspecified. Copy returned keys before using them as input to a map mutation.

Slots use linear probing with a 75% load ceiling; key bytes are packed in
one growable buffer. Reserving entries does not reserve key bytes. Clear
retains both allocations. Budget memory for **all distinct keys**, not just
one input line. Hashing is linear in key length; expected probe count is
constant for well-distributed keys. The deterministic hash is not hardened
against adversarial collisions. Individual deletion is not supported.

## Read tables

`bx_table_init` borrows a `bx_lines` iterator. `bx_table_next` returns the
header as the first row when requested. After that first successful read,
`bx_table_column` resolves a name to a zero-based index. Reuse that index
on later rows. Fields in `table.row` expire at the next read. To probe
optional columns, call `bx_table_resolve`: `BX_NOT_FOUND` records the
selector in `error_column` or `error_name` and iteration can continue.
Copy the name bytes if you need to retain them. The next valid
`bx_table_resolve` or `bx_table_next` replaces or clears the diagnostic;
`bx_table_column` leaves it alone. After a terminal read, repeated reads
return the same status and diagnostics. Call
`bx_table_write` with an index array to emit the current row, or just keep
iterating to validate. Expect `BX_EOF` on success. Call `bx_table_free`
before freeing the line iterator, including on failure.

## Filter a table

Parse a borrowed expression with `bx_predicate_parse` and pass it to
`bx_filter` with a fresh `bx_table`, a missing-marker slice and output stream.
For individual typed scalars use `bx_value_parse`, `bx_compare` and
`bx_predicate_test`. Keep the expression alive while using its predicate.

## Sort a table

`bx_sort` writes the rows of a table in order, within a memory limit that you
choose. [`bx sort`](cli.md#sort-rows) is built on it. This program sorts standard input
by the column `chrom`, then by `start` as a number:

```c
#include "biox.h"

int main(void)
{
    static uint8_t scratch[65536];
    bx_reader reader = bx_reader_init(stdin, scratch, sizeof scratch);
    bx_lines lines = bx_lines_init(&reader, SIZE_MAX);
    bx_table table = bx_table_init(&lines, '\t', 1);
    const bx_sort_key keys[] = {
        {.column = {.name = {(const uint8_t *)"chrom", 5}}},
        {.column = {.name = {(const uint8_t *)"start", 5}}, .numeric = 1}
    };
    const bx_sort_options options = {
        .memory = 256u << 20, .temp_dir = "/tmp",
        .missing_token = {(const uint8_t *)"NA", 2}
    };
    bx_status status = bx_sort(&table, keys, 2, &options, stdout);
    if (status == BX_OK && fflush(stdout))
        status = BX_IO;
    if (status != BX_OK)
        fprintf(stderr, "%s\n", bx_status_string(status));
    bx_table_free(&table);
    bx_lines_free(&lines);
    return status != BX_OK;
}
```

- **Order.** Numbers compare as in [`bx filter`](cli.md#filter-rows): integers are
  exact and a bad number is an error. Text compares bytes, so `chr10` comes
  before `chr2`. Missing values come last, in both directions. Rows that are
  equal on every key keep their input order.
- **Memory.** `memory` is at least 1 MiB and covers everything but the table
  reader. Small inputs use only a little of a large limit. But all of it is
  reserved at the start, which can fail with `BX_NOMEM` where the system
  accounts for memory strictly.
- **Long rows.** A row may take just under half of `memory`; `biox.h` has the
  exact formula. A longer one is refused while it is being read.
- **Temporary files.** Rows that do not fit go to at most two private files in
  `temp_dir`, about as large as the input, or twice that under a small limit.
  With `temp_dir` NULL you get `BX_LIMIT` instead. The library does not read
  `TMPDIR`. The files have no name, so nothing remains even if the process is
  killed, except possibly one empty file.
- **Errors.** Nothing is written until all input is read and checked. After
  that, a failed read of temporary storage (`BX_TEMP`) or a failed write
  (`BX_IO`) can follow partial output. `biox.h` says which line is at fault.

Code that handles every `bx_status` needs a case for `BX_TEMP`.

## Infer types

Call `bx_type_infer` on a single slice (no special marker), or pass a fresh
`bx_table` and a marker to `bx_schema_read`. Zero-initialize the `bx_schema`
result. It owns its names independently of the table; call `bx_schema_free`
when finished.

## Rank frequencies

Call `bx_freq_read` with a `bx_lines` iterator and
`bx_freq_options`. Set `.column = SIZE_MAX` for whole lines, or a zero-based
index and explicit delimiter for fields. Zero-initialize the `bx_freq` result;
release it with `bx_freq_free`. See [architecture](architecture.md) for
lifetimes and limits, and [conventions](conventions.md) for C idioms.

## Summarize numbers

`bx_numeric_read` accepts a `bx_selection`, a missing-marker
slice and a line iterator. Or accumulate numbers directly, with no I/O:

```c
bx_moments left = {0}, right = {0};
bx_summary summary;
if (bx_moments_add(&left, 1.0) == BX_OK &&
    bx_moments_add(&right, 3.0) == BX_OK &&
    bx_moments_merge(&left, &right) == BX_OK &&
    bx_moments_summary(&left, 0, &summary) == BX_OK)
    printf("population variance: %g\n", summary.variance);
```

### Grouped summaries

`bx_groups_read` consumes a fresh `bx_table`. The result owns its keys and can be
used after the table is freed. Each entry retains mergeable moments:

```c
bx_groups groups = {0};
bx_column_ref key = {.index = 0}, value = {.index = 1};
bx_slice missing = {(const uint8_t *)"NA", 2};
bx_status status = bx_groups_read(&table, key, value, missing, &groups);
if (status == BX_OK) {
    for (size_t i = 0; i < groups.index.len; ++i) {
        bx_summary s;
        status = bx_moments_summary(&groups.entries[i].moments, 0, &s);
        if (status != BX_OK)
            break;
        /* Use groups.entries[i].key and s. */
    }
}
bx_groups_free(&groups);
```

### Floating-point environment

Library callers must use binary64 with gradual underflow, masked traps,
stable round-to-nearest (`FE_TONEAREST`) and no unsafe optimizations, even
during stream callbacks. Only rounding is checked; calls may raise exception
flags. The Makefile enables dynamic floating-point environments. Compile
client code that changes or runs under nondefault modes with
`-ffp-model=strict` (Clang) or `-frounding-math` (GCC) too; including
`biox.h` does not change compiler settings.

Decimal conversions (including literals and inference) and moment
operations return `BX_FENV` for unsupported or unknown rounding, preserving
results. Numeric and grouped stats, schema and numeric filters (including
integer predicates) reject before reading or writing, even on empty input.
Integer parsing, comparisons of parsed values and nonnumeric filters are
unaffected. Single-field inference skips decimal conversion for text like
`example` or `.name`. After an optional sign, digits followed by a dot or
exponent marker, or a dot followed by a digit, start a decimal candidate.
Even malformed candidates such as `1e+` can therefore return `BX_FENV`.
Update exhaustive status handlers for the appended enum value;
see [ADR 012](decisions/012-floating-point-environment.md).

## Read and write FASTQ

`bx_fastq` returns one checked record at a time. This program copies standard input and
stops at the first error:

```c
#include "biox.h"
#include <inttypes.h>

int main(void)
{
    static uint8_t scratch[65536];
    bx_reader reader = bx_reader_init(stdin, scratch, sizeof scratch);
    bx_lines lines = bx_lines_init(&reader, 64 * 1024 * 1024); /* 64 MiB per line */
    bx_fastq reads = bx_fastq_init(&lines, BX_ALPHABET_DNA);
    bx_status status;
    while ((status = bx_fastq_next(&reads)) == BX_OK)
        if ((status = bx_seq_write(&reads.record, 0, stdout)) != BX_OK)
            break;
    if (status == BX_EOF)
        status = fflush(stdout) ? BX_IO : BX_OK;
    if (status == BX_MALFORMED)
        fprintf(stderr, "record %" PRIu64 ", line %" PRIu64 ": %s\n", reads.number, reads.line,
                bx_seq_error_string(reads.error));
    else if (status != BX_OK)
        fprintf(stderr, "%s\n", bx_status_string(status));
    bx_fastq_free(&reads);
    bx_lines_free(&lines);
    return status != BX_OK;
}
```

- **Records are borrowed** until the next read or free. Copy what you keep.
- **Only `BX_EOF` means that the whole file was valid.** Records before an error were complete.
  After `BX_MALFORMED`, `error` is the cause, and `byte` is the rejected byte if the cause is
  `BX_SEQ_LETTER` or `BX_SEQ_QUALITY`. [The command line guide](cli.md#check-and-summarize-fastq)
  lists the rules.
- **You choose the alphabet.** `BX_ALPHABET_ANY` also accepts gaps, `.` and `*`.
- **Untrusted input.** Set a line limit, as above. `BX_LIMIT` then means that the line after
  `line` is too long.
- **Gzip.** Make the reader with [`bx_gzip_reader`](#read-gzip-and-bgzf). Nothing else changes.
- **`bx_seq_write`** writes FASTQ if the record has quality, otherwise FASTA with lines of
  `width` letters. It refuses a record that would read back differently. It does not copy the
  original text after `+` or the original line endings.

Code that handles every `bx_status` needs a case for `BX_MALFORMED`.

## Summarize sequences

Zero-initialize a `bx_seq_stats`. Given an initialized `bx_fastq reads`:

```c
bx_seq_stats stats = {0};
bx_seq_summary s;
bx_status status;
while ((status = bx_fastq_next(&reads)) == BX_OK)
    if ((status = bx_seq_stats_add(&stats, &reads.record)) != BX_OK)
        break;
if (status == BX_EOF && bx_seq_stats_summary(&stats, &s) == BX_OK)
    printf("%" PRIu64 " reads, N50 %" PRIu64 "\n", s.records, s.n50);
bx_seq_stats_free(&stats);
```

- **Merging is exact.** All counts are integers, so `bx_seq_stats_merge` gives the same summary
  for any split and order. Merge disjoint parts only.
- **Long sequences** can be counted in pieces: call `bx_seq_stats_piece` for each, then
  `bx_seq_stats_end`. Until then the record is open: it is not in the counts, and adding
  whole records, merging and summarizing return `BX_INVALID`.
- **Quality values** cover only letters that have a score. `scored` counts them.
- **Undefined values are zero.** `biox.h` says how to recognize them.
- The library returns the mean error. For the mean quality, take −10 log10 of it and print few
  decimals: the last digits of `log10` differ between systems.
- The summary needs [round-to-nearest](#floating-point-environment), even for no records.
  Counting and merging do not.

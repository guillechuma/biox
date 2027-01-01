# Architecture

The C17 library is the product. The CLI depends on the public header; the
library never depends on CLI option parsing, formatting, or process state.
One internal header-only rule, `selector.h`, is shared by predicates and CLI
arguments: classify the whole token as a position or name, then convert.

| Layer | Sources | Responsibility |
| --- | --- | --- |
| Storage | `base.c`, `map.c` | Buffers, vectors, arenas and owned keys |
| Decoding | `gzip.c`, `gzip_source.c` | Decode gzip and BGZF from memory; feed the decoder from a descriptor |
| Views | `slice.c` | Byte comparisons, field selection, splitting, decimal parsing |
| Streams | `io.c`, `lines.c` | Read chunks, assemble raw lines, expose content |
| Typed filtering | `value.c`, `filter.c` | Tagged scalars, numeric and byte ordering, predicates and row filtering |
| Inference | `schema.c` | Single-field classification and whole-table inference |
| Numbers | `numeric.c`, `moments.c`, `groups.c` | Signed and decimal parsing, numeric streams, mergeable and grouped summaries |
| Tables | `table.c` | Row iteration, structural checks, name lookup and projection |
| Sorting | `sort.c`, `sort_order.c`, `sort_rows.c`, `sort_runs.c`, `sort_temp.c` | Sort tables in a fixed amount of memory, with temporary files |
| Sequences | `seq.c`, `fastq.c`, `seq_stats.c` | Alphabets, titles and writing; FASTQ records; mergeable sequence statistics |
| Operations | `text.c`, `freq.c` | Inspect, head, aggregate and rank frequencies |
| Presentation | `cli.c`, `cli_common.c`, `cli_report.c`, `cli_table.c`, `cli_sort.c`, `cli_seq.c` | Flags, files, diagnostics, JSON and human output |

## Frequency counting as an example

1. The caller supplies the stream, scratch space, reader and line iterator.
   It can cap the raw line length. The CLI uses `SIZE_MAX` (no policy cap).
2. The operation strips the terminator and optionally selects a field.
   `bx_field` scans only through that field and allocates nothing. Line
   assembly still reads the entire physical row.
3. `bx_map_add` copies a key on first insertion. The next read may overwrite
   all input storage without changing any counts.
4. Only after EOF does the operation borrow keys from the finished map and
   sort descriptors. Map iteration order must not affect output. Treat the
   result as immutable until `bx_freq_free`.
5. On success a new result replaces the previous one. On failure temporary
   storage is released, the old result survives, and input is not rewound.
   The CLI never prints partial counts for malformed input.

For D distinct keys occupying K bytes and maximum raw line length L, storage
scales with D + K + L, plus reader scratch and sorting workspace. Input is
read once, not stored in full. High cardinality can still exhaust memory.
Sorting uses C's qsort; comparisons of tied counts can scan common prefixes.
The map's expected probe cost assumes well-distributed hashes.

## Compressed input

Two layers, so that memory can be decoded without a descriptor and platform
I/O stays in one file ([ADR 014](decisions/014-compressed-input.md)).

1. `bx_gzip_decode` in `gzip.c` takes compressed bytes in pieces of any size
   and returns plain bytes. It parses headers and trailers one byte at a time
   and gives zlib only the raw deflate data. The caller says when input ends;
   only then can an unfinished member be reported as truncated. `zlib.h` is
   not visible in `biox.h`.
2. `gzip_source.c` reads a descriptor with `read(2)` and calls the decoder.
   `bx_gzip_reader` connects it to a `bx_reader` through a function pointer.
   `bx_reader_next` therefore does not refer to the decoder, and programs
   that do not use gzip link without zlib.

**Live input.** zlib can hold output that did not fit in the caller's buffer.
So the decoder asks zlib again even when it has no input, and the source
reads only when that yields nothing. `read(2)` returns what a pipe holds;
`fread` would wait for a full buffer.

**Errors.** Bytes decoded before a damaged point are returned first, then the
error. That makes results independent of buffer sizes, which `fuzz_gzip.c`
checks. Statuses repeat because the decoder and source store them.

**CLI.** `bx --gzip` gives the source the descriptor of the stream it has just
opened, or of stdin, before anything reads from that stream. Both compressed
statuses are reported in one place, ahead of row diagnostics. A zlib version
mismatch must also come before them: it is `BX_INVALID`, which the diagnostic
for `filter` would take for a bad number.

**Memory.** The decoder allocates its own state and whatever zlib needs, and
reuses both for every member. Classic zlib allocates its state and a 32 KiB
window: three allocations and 40,104 bytes in all on the 64-bit systems tested.
zlib-ng 2.3.3 combines its two: two allocations and 42,288 bytes.

## Table data flow

`bx_table` borrows a line iterator and reuses a vector of borrowed fields.
The first row fixes width. An optional header index owns copies of names,
so an index lookup remains valid after the input buffer changes. Projection
uses zero-based indices resolved once; validation uses the same iteration
without writing. Memory depends on the longest row, maximum field count,
header key storage and projection length, not on the number of records.

Named ungrouped stats/freq consume just the header through this iterator, release its
index, then continue with the same line iterator (including its read-ahead)
using single-field extraction. Diagnostics count the consumed header.
Position-only aggregates need not split wide rows or build a name index.

## Typed filtering

Parse one literal up front and resolve its column once. The literal determines
how to parse the selected field, so filters work on non-seekable input without
sampling or buffering a table. The table iterator validates each row's width.
Only passing rows and the header are written, using borrowed raw lines.

`bx_compare` orders numeric types together. For integer versus binary64,
check the float's range before any integer cast, compare against its truncated
integer part, then handle the fractional part on ties. Mixed signed and
unsigned comparisons handle negative signs before converting to unsigned.
Missing handling belongs to predicates, not the scalar ordering function.

## Schema inference

Each column starts with all candidate types. Each present field intersects
that set with its compatible types. Intersection is associative, commutative
and idempotent, so row order cannot affect the result. No observations means
unknown; an empty set means text. Prefer signed integers to unsigned, then
floating point. A small positive integer leaves all three numeric options
open. A negative integer rules out unsigned; an integer above 2^53 in
magnitude rules out floating point. No integer is first rounded to double
to decide its type.

Once a column is text, the reader still counts missing values and validates
row widths. Memory beyond the table iterator scales with column count and
header bytes, plus temporary decimal parsing storage. The C numeric locale
is created lazily and reused across the scan. A failed scan leaves any
previous result intact.

## Numeric streams and merging

`freq` and ungrouped `stats` share one internal row selector. Decimal conversion uses
a C numeric locale per stream without changing the application's locale.
`decimal.h` declares the internal locale-aware parser in `numeric.c`.
Numeric, schema, filter and grouped scans manage their own locales. Short tokens
use a stack buffer; longer ones allocate a temporary NUL-terminated copy.

`bx_moments` needs constant space independent of the number of observations.
The stream reader also buffers the longest row. Each addition merges a
singleton. Chan's pairwise variance update combines the two within-group
sums of squared deviations with a between-group term. Means are tracked
relative to each group's first observation. Scaling avoids forming a raw
squared deviation when only the normalized variance fits. A separate
Neumaier compensated sum is used for reported sum and mean.

Accumulate disjoint partitions independently, then merge in a fixed order
for repeatability, not accuracy. Floating-point addition is not associative,
and one compensation term cannot recover every cancellation. When the sum
of magnitudes is close to the magnitude of the sum, different merge trees
typically agree to the last few bits. When it is vastly larger, any tree,
including a single pass, can lose every digit: `1e100, 1e50, 1, -1e50, -1e100`
sums exactly to 1. The serial `bx stats` command scans once without merging
partitions and always reports 0 for that order. C callers that split it and
merge with `bx_moments_merge` get 0 or 1 depending on the split. Judge
results near zero by absolute error. `tests/accuracy.py` measures both cases
against exact sums of the binary64 inputs. This is not arbitrary precision. An
overflowing intermediate sum or mean difference rejects the update even
if later cancellation could have helped. Undefined statistics use zero
placeholders in C, interpreted using count and sample mode. A nonzero
variance that rounds to zero or exceeds binary64 range returns BX_RANGE.
Do not enable fast-math or floating-point reassociation.

## Grouped aggregation

`bx_groups_read` in `groups.c` resolves two column references once and
iterates a validated table. An owned-key map assigns each new key the next
array index. This gives first-seen ordering without sorting and avoids
storing pointers into a growable array. The map and array may both move
during the scan. Only after EOF do we attach key views to the entries.

Each group has independent mergeable moments. The same field parser and
missing-value rules serve both numeric paths. Persistent memory scales with
distinct key count and bytes, not total rows. The CLI checks that all
summaries are representable before printing, then recomputes them during
output rather than retaining a second array. The library replaces an
existing result only after the entire scan succeeds.

## Sorting

`bx_sort` follows [ADR 015](decisions/015-external-sort.md). All state is in one
block of the size the caller chose. From its start it holds:

| Part | Bytes |
| --- | --- |
| Column of each key | 8 per key |
| List of runs | 1,024 × 32 |
| Write buffer | 64 KiB, or 1/64 of the limit if less |
| Rows while reading, or the state of a merge | the rest |

**Reading.** `sort_rows.c` copies each row behind the previous one, after its
length and parsed keys. Before it accepts a row it checks that all rows can
still be indexed and sorted in the space behind them. The index holds the row's
address and eight bytes that decide most comparisons. If everything fits, no
file is created.

**Spilling.** Otherwise the rows are sorted and written as a run: raw rows, each
after its length. Keys are parsed again when a run is read, in place, so this
allocates nothing and lack of memory cannot follow output. The header goes to
the start of the first file at the first spill. So it takes no memory from the
rows, and their greatest length does not depend on it.

**Merging.** A run has a level: 0 when new, one more than its inputs after a
merge. Even levels are in one file, odd ones in the other. Only the last level
in the list is merged, all of it, into the next. Its runs are at the end of
their file, so that space is used again. This happens when the list is full,
until half of it is free, and after the input ends, until one merge can take all
runs. Rows are thus rewritten about once per level, not once per full list, and
neither file outgrows the input and its row lengths.

**Longest row.** Two rows must fit at once: the header and a row while reading,
or one row from each of two runs while merging. `longest_row` in `sort.c` derives
the limit in `biox.h`, rounded down to a simple formula.

**Numbers.** A key is the nearest binary64 value, stored so that its bits order
like the number, and then what rounding lost. This orders like `bx_compare`.
`bx_number_field` in `numeric.c` parses for both filters and sorts.

**CLI.** `cli_sort.c` holds what only `bx sort` needs. It alone reads `TMPDIR`.

- If stdout is closed, `bx sort` stops before opening anything. A temporary file
  would otherwise get descriptor 1, and the output would overwrite it. C callers
  must also pass an open stream. Other commands need stdout only for output.

**Tests.** `sort.c` uses the library as built. `sort_small.c` and `fuzz_sort.c`
compile it with a smaller minimum, run list and buffers, because filling a list
of 1,024 runs at 1 MiB takes about 0.45 GB of 48-byte rows (calculated). A 17 KB
input also fills it if one key is repeated 20,000 times, but that took 10 s.
Nothing else differs. `cli_sort.py` compares `bx` with the same model as
`sort_model.py`. Repeating a key thousands of times gives it several merge passes
at 1 MiB.

## Sequences

These follow [ADR 018](decisions/018-sequences.md).

**Letters.** `seq.c` holds one table with a byte of flags for each of the 256 bytes: the
alphabets that accept it, whether it is G or C, and whether it is other than A, C, G, T or U.
Checking a sequence combines the flags of all its bytes and looks for the bad one only if there
is one. `seq.h` shares the table with the reader and the statistics.

**FASTQ.** `bx_fastq` reads four lines through `bx_lines`. A line expires when the next one is
read, so the title and sequence are copied into one reused buffer. The quality stays in the
line buffer. Nothing else is stored, so memory follows the longest record.

**Errors.** A line number is counted when its line was read, a record number when its first
line was. Each check returns at once, so the order of the code is the order in the contract.

**Statistics.** `bx_seq_stats` holds integers only: totals, 94 score counts and a `bx_map` from
length to number of records. The summary sorts the lengths for N50, and adds the error weights
from the highest score to the lowest. So neither the order of records nor map order can change a
bit of the result. Letters that arrive in pieces are counted apart and join the totals when
their record ends. Before a merge changes anything, it makes room for all new lengths.

**CLI.** `cli_seq.c` runs `bx fastq stats` from its arguments to its report. It prints the mean
quality, because `log10` is not the same everywhere. Input, diagnostics and the end of output come
from `cli_common.c`, as for all commands.

**Tests.** `fastq_model.py` is a separate model that splits whole files. `fastq.c` compares the
library with it, and `cli_fastq.py` compares `bx`. `fuzz_fastq.c` has a third reader, in C.

## Closed standard streams

A file opened while stdout is closed gets descriptor 1, and output would go into
it. On macOS that can overwrite the input: opening `/dev/fd/3` duplicates
descriptor 3, which may be writable. So `cli_open_input` in `cli_common.c`, the only place
where `bx` opens its input, moves the file above descriptor 2. Only a sort opens
files after that, and it requires an open stdout. So if stdout is open, `bx` also
opens `/dev/null` on a closed stdin or stderr, in the direction that makes its use
fail as before. If `/dev/null` is missing, only that second step is lost. The
library opens no input and does not check this for C callers: `biox.h` tells them
to open outputs first.

## Output to the input file

After opening the input, every command calls `cli_is_stdout` in `cli_common.c` to compare it with
stdout ([ADR 016](decisions/016-same-input-output.md)). That calls `fstat` on both
descriptors, not `stat` on a path, so links, `-` and redirections need no special
cases. If stdout is closed, `fstat` fails and the rules above apply.

## Closing stdout

Every successful `bx` run, `--help` included, ends in `cli_finish` in `cli_common.c`. It
flushes stdout, then closes it, because some file systems report a failed write
only then. A duplicate would not do: macOS closes the file only with its last
reference. For the same reason, if another process or stderr (`2>&1`) still has
the file open, `bx` may not see such an error. Nothing may use stdout afterwards:
the next file opened would get its descriptor. If stdout was closed from the
start, a command that wrote nothing still succeeds. After an earlier error, `bx`
reports only that error and does not close stdout itself.

## Adding operations

First specify units, ownership, failure semantics and ordering in the header
and glossary. Implement the operation without printing. Test the public API,
then expose it through the CLI and update command discovery. Prefer concrete
containers until separate use cases show a need for more abstraction.

# biox

C17 building blocks for bioinformatics data tools. `bx` is a small CLI built on the public API in [`include/biox.h`](include/biox.h). This first version handles raw byte streams and plain tables, not biological formats. Both read gzip and BGZF, but only on request: [pass `--gzip`](#read-compressed-input) to `bx`, or use a [gzip reader](#read-gzip-and-bgzf) in C.

**Status: early version (0.x).** The C interface, command options and JSON output may still change between versions.

## Build and try

On macOS or Linux, use Make, a C17 compiler and zlib 1.2.11 or later with its header (in the macOS SDK; `zlib1g-dev` on Debian and Ubuntu). `bx` links zlib; C programs need it only to read gzip. The build uses system libc and libm; numeric parsing requires `newlocale` and `strtod_l` (macOS or glibc Linux). The checkout directory can have any name.

```sh
make
./bx --help
./bx inspect README.md
printf 'a\nb' | ./bx inspect --json
# {"schema_version":1,"bytes":3,"lines":2,"newlines":1}
./bx head -n 3 README.md
./bx commands --json
```

All file operations accept one file, `-`, or omitted input for stdin. Use `--` before a filename beginning with a dash. `inspect` counts LF bytes as newlines and includes a nonempty final fragment in the line count. Empty input has zero lines. `head` copies up to N lines (default 10) without changing CRLF, embedded NULs, or missing final newlines. Neither `head` nor `inspect` buffers whole lines or files.

Results go to stdout; diagnostics go to stderr. The reports `inspect`, `validate`, `schema`, `stats` and `freq` accept `--json` anywhere before `--`. They then emit versioned JSON objects and JSON diagnostics, even for a usage error earlier on the command line. After `--`, `--json` is a filename. Exit codes: 0 success, 1 library failure, 2 usage error, 3 invalid input, 4 I/O failure. Check the exit code before consuming output: a failed stream may have produced partial data. In a pipeline, [check every stage](#check-pipelines).

Usage errors are reported before opening the input, and a failure to open it
before any error in its data. A malformed `select` list therefore exits 2 even
if the file is missing. An unknown column name or out-of-range position can
only be found in the data and exits 3. Library failures (1) and later read
failures (4) have no fixed place in this order; see
[ADR 013](docs/decisions/013-cli-usage-precedence.md).

**Write to another file than the input.** `bx head -n 99999999 a >> a` would
read its own output and fill the disk. Every command therefore stops with exit 4,
before reading or writing, if stdout is its input file:

```text
bx: input and output are the same file (a); write to another file
```

**`bx sort --text 1 a > a` loses the data, and `bx` cannot prevent it:** the shell
empties `a` before it starts `bx`. You get the same error, but the file is already
empty.
To replace a file, write a new one and rename it: `bx sort --text 1 a > b && mv b a`.
To append, use `bx head a > b && cat b >> a`. `bx` sees only its own input and
output: it cannot detect `cat a | bx head >> a`. See
[ADR 016](docs/decisions/016-same-input-output.md).

## Read compressed input

**Pass `--gzip` for gzip or BGZF input.** Every file command accepts it, for
a file or stdin:

```sh
./bx stats --gzip samples.tsv.gz --header -c expression
./bx head --gzip -n 3 < samples.tsv.gz
```

`bx` never detects compression. Without the flag it reads the compressed
bytes as they are, often with no error: `bx inspect x.gz` then counts the
bytes and LF bytes of the compressed file.

With the flag, damaged or incomplete input exits 3. There is no line number:

```text
bx: x.gz: truncated compressed input
bx: x.gz: corrupt compressed input
```

- Input that is empty, stops early or is BGZF without its final marker is
  truncated. So are extra bytes after the end that begin another gzip header
  and then stop. Any other damage, any other extra bytes and input that is not
  gzip are corrupt. Plain gzip cut exactly between members is a valid file, so
  that cut goes unnoticed.
- Reports print nothing on failure, and `sort` prints nothing if its input is
  damaged. `head`, `select` and `filter` may already have written rows, because
  a checksum follows the data that it covers. For the same reason, a bad row can
  be reported before a later checksum error.
- `head` does not check input past the point where it stops.
- `head --gzip` reads ahead, so a program that shares its stdin does not
  continue right after the lines shown. Without `--gzip` it does if stdin is a
  regular file, but not if it is a pipe.
- Only `sort` limits the length of a line, and a 64 KiB file can hold one 64 MiB
  line. Every command but `inspect` and `head` must hold a whole line in memory.
  Limit the memory of the process for untrusted input, or cap lines
  [in C](#read-gzip-and-bgzf).

## Validate tables and select columns

```sh
./bx validate samples.tsv --header --json
./bx stats samples.tsv --column expression --header
./bx freq samples.tsv --column condition --header
./bx select samples.tsv --columns sample,condition,expression
./bx select -d '|' -c 3,1 measurements.txt
```

All table commands use one physical line per row, a tab by default and
`-d` / `--delimiter` for another single-byte separator. Quotes are ordinary
data. There is no CSV quoting or whitespace normalization. Only `schema` infers column types.

- **validate** checks structural consistency. The first line sets the field
  count. With `--header`, it must exist and contain nonempty, unique names.
  An empty file without a header has zero rows and columns. A blank line is
  one empty field. JSON reports data rows (excluding the header), columns and
  header mode. Width errors give the physical line, expected and actual
  field counts on stderr and exit 3.
- **select** checks the same structure while streaming a projection. Use
  `-c` / `--columns` with comma-separated positions, names or both. Names
  imply a header. Output includes the projected header and follows the
  requested order, even for repeated columns. Field bytes and the separator
  are preserved. Line endings are retained with two exceptions: if projected
  content ends in CR (even a separator), LF becomes CRLF so the CR survives
  reparsing. A sole empty field at EOF gets LF to preserve its row.
  Output is bytes, not JSON. Earlier rows may already be written when a later
  row fails; validate first if necessary.
- **freq** and **ungrouped stats** require explicit `--header` for a named column.
  They check that the requested field exists but do not validate unrelated
  columns. With positional selection, `--header` just skips the first row.

Names are exact and case-sensitive. A selector made up entirely of ASCII
digits is always a 1-based position; zero and out-of-range values are
errors. Anything else is a name, however long its leading digits: `01` is
position 1, but `1x` and `18446744073709551616x` are names. Use positions
for numeric names, names starting with a dash or names containing a comma
in a selection list. Spaces in a list are literal.

For example, the first key ends in CR. Both commands report two distinct
keys, `a` and `a\r`, once each. The intermediate bytes are `a\r\r\na\n`.

```sh
printf 'a\r\tx\na\tx\n' | ./bx freq -c 1 --json
printf 'a\r\tx\na\tx\n' | ./bx select -c 1 | ./bx freq --json
```

### Library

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

## Filter rows

```sh
./bx filter samples.tsv --header --where 'age >= 30'
./bx filter samples.tsv --header --where 'condition == "control"'
./bx filter samples.tsv --header --where 'active == true'
./bx filter samples.tsv --header --where 'expression == null' --missing .
./bx filter -d '|' --where '3 < 1.5e-2' measurements.txt
```

A predicate is one column, one operator (`==`, `!=`, `<`, `<=`, `>`, `>=`)
and one literal. Use a 1-based position or an exact name with `--header`.
Spaces and tabs around the operator are ignored, never those in the data.
Use positions for names that contain operator characters or have outer
whitespace. Quote the whole expression for the shell.

The literal selects the comparison type; filtering needs no schema pass.

- **Numbers:** integer fields stay signed or unsigned 64-bit integers.
  Decimal points or exponents use binary64. Mixed comparisons do not first
  round integers to doubles. A numeric comparison treats `001` as 1.
- **Text:** enclose the literal in single or double quotes. The comparison
  uses exact unsigned byte order. For an identifier use `'id == "001"'`.
  There are no backslash escapes; use the other quote style for a literal
  quote. Quotes in the data itself are ordinary bytes.
- **Booleans:** unquoted true and false, ignoring ASCII case. False sorts
  before true. Numeric 0 and 1 are not booleans.
- **Missing:** empty fields and the exact marker (default `NA`, configurable
  with `--missing`) fail every ordinary comparison, including `!=`. Use
  `== null` or `!= null` to test absence or presence. To match literal NA,
  use `--missing '' --where '1 == "NA"'`.

The command streams original matching rows and the optional header to
stdout, preserving order and line endings. Invalid numbers, booleans and
ragged rows fail with exit 3; earlier output may already have been written.
There is no general expression evaluator. Chain filters for successive tests:

```sh
./bx filter samples.tsv --header --where 'age >= 30' |
    ./bx filter --header --where 'condition == "control"' |
    ./bx stats --header -c expression
```

The shell normally reports only the last status. [Check every stage](#check-pipelines)
before using the result.

In C, parse a borrowed expression with `bx_predicate_parse` and pass it to
`bx_filter` with a fresh `bx_table`, a missing-marker slice and output stream.
For individual typed scalars use `bx_value_parse`, `bx_compare` and
`bx_predicate_test`. Keep the expression alive while using its predicate.

## Sort rows

```sh
printf 'chrom\tstart\nchr2\t5\nchr1\t30\nchr1\tNA\nchr1\t4\n' |
    ./bx sort --header --text chrom --number start
```

```text
chrom	start
chr1	4
chr1	30
chr1	NA
chr2	5
```

Give at least one key. Later keys break ties, in the order of the options:

| Key | Order |
| --- | --- |
| `--text COLUMN` | Unsigned bytes, ascending. So `chr10` comes before `chr2`. |
| `--number COLUMN` | Numbers as in [`filter`](#filter-rows), ascending: integers are exact, and `1`, `01` and `1.0` are equal. |
| `--text-desc COLUMN`, `--number-desc COLUMN` | The same, descending |

A column is a 1-based position, or a name with `--header`. `-d`, `--missing` and
`--gzip` work as in `filter`.

- **Ties.** Rows that are equal on every key keep their input order.
- **Missing values** are empty fields and the exact marker `NA`. They come last in
  both directions, **for text too**: a text value `NA` sorts after `z`. Use
  `--missing ''` if `NA` is an ordinary value, such as a country code.
- **Bytes** of the rows do not change. One line ending is added if the last input
  row has none and another row now follows it.
- **Errors.** All input is read and checked before the first row is written. A bad
  number, an uneven row or an unknown column therefore gives exit 3 and no
  output. Later failures give exit 4: writing the output or using temporary
  storage can fail after partial output, and closing the input after all of it.

**When to use it instead of `sort`.** `sort` accepts `abc` as a number and a column
that does not exist, with exit 0. It has no option to keep a header first, and
it puts missing values first. Use `sort` for `chr2` before `chr10` (`sort -V`), to
remove duplicates, or for lines that are not a table.

### Memory and temporary files

```sh
./bx sort --header --number-desc score --memory 2G --temp-dir /scratch big.tsv
```

- **`--memory SIZE`** is a limit, not a reservation of real memory: a small input
  uses little of it. The default is `256M` and the least is `1M`. Write bytes, or
  use `K`, `M` or `G` for powers of 1024. If the system refuses to set the limit
  aside, you get `out of memory` even for a small input: use a smaller one.
- **Not in the limit** is the current row, held up to three times, and 16–32
  bytes per column. That is little, except for rows with millions of columns: they
  can take tens of MiB or more on top.
- **Long rows.** A row can take just under half of the limit. A longer one exits 1
  and names its line. Use a larger `--memory`.
- **`--temp-dir DIR`** receives the rows if they do not all fit. The default is
  `TMPDIR` if it is set and not empty, otherwise `/tmp`. Allow about the size of the
  uncompressed input, or twice that under a small limit. If the directory cannot
  be used, `bx` exits 4 and says why. If the rows fit, it is never touched.
- **Private data.** Temporary files hold your rows **unencrypted**. Only your user
  can open them and they have no name, so nothing remains after a failure or a
  kill, except possibly one empty file. For sensitive data, choose a directory
  on suitable storage.

If `--memory` or `--temp-dir` is repeated, the last one counts.

In C, use [`bx_sort`](#sort-a-table).

## Check pipelines

When an upstream stage fails, the next one just sees the end of its input.
It can succeed with a plausible report on partial data. In Bash, `PIPESTATUS`
holds the status of every stage. Read it in the very next command:

```bash
printf 'age\texpression\n31\t4\nbad\t10\n' > ages.tsv
./bx filter ages.tsv --header --where 'age >= 30' |
    ./bx stats --header -c expression --json
echo "${PIPESTATUS[@]}"
```

```text
bx: ages.tsv: line 3, column 1: invalid number
{"schema_version":1,"sample":false,"count":1,"missing":0,"min":4,"max":4,"sum":4,"mean":4,"variance":0,"stddev":0}
3 0
```

To replace a report only when every stage succeeds, use this Bash recipe:

```bash
(
    set -o pipefail
    out=report.json
    tmp=$(mktemp "$out.XXXXXX") || exit
    trap 'rm -f "$tmp"' EXIT
    ./bx filter ages.tsv --header --where 'age >= 30' |
        ./bx stats --header -c expression --json > "$tmp" &&
        chmod '=rw' "$tmp" &&
        mv -f "$tmp" "$out"
)
```

With the bad row above it exits 3 and leaves any existing `report.json`
alone. Correct the row and run it again to publish the report.

- `pipefail` reports a failure in any stage. Alone, it does not stop partial
  output from being published: `> report.json` truncates the old report
  before any stage has succeeded.
- The temporary file is in the destination's directory, so `mv` is a rename
  within one filesystem. `chmod '=rw'` replaces the private mode set by `mktemp`
  with your umask default. Publishing does not keep the old report's
  permissions: restrict the mode here if the report must stay private.
- The trap removes the temporary on failure or Ctrl-C. Other signals can
  leave a stray `report.json.*` file, but never a partial `report.json`.

Not every `sh` has `pipefail`; dash in Debian 12 rejects it. `PIPESTATUS` is
not portable either. Without them, run the recipe with Bash, or write each
stage to a temporary file and check its status before starting the next.

### Signals and early consumers

Exit codes 0–4 apply only when `bx` exits by itself. If the consumer closes
the pipe, writing to it normally kills `bx` with SIGPIPE and no diagnostic.
Shells show 141 (128 + 13); Python's `subprocess` returns -13. If `bx`
inherits SIGPIPE as ignored, it reports a write error and exits 4 instead.

Some consumers stop early on purpose, such as `| ./bx head -n 1`. An upstream
stage that is still writing then dies of SIGPIPE, and `pipefail` reports a
failure even though the output is right. Whether this happens depends on input
size and timing. Check `PIPESTATUS` instead, and accept 141 only from stages
upstream of a deliberate early consumer. Input they never read is unchecked.

## Infer column types

```sh
./bx schema samples.tsv --header
./bx schema measurements.txt --header -d '|' --missing . --json
printf 'id\tactive\tvalue\n001\tTRUE\tNA\n002\tfalse\t.5\n' | ./bx schema --header
```

```text
column  type  missing
id      text  0
active  bool  0
value   f64   1
```

`schema` runs the same structural checks as `validate` and scans **all**
data rows. It reports a suggestion, never a conversion. Empty fields and
the exact marker `NA` count as missing; `--missing TOKEN` replaces that
marker. Use `--missing ''` to skip only empty fields.

| Type | Inference rule for nonmissing fields |
| --- | --- |
| `unknown` | No observations, including a header-only table. |
| `bool` | ASCII true/false, ignoring case. 0 and 1 are integers. |
| `i64` | Decimal integers in signed 64-bit range, preferred when possible. |
| `u64` | Unsigned digit strings up to 2^64−1, at least one above the signed maximum. |
| `f64` | Finite decimals with a point or exponent, optionally mixed with integers of magnitude ≤ 2^53. Decimal conversion uses binary64 rounding. |
| `text` | Anything else, including padded integer IDs, whitespace, incompatible types and out-of-range numbers. |

With `--json`, `rows` excludes the header and `columns` is an ordered array of
objects with one-based `index`, `name`, `type` and `missing`. Without a header
the name is null; non-UTF-8 headers use `name_hex` instead. For library use,
call `bx_type_infer` on a single slice (no special marker), or pass a fresh
`bx_table` and a marker to `bx_schema_read`. Zero-initialize the `bx_schema`
result. It owns its names independently of the table; call `bx_schema_free`
when finished.

## Count frequencies

```sh
./bx freq names.txt
./bx freq samples.tsv --column 3 --header
./bx freq samples.txt -c 2 -d '|' --json
printf 'id,kind\n1,B\n2,A\n3,B\n' | ./bx freq --header -c 2 --delimiter ','
```

```text
value   count   percent
B       2       66.67%
A       1       33.33%
```

With no column, count complete line contents. With `-c` / `--column`, choose
one **1-based** field or a name with `--header`. `-d` / `--delimiter` accepts a single byte other than LF,
or the spelling `\t` for tab (default). Quote shell metacharacters. A delimiter
has no effect without a column. There is **no CSV quoting or escape syntax**.
`--header` skips the first physical line. Empty fields count; a missing field
fails with the physical line and column and emits no counts.

Only LF or CRLF terminators are removed. Case and whitespace matter:
`A`, ` A` and `A ` may be different identifiers. Ranking is by decreasing
count then ascending byte order. The text table uses tabs, escapes backslashes
and control bytes, and rounds percentages to two decimals. JSON reports exact
counts and totals. A non-UTF-8 key uses `value_hex` instead of `value` so
distinct byte strings never collapse into the same replacement character.

```json
{"schema_version":1,"total":3,"distinct":2,"frequencies":[{"value":"B","count":2},{"value":"A","count":1}]}
```

The library equivalent is `bx_freq_read` with a `bx_lines` iterator and
`bx_freq_options`. Set `.column = SIZE_MAX` for whole lines, or a zero-based
index and explicit delimiter for fields. Zero-initialize the `bx_freq` result;
release it with `bx_freq_free`. See [architecture](docs/architecture.md) for
lifetimes and limits, and [conventions](docs/conventions.md) for C idioms.

## Summarize numeric values

```sh
./bx stats measurements.tsv --header -c 4
./bx stats measurements.txt -c 2 -d ';' --missing . --sample --json
printf '1\nNA\n2\n\n3\n' | ./bx stats --sample --json
```

The last command returns:

```json
{"schema_version":1,"sample":true,"count":3,"missing":2,"min":1,"max":3,"sum":6,"mean":2,"variance":1,"stddev":1}
```

Use the same field selection and header rules as `freq`. Without a column,
each whole line is one numeric token. Empty values and the exact marker
`NA` count as missing and are excluded from calculations. `--missing TOKEN`
replaces `NA`; passing an empty argument disables the extra marker. A column
that does not exist is an error, not a missing value.

Accept signed decimal values, including `.5`, `1.` and `-2e+3`. Whitespace,
hex, NaN and infinity are errors. Conversion rounds to binary64; integers
above 2^53 are not all exactly representable. Values that overflow or round
from nonzero to zero are rejected. No partial summary is emitted on error.

Sums use compensated binary64 arithmetic, not exact arithmetic. Large values
that nearly cancel can leave a sum and mean with no correct digits, without
an error: `1e100, 1e50, 1, -1e50, -1e100` reports 0, not 1. In C, merging
partitions can change such results. A fixed merge order makes them
repeatable, not accurate.

Population variance divides by the valid count n. `--sample` uses n-1.
With no valid values, sum is zero and min, max and mean are undefined.
Population spread needs one value; sample spread needs two. Undefined
statistics print as `NA` or JSON `null`.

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
see [ADR 012](docs/decisions/012-floating-point-environment.md).

For library use, `bx_numeric_read` accepts a `bx_selection`, a missing-marker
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

### Grouped statistics

```sh
./bx stats samples.tsv --header -c expression --group-by condition
./bx stats samples.tsv --header -c 3 --group-by condition --sample --json
./bx stats -d '|' --group-by 1 -c 2 --missing . measurements.txt
```

Choose one group key and one measurement column. Both accept 1-based positions
or exact names with `--header`. Grouped stats validates the entire row width
and indexed header. Groups are listed in order of first appearance. Keys are
exact bytes: `01` and `1` differ, and empty keys and `NA` are ordinary groups.
Only the measurement uses missing-value rules. A group with no valid
measurements still appears, with count and sum zero and undefined spread,
mean and extrema. `--sample` applies independently to each group.

Text output is tab-separated. JSON includes `schema_version`, `sample`, the
number of data `rows` including missing measurements, and an ordered `groups`
array. Each entry has a `group` label (`group_hex` for invalid UTF-8) and the
same eight statistics as an ungrouped result. The sum of count plus missing
across groups equals rows. No partial report is printed for invalid input.

The C API consumes a fresh `bx_table`. The result owns its keys and can be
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

## Embed

Link with `cc -std=c17 -Iinclude example.c build/libbiox.a -lm -o example`:

```c
#include "biox.h"
#include <inttypes.h>

int main(void)
{
    uint8_t scratch[8192];
    bx_reader reader = bx_reader_init(stdin, scratch, sizeof scratch);
    bx_stats stats;
    bx_status status = bx_inspect(&reader, &stats);
    if (status != BX_OK) {
        fprintf(stderr, "%s\n", bx_status_string(status));
        return 1;
    }
    printf("%" PRIu64 " lines\n", bx_stats_lines(&stats));
    return 0;
}
```

Pass valid pointers unless documented otherwise. Slices borrow bytes. Buffers own heap storage and must be freed. Arenas borrow fixed storage and never grow. Readers borrow both the stream and scratch space; callers close streams. The API is experimental.

### Read gzip and BGZF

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

### Sort a table

`bx_sort` writes the rows of a table in order, within a memory limit that you
choose. [`bx sort`](#sort-rows) is built on it. This program sorts standard input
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

- **Order.** Numbers compare as in [`bx filter`](#filter-rows): integers are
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

## Iterate over lines

See the [glossary](docs/glossary.md) for precise lifetime and text semantics.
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

## Development

Start with the [contributor guide](AGENTS.md), [roadmap and decisions](docs/roadmap.md)
and [coding conventions](docs/conventions.md).

The [principles](docs/principles.md), [goals](docs/goals.md) and
[research protocol](docs/research/README.md) are usable without an agent.
For bare Pi, start in the repository root. Review the project resources
before granting trust; restart or use `/reload` after skill edits. Examples:

```text
/skill:design-principles Should bx_map offer borrowed keys?
/skill:project-goals What would establish a portable build baseline?
/skill:empirical-research How should we compare buffered and mapped input?
```

See [decision evaluations](evals/README.md) for read-only exercises.

```sh
make test       # C unit, allocation failure, sort, gzip, accuracy, consumer and CLI tests (Python 3, Bash)
make sanitize   # the same tests with ASan and UBSan
make bench      # Python 3, warm-cache inspect and line iteration throughput
make bench-freq # verify and time bx, cut/sort/uniq and awk on synthetic tables
make fuzz       # 10,000 libFuzzer runs each for plain input, gzip and sorting, with seeds
make clean
```

`make bench-freq` compares ordered key/count pairs, then times three warm runs per command (median, including startup and formatting). The pipelines sort to match bx ordering but do not print percentages. Peak RSS is measured for bx only, with macOS or GNU `/usr/bin/time`.

Apple Clang may lack libFuzzer. With Homebrew LLVM 22 installed, use `make fuzz CC="$(brew --prefix llvm@22)/bin/clang"`.

## License

biox is released under the [MIT License](LICENSE).

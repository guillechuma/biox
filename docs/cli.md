# The bx command line

How each `bx` command behaves. For a first look, see the [README](../README.md);
for the C interface, see [the library guide](library.md).

- [Input, output and exit codes](#input-output-and-exit-codes)
- [Read compressed input](#read-compressed-input)
- [Validate tables and select columns](#validate-tables-and-select-columns)
- [Filter rows](#filter-rows)
- [Sort rows](#sort-rows)
- [Check pipelines](#check-pipelines)
- [Infer column types](#infer-column-types)
- [Count frequencies](#count-frequencies)
- [Summarize numeric values](#summarize-numeric-values)
- [Check and summarize FASTQ](#check-and-summarize-fastq)

## Input, output and exit codes

```sh
./bx inspect README.md
printf 'a\nb' | ./bx inspect --json
# {"schema_version":1,"bytes":3,"lines":2,"newlines":1}
./bx head -n 3 README.md
./bx commands --json
```

All file operations accept one file, `-`, or omitted input for stdin. Use `--` before a filename beginning with a dash. `inspect` counts LF bytes as newlines and includes a nonempty final fragment in the line count. Empty input has zero lines. `head` copies up to N lines (default 10) without changing CRLF, embedded NULs, or missing final newlines. Neither `head` nor `inspect` buffers whole lines or files.

Results go to stdout; diagnostics go to stderr. The reports `inspect`, `validate`, `schema`, `stats`, `freq` and `fastq stats` accept `--json` anywhere before `--`. They then emit versioned JSON objects and JSON diagnostics, even for a usage error earlier on the command line. After `--`, `--json` is a filename. Exit codes: 0 success, 1 library failure, 2 usage error, 3 invalid input, 4 I/O failure. Check the exit code before consuming output: a failed stream may have produced partial data. In a pipeline, [check every stage](#check-pipelines).

Usage errors are reported before opening the input, and a failure to open it
before any error in its data. A malformed `select` list therefore exits 2 even
if the file is missing. An unknown column name or out-of-range position can
only be found in the data and exits 3. Library failures (1) and later read
failures (4) have no fixed place in this order; see
[ADR 013](decisions/013-cli-usage-precedence.md).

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
[ADR 016](decisions/016-same-input-output.md).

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

With the flag, damaged or incomplete input exits 3. There is no line or record number:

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
  [in C](library.md#read-gzip-and-bgzf).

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

In C, use [`bx_sort`](library.md#sort-a-table).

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
the name is null; non-UTF-8 headers use `name_hex` instead.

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

## Check and summarize FASTQ

```sh
./bx fastq stats reads.fq
./bx fastq stats reads.fq.gz --gzip --json
./bx fastq stats rna.fq --alphabet rna
```

`fastq stats` reads the whole file, checks every record and then prints one report.
Exit 0 means that the whole file is valid. A damaged file gives an error and no report:

```text
bx: reads.fq: record 3, line 12: sequence and quality lengths differ; FASTQ with wrapped lines is not supported
```

With `--json`, the error has the members `code`, `message`, `record` and `line`.

**What is valid.** Each record has exactly four lines:

| Line | Rule |
| --- | --- |
| 1 | `@`, then a name that is not empty. The name ends at the first space or tab. |
| 2 | Letters of the alphabet, in either case. The line can be empty. |
| 3 | `+`, alone or followed by the same name. Text after the name is not compared. |
| 4 | One byte from `!` to `~` for each letter. |

- `--alphabet dna` is the default: A C G T and the ambiguity codes R Y S W K M B D H V N.
  `--alphabet rna` has U instead of T. Gaps, `.` and `*` are errors.
- LF and CRLF are both accepted, also mixed. The last line can lack its ending, except that
  an empty read at the end needs it. Any other carriage return is an error.
- An empty file is valid and has no records.
- Blank lines and sequences wrapped over several lines are errors. Repeated names are not
  checked.

**The report** shows the same values, in this order, as text and JSON:

| Name | Meaning |
| --- | --- |
| `records`, `letters` | Number of reads and of bases |
| `shortest`, `longest`, `mean_length` | Read lengths, empty reads included |
| `n50` | The largest length L such that reads of length L or more hold at least half of all bases |
| `gc` | (G + C) / (A + C + G + T + U). Some tools divide by all letters instead. |
| `other_letters` | Number of ambiguity codes, such as N |
| `lowest_score`, `highest_score` | Scores are the quality byte minus 33. |
| `q20`, `q30` | Share of bases with a score of at least 20, or 30 |
| `mean_error` | Mean probability that a base is wrong, 10^(−score/10) |
| `mean_quality` | The score of that mean error, with two decimals. It is not the mean of the scores: half Q2 and half Q40 give about Q5. |

Shares are fractions from 0 to 1. Values that are undefined, such as the lengths in a file
without reads, print as `NA` or JSON `null`. `bx` does not detect the old Phred+64 encoding:
a lowest score of 31 or more may be a sign of it.

Memory grows with the longest read, not with the number of reads, and has no limit. See
[compressed input](#read-compressed-input) for untrusted files.

# ADR 015 — Sort tables within a memory limit

**Status:** Accepted for 0.x ([S2](../milestones/003-sorting.md),
[study](../research/004-sorting.md)). Implemented in the library (S3) and in
`bx sort` (S4).

**Decision.** Sort delimited tables in-process and serially, with a stable
merge sort in one fixed block of memory. Rows that do not fit go to temporary
files. This is the first class D operation of
[ADR 009](009-performance-priorities.md).

## Order

- One or more keys, each a column with a type (text or number) and a direction.
  Later keys break ties. Rows equal on every key keep their input order.
- **Text** compares unsigned bytes; a prefix comes first.
- **Numbers** follow `bx filter`: 64-bit integers are exact, decimals are
  binary64, and the two compare without rounding integers. `1`, `01` and `1.0`
  are equal, so they keep their input order. Anything else is an error,
  including integers outside 64 bits.
- **Missing** means empty or exactly the missing token, for both types. Missing
  values come last in both directions. `bx` uses `NA` unless told otherwise, so
  a text value `NA` also sorts last; `--missing ''` turns that off.
- **Bytes** of the header and rows do not change, with one exception. If the
  last input row has no line ending and another row now follows it, it gets LF,
  or CRLF if its content ends in CR ([ADR 011](011-projection-round-trips.md)).

## Limits and failures

| Topic | Rule |
| --- | --- |
| Memory limit | Covers all that the sort holds: rows, header copy, keys, index, scratch, buffers and the list of runs. At least 1 MiB. `bx` defaults to 256 MiB. It is a ceiling: small inputs touch little of it. |
| Outside the limit | The table reader, documented separately: up to about 3× the longest row, 16–32 bytes per column (more while growing) and the header names. Also the C locale for numeric keys. Normally under 2 MiB with the program itself, but tens of MiB or more for rows with millions of columns. |
| Longest row | Just under half the limit. Longer lines are `BX_LIMIT` while being read, not after, whether or not the rest would fit. S3 documents the exact formula. |
| Temporary space | None if the rows fit. Otherwise the input plus a length per row, 1–2 bytes for rows under 16 KB, or twice that if several merge passes are needed. |
| Bad input | No output. All input is read and checked before the first byte is written. |
| Failure in the final merge | A failed read of temporary storage, or a failed write of the output, can follow partial output. A failed close of a temporary file is `BX_TEMP` after complete output. |
| Killed | No temporary file remains, except possibly one empty file if the kill lands between creating and unlinking it. |

## Library

Names are provisional; S3 review settles exact signatures within these
contracts.

```c
typedef struct {
    bx_column_ref column;
    int numeric;
    int descending;
} bx_sort_key;

typedef struct {
    size_t memory;
    const char *temp_dir;     /* NULL: never use temporary files */
    bx_slice missing_token;
} bx_sort_options;

bx_status bx_sort(bx_table *table, const bx_sort_key *keys, size_t count,
                  const bx_sort_options *options, FILE *out);
```

- **Use.** Like `bx_filter`: consumes a fresh table, writes to a borrowed
  stream that the caller flushes and closes, and frees all it allocated on any
  return. Row and column diagnostics stay in the table.
- **Checked before reading:** no keys, less than 1 MiB of memory or an empty
  `temp_dir`, which would mean `/` (`BX_INVALID`), a name without a header (`BX_NO_HEADER`), or a numeric key
  without nearest rounding (`BX_FENV`).
- **Line cap.** During the call the sort lowers the cap of the table's
  `bx_lines` to its longest row, and restores the caller's cap on return. A
  smaller cap set by the caller still applies.
- **`BX_LIMIT`** means a row was too long, or the rows did not fit and
  `temp_dir` is NULL. The table's own status is `BX_LIMIT` only in the first
  case, and the line at fault is the one after `table.line`.
- **Temporary storage** failures return a new status, `BX_TEMP`, with `errno`.
  `BX_IO` keeps meaning the input or the output. It is appended to `bx_status`.
- **Environment.** The library never reads `TMPDIR` and changes no signal
  handling. A file size limit can therefore still end the process by signal.

## Command

```sh
bx sort --header --text chrom --number start genes.tsv
```

| Option | Meaning |
| --- | --- |
| `--text COLUMN`, `--number COLUMN` | Ascending key. Repeat in order of priority; at least one is required. |
| `--text-desc COLUMN`, `--number-desc COLUMN` | The same, descending |
| `--memory SIZE` | Bytes, or with suffix `K`, `M` or `G` (powers of 1024). Default `256M`, minimum `1M` |
| `--temp-dir DIR` | Default: `TMPDIR` if set and not empty, otherwise `/tmp` |
| `--header`, `-d`, `--missing`, `--gzip` | As in `bx filter`. Names need `--header`. |

Output is bytes, so there is no `--json`, as with `select` and `filter`.

| Exit | Cause |
| --- | --- |
| 1 | A row over the limit, with its line and a hint to raise `--memory`; failed allocation; rounding mode |
| 2 | Usage, including no key and a `--memory` below the minimum |
| 3 | Bad number, uneven row, missing column, bad header, damaged gzip |
| 4 | Input, output or temporary storage, saying which |

Settled in S4:

- **Closed stdout** is exit 4 before the input is opened, even if there would be
  no output. A temporary file could otherwise take its descriptor.
- **Closing stdout** is the last step on success, and a failure is exit 4. Some
  file systems report a failed write only then. If another process or stderr
  (`2>&1`) still has the file open, `bx` may not see such an error.

## Implementation

- Own merge sort over an index entry with an 8-byte prefix of the first key.
  Keys are parsed once and held with each row: 48 bytes per row with one key and
  16 for each further key.
- Runs hold length-prefixed raw rows; keys are parsed again when merging. Only
  neighbouring runs are merged, so ties keep input order. Buffers are 64 KiB
  per run, less under small limits.
- The list of runs has a fixed size. When it is full, merge runs before reading
  more input. The study did not prototype this or the line cap, so S3 tests
  both, including with a very small list.
- At most two temporary files, made with `mkostemp` and `O_CLOEXEC`, so that
  close-on-exec has no gap, and unlinked at once. Mode 600, used through `pread`
  and `pwrite`. `EINTR` is retried, except from `close`: the descriptor is then
  already released, so it counts as closed.
- Share the number parser that is now private to `src/filter.c`.

## Why

- **Errors.** `sort` accepts `abc` as a number and a column that does not exist,
  with status 0. A sorted file then looks right and is not.
- **Tables.** `sort` puts missing values first, needs a wrapper to keep a header
  and can lose a final CR.
- **Cost.** At equal limits and with identical output, total CPU was 0.32–0.40×
  Apple sort and 0.56–0.74× GNU sort. This was one busy ARM64 machine with files
  up to 101 MB; it justifies the design, not a published claim.

## Alternatives

- **Validate, then run `sort`.** No new code, but it reads the input twice, so
  it cannot take a pipe, and it leaves the missing value rule unsolved.
- **`qsort`.** Has no context argument, so key settings would need global state
  or a copy per row. glibc allocates outside the limit, and version 2.36 turned
  quadratic when that allocation failed.
- **Keys stored in runs.** 6–18% less CPU for 1.34× the input on disk.
- **A limit on everything.** Needs a second table reader that stores no fields,
  to help only rows with extreme numbers of columns.
- **`tmpfile`.** glibc always uses `/tmp`, which is often small or in memory.
- **`O_TMPFILE`.** Closes the gap for a kill, but only on Linux and not on every
  file system. It can be added without changing the contract.
- **A callback for storage.** No caller needs it yet.
- **Key syntax such as `start:nr`.** Shorter, but a column name can itself end
  in `:nr`. Separate options need no quoting rules.

## Consequences and migration

- No existing signature, flag, exit code or JSON field changes. Discovery gains
  a command. Code that switches on every status needs one more case.
- The library now needs 64-bit `size_t` and file offsets. It no longer builds on
  32-bit systems, which [ADR 008](008-platform-support.md) already excludes.
- Temporary files hold unencrypted input data. They are private and have no
  name, but sensitive data should use a suitable `--temp-dir`.
- Where memory is strictly accounted, reserving 256 MiB can fail even for a
  small input. The error is `BX_NOMEM`; lower `--memory`.

**Revisit when** real rows approach half the limit, decimals need more than
binary64, a caller needs rows returned instead of written, or sorting time
limits a real workload enough to justify threads
([ADR 010](010-explicit-parallelism.md)).

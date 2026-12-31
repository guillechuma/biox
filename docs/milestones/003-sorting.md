# Sorting with a memory limit

Sort tables larger than memory from the library and `bx`. This is the first
class D operation of [ADR 009](../decisions/009-performance-priorities.md),
which asks for memory and temporary storage budgets, spill behavior, failure
handling and cleanup before implementation. Use the
[workflow](../workflow.md) for individual assignments. **Status:** scope
approved 2026-12-31. Each stage needs approval before the next one starts.

**Outcome.** A library operation and a `bx sort` command order the rows of a
delimited table by one or more columns, within a stated memory limit, from a
file or a non-seekable stream. Rows that do not fit go to temporary files.

**Excluded.** Joins, removing duplicates, locale or natural order (`chr2`
before `chr10`), compressed output or temporary files, multithreading,
BAM/VCF or other biological formats, and new CI.

**Why not only `sort`.** Both Apple sort 2.3 and GNU sort accept `abc` as a
number and a column that does not exist, with status 0. They put missing
values first and have no option to keep a header first. Corrected after
[S1](../research/004-sorting.md): precision with large integers is not a
reason. `sort -n` orders them exactly; only Apple's `sort -g` does not.

## Proposed contract

S1 tested these proposals and S2 settles them. On 2026-12-31 the maintainer
accepted the [S1](../research/004-sorting.md) recommendations, which change
three of them: the limit covers what the sort holds, not the table reader;
a kill may leave one empty file; and a storage failure in the final merge can
follow partial output. ADR 015 will replace this section once accepted.

- **Keys:** several columns, by position or name. Each has a text or number
  type and a direction. Text uses unsigned byte order. Numbers are used only on
  request and compare as `bx_compare` does, without rounding integers.
- **Order:** stable; rows with equal keys keep their input order. Missing
  values come last in either direction.
- **Errors:** an invalid number or uneven row fails with its line, and exit 3
  in `bx`. No row is written until all input has been read and checked.
- **Memory:** one limit covers everything the sort retains. 256 MiB is a
  candidate default. A row that cannot fit is an error, never an overrun.
- **Temporary files:** none if the rows fit. Otherwise private, in a folder the
  caller can choose, and unlinked as soon as they are opened. A full disk is an
  error. State the space needed relative to the input.
- **Bytes:** rows and the header are unchanged, except that a last row without
  a line ending gets one if another row follows it. That must not turn a final
  CR into part of the ending; see [ADR 011](../decisions/011-projection-round-trips.md).

## S1 — Research

Follow the [research protocol](../research/README.md); report as
`docs/research/004-sorting.md`. Scratch prototypes only. Limits: 45 minutes of
worker time and 10 GB of disk, then report what remains unmeasured.

- Compare in-memory methods and row layouts, including the bytes needed per
  row beyond its text. Is `qsort` acceptable, given that it is not stable and
  may allocate?
- Compare ways to write and merge runs: number of runs merged at once, buffer
  sizes, open file limits and more than one merge pass.
- Compare `tmpfile`, `mkstemp` with `unlink`, and a caller-supplied interface.
  Cover the folder used, permissions, cleanup after a kill, and errors that
  appear only at flush or close.
- Test memory limits from the smallest useful one up to one that holds all
  rows. Check the peak that the system reports, not only the sort's own count.
- Compare with the unchanged alternative, `LC_ALL=C sort` with a stable option
  and an equal memory limit, after checking that output matches.
- Recommend an answer for each S2 choice, with the evidence that would overturn
  it. If biox should not sort in process, say so.

## S2 — Decision

Record as ADR 015. The maintainer accepts it before S3 starts. Settle:

- the contract above, including how numbers that compare equal but differ in
  text are ordered, and how missing values are marked;
- the algorithm, the default and smallest memory limit, and what it covers;
- temporary files: interface, folder, cleanup, disk space and merge passes;
- the library interface, ownership and state after a failure;
- status codes, command options and exit codes.

## S3 — Library

Implement the operation and public API with tests and documentation. No CLI
changes. Separate implementation from review.

## S4 — CLI

Add `bx sort`, including `--gzip`. Keep help, `bx commands --json`, JSON
diagnostics and README in sync. Separate implementation from review.

## Acceptance checks for S3 and S4

- **Content (G03):** output equals an independent model on random tables:
  several keys, ties, missing values, headers, CRLF, embedded NUL, empty input
  and no final LF. File and pipe input agree.
- **Limits:** output is identical for every memory limit that can hold the
  rows, including limits that force several merge passes.
- **Memory (G04):** peak memory stays flat as input grows well past the limit.
- **Failure coverage (G08):** fail every new allocation and every create,
  write, flush, seek, read and close of a temporary file. Errors are reported,
  memory and descriptors are released, and no output precedes an input error.
- **Cleanup:** no file remains after success, failure or a kill at any stage
  where unlinking was possible. State any gap.
- **Memory safety:** sanitizers and a fuzz target that compares memory limits.
- **Unchanged paths:** existing commands give identical results.

## S5 — Checkpoint

- Rerun the affected Tier 1 targets of [ADR 008](../decisions/008-platform-support.md).
  Mark missing targets unmeasured. The physical x86-64 run required by the
  [previous checkpoint](../audit/003-compressed-input-checkpoint.md) still
  applies before a release.
- Compare with `LC_ALL=C sort` per G09 at equal memory limits: matching output
  first, then alternating runs. Report wall time, total CPU time, peak memory
  and temporary disk space. No speed target is set yet.
- Record the process figures below. The maintainer decides whether to close.

**Process record.** For every stage, log start and end, worker time and
maintainer interventions. Count planned approvals separately from corrections,
decisions and unblocking. Keep the live log outside Git and commit the totals
with the checkpoint assessment.

# S1 — Sorting with a memory limit

**Recommendation: sort in process**, with one fixed memory block, our own
stable merge sort, keys parsed once, and runs in an unlinked temporary file.
Three points of the proposed contract need changing: the memory limit cannot
cover everything while input comes through `bx_table`, unlinking leaves a short
gap where a kill strands an empty file, and a failure during the final merge
can follow partial output. The maintainer decides these in ADR 015.

- **Question:** should biox sort, and how ([milestone S1/S2](../milestones/003-sorting.md))?
  P01, P02, P05, P07, P09, P12; G01, G03, G04, G08, G09.
- **Alternatives:** unchanged `LC_ALL=C sort -s`, with a shell wrapper to keep
  the header; `qsort`; parsing keys on each comparison; keys stored in runs.

## Rule and predictions, fixed before measuring

Correctness is a veto. Sort in process only if `sort` misses a contract item
even with a header wrapper, total CPU is at most 1.5× the platform's `sort` at
an equal limit, and peak RSS is at most the limit plus 4 MiB for short rows.
Parse once if it saves 20% CPU. Reject `qsort` if it allocates, turns quadratic
or needs global state, unless our own sort costs 20% more. Take the smallest
buffer where halving it costs over 10%. Store keys in runs only for 15% less
CPU and at most 1.25× the input on disk. Defer effects inside baseline noise.
All thresholds are the researcher's judgment. Limit: 45 minutes, 10 GB.

| Prediction | Result |
| --- | --- |
| A key of nearest double plus integer remainder orders like `bx_compare` | Held on 30 million pairs, 9 million of them equal |
| glibc `qsort` allocates, macOS does not, neither turns quadratic | Third part wrong: glibc 2.36 does when its allocation fails |
| Parsing once: 2× faster for numbers, under 20% for text | Wrong for text: about 3× |
| Total CPU below Apple sort, within 1.5× of GNU sort | Held |
| Growing by `realloc` peaks at 1.5× on macOS | Wrong for one buffer growing alone: 1.0–1.1× on both. A 3 MiB row did show extra copies |
| A very wide row breaks the memory limit | Held, by up to 37 MiB |
| 64 KiB per run is within 10% of 1 MiB | Held |
| `tmpfile` ignores `TMPDIR` on glibc, honours it on macOS | Held |
| stdio reports a full disk only at flush or close | Held for data smaller than its buffer |
| `sort -g` merges 2^53 and 2^53+1; `sort -n` does not | `-g` only on Apple; GNU on ARM64 keeps them apart |

## Setup

Clean `a0cafba`. Apple M1, 16 GB, macOS 27.0.1, Apple Clang 21, `-O2 -g` and
the project's strict FP flag. Apple sort 2.3 (199). Linux: local images only, no
network, in a virtual machine: ARM64 Debian 13, GCC 14.2, glibc 2.41, GNU sort
9.7; also glibc 2.36 for `qsort`. **Poor timing conditions:** battery power,
load 8–12 from other work, and 20 of 21.5 GB swap already in use. Files were
warm. Runs were on an SSD with free page cache.

Fixture: Python 3.12, seed 7, 2,000,000 rows, 101 MB: `chr{1..22} position
position+100 48-bit-hex float +`, tab-separated. "Half" is its first 800,000 rows.

The scratch prototype reads through `bx_table`. Rows fill one `malloc` block
from the bottom and the index fills it from the top. A full block is merge
sorted and appended to one file as length-prefixed raw rows. Neighbouring runs
are merged through a heap, with ties going to the earlier run.

## Correctness, checked before timing

Reference: a Python model using exact fractions and its own stable sort.

- 1,270 random tables, each with 5 layouts and 2 limits, matched on macOS and
  Linux ARM64, partly under ASan and UBSan. They cover up to four keys, mixed
  types and directions, ties, missing values, integers to 2^64−1, headers, CRLF,
  embedded NUL, pipes, and last rows without LF, 149 of them ending in CR. 566
  runs needed several merge passes.
- On the 101 MB fixture, output was byte-identical to Apple sort for text,
  integer, decimal and two-column keys, and on half to GNU sort for the first
  three. On half, limits from 20 KB to 256 MiB, and a pipe, gave one checksum.
- Appending LF to a last row that ends in CR loses the CR on reparse. Both
  `sort` programs do this. Writing CRLF, as in ADR 011, kept it.

| | Apple sort | GNU sort 9.7 | Prototype |
| --- | --- | --- | --- |
| 2^53 and 2^53+1 | `-g` equal, `-n` exact | both exact | exact |
| 2^64 | `-n` exact | `-n` exact | error |
| `1e3` against 5 | `-n` puts 1e3 first | same | 5 first |
| `abc` as a number | accepted, status 0 | same | error with line |
| Empty numeric field | sorts as 0 | same | last |
| Column that does not exist | accepted, status 0 | same | error |
| Header | needs a wrapper | same | kept |

The milestone's precision argument is therefore weak: `sort -n` is exact for
integers. The case rests on rejecting bad input, missing values and headers.

Numbers with a point or exponent are binary64, as in `bx filter`:
`9007199254740993.0` equals `9007199254740992` and sorts before
`9007199254740993`. `1e999` and `1e-999` are errors.

## Sorting in memory

Half fixture, 128 MiB limit, no spill, output to `/dev/null`. Median total CPU
[range] of five alternating rounds. "Bytes" is per row beyond its text, for one
key, before padding to 8. Each further key adds 16.

| Layout | Bytes | Integer key, s | Text key, s | Decimal key, s |
| --- | --- | --- | --- | --- |
| Parse on each comparison | 20 | 1.523 [1.501, 1.608] | 1.464 [1.375, 1.516] | 3.582 [3.430, 3.624] |
| Parse once | 36 | .381 [.369, .388] | .457 [.410, .469] | .441 [.409, .579] |
| Same, repeated | 36 | .366 [.355, .410] | .449 [.417, .534] | .452 [.393, .662] |
| Same, with `qsort` | 32 | .402 [.376, .420] | .447 [.410, .505] | .471 [.435, .655] |
| Parse once, 8-byte prefix in the index | 48 | .220 [.210, .225] | .222 [.213, .260] | .246 [.243, .289] |

- The prefix cut CPU by 42–51%. With a shared 9-byte prefix, its bad case, it
  still took .316 against .381 s.
- At 7 bytes per row, 48 bytes of overhead means about 8× the input in memory.
- **`qsort`:** instability costs nothing to fix, because a row's address gives
  its input order. The other problems remain. It passes no context, so column
  types and directions would need global state or a copy in every row. glibc
  allocates 8 bytes per entry outside our limit. When that allocation failed,
  glibc 2.36 needed 1.07 billion comparisons for 65,536 adversarial items
  (2.41: 1.8 million). macOS allocated nothing and stayed at 3.1 million.

## Runs and merging

Fixture of 101 MB, integer key, prefix layout; three or four rounds.

| Buffer per run, 16 MiB limit | 4 KiB | 16 KiB | 64 KiB | 256 KiB | 1 MiB |
| --- | --- | --- | --- | --- | --- |
| Total CPU, s | .946 | .774 | .726 | .728 | .759 |

Ranges overlap from 16 KiB up, so the choice there rests on call count and
judgment: 3,175 file operations at 64 KiB against 50,496 at 4 KiB.

| Runs merged at once, 4 MiB limit, 51 runs | 2 | 4 | 8 | all 51 |
| --- | --- | --- | --- | --- |
| Passes | 6 | 3 | 2 | 1 |
| Total CPU, s | 1.528 | 1.078 | .875 | .711 |

| Limit | 64 KiB | 256 KiB | 1 MiB | 4 MiB | 16 MiB | 64 MiB | 256 MiB |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Runs / passes | 3616 / 5 | 904 / 4 | 211 / 3 | 51 / 1 | 13 / 1 | 4 / 1 | 0 / 0 |
| Total CPU, s | 1.694 | 1.324 | 1.037 | .731 | .692 | .711 | .540 |
| Peak RSS, MiB | 2.0 | 2.0 | 2.7 | 5.7 | 17.7 | 65.7 | 199.2 |

- **Disk:** one pass needs the input plus 1–2 bytes per row here (1.02×; 1.15×
  at 7 bytes per row). Several passes alternate two files and need twice that.
  Sampled peaks were 1.47× for GNU sort and 1.74× for Apple sort (half, text key,
  4 MiB limit).
- **Descriptors:** two at most. With a limit of 8 descriptors the prototype
  and GNU sort worked; Apple sort failed with "Too many open files".
- **Keys in runs** saved 6%, 18% and 6% CPU (integer, decimal, text) but needed
  1.34× the input on disk. Rejected by the rule.

## Against `sort`

Identical output checked first. Stable option, equal limit, prefix layout;
three rounds on macOS, seven on Linux. Wall / CPU in seconds.

| | `sort` | `sort` repeated | Prototype | RSS, MiB |
| --- | --- | --- | --- | --- |
| macOS, 64 MiB, text | 1.756 / 1.723 [1.684, 1.737] | 1.721 / 1.682 | .824 / .685 [.676, .700] | 91.1 against 65.7 |
| macOS, 64 MiB, integer | 2.339 / 2.276 [2.168, 2.328] | 2.192 / 2.166 | .746 / .725 [.697, .759] | 87.7 against 65.7 |
| Linux, 16 MiB, half, text | .348 / .348 [.329, .364] | .338 / .337 | .256 / .256 [.249, .270] | 17.5 both |
| Linux, 16 MiB, half, integer | .453 / .453 [.448, .551] | .453 / .453 | .254 / .253 [.249, .317] | 17.5 both |

Decimal keys were measured only without the prefix, against `-g`: 1.238 against
3.256 s on macOS and .887 against 4.083 s on Linux, where samples varied up to
2.8×. Take the direction from these, not the ratio.

## Peak memory

Process RSS minus the limit, in MiB, where the block filled. The last line also
includes runs that stopped with `BX_LIMIT`. The program alone uses about 1.6.

| Rows | macOS | Linux |
| --- | --- | --- |
| Short (7 bytes) and long (100 KB) | 1.6–1.8 | 1.5–1.7 |
| One 3 MiB row among short ones | 6.8 | 4.6 |
| 2 MiB rows of only delimiters | 34–37 | 32–35 |

One block avoids growth copies in the sort itself, and pages are used only as
rows arrive: four rows under a 256 MiB limit used 1.6 MiB. The excess comes from
the reader. `bx_lines` keeps a buffer up to twice the longest row, plus a
copy while it grows. `bx_table` keeps 16 bytes per field, rounded up to a
power of two: 64 MiB reserved for those 2 MiB rows, whatever the limit is.

A row must also leave room for a second one, or two runs cannot be merged. The
prototype rejects rows over about half the limit, even if they would fit alone.

## Temporary files

| | Folder | Mode | If killed |
| --- | --- | --- | --- |
| `tmpfile` | macOS `TMPDIR`; glibc always `/tmp` | 600 | Not tested; glibc had no name to remove |
| `mkstemp`, then `unlink` | Caller's | 600, even with umask 0 | Empty file left if killed between the two calls |
| Linux `O_TMPFILE` | Caller's | 600 | No name exists, but a shared Docker folder refused it (`EOPNOTSUPP`) |
| Apple and GNU `sort` | `-T` | 600 | All files left, with data (3 at the time of the kill) |

- Killing the prototype at each of 220 file operations left a file only at the
  two points between `mkstemp` and `unlink`, always empty. 40 kills at random
  times left none.
- Failing each operation once gave exit 4 for all but the two closes, which the
  prototype ignored: by then all data had been read back. Nothing stayed on
  disk. 29 failures struck during the final merge, after some output.
- A bad number in the last row, after spilling, gave exit 3 and no output.
- **Full disk** (4 MiB tmpfs, 8 MiB macOS image): exit 4, no output, no files.
  Apple sort left its files there, and also after running out of descriptors.
- With stdio, 500 kB went into a nearly full disk without error until
  `fflush`. After a failed `fwrite`, glibc's later `fflush` and `fclose`
  returned 0. `pwrite` reported a short write, then `ENOSPC`, at once.
- No method sets close-on-exec by default. A file size limit (`ulimit -f`)
  kills the process by signal unless ignored; no file remained.

## Recommended S2 answers

Measured above unless marked *judgment*.

| Choice | Recommendation and reason | Overturned by |
| --- | --- | --- |
| Sort in process | Yes. A wrapper keeps the header, but `sort` cannot reject bad numbers, put missing values last or keep a final CR. | A maintainer view that validating first and then running `sort` is enough |
| Keys and order | As proposed. Equal numbers with different text (`1`, `1.0`, `01`) keep input order. Say that decimals are binary64. Require nearest rounding, as filters do. | Users who need decimals beyond binary64; then compare digits as `sort -n` does |
| Missing values | Empty or the exact `--missing` token, for text and numbers, last in both directions. Same rule as `bx filter`. Empty text sorts first in `sort`, so document it. *Judgment.* | Users who need empty text first |
| Last row | Add LF, or CRLF if its content ends in CR, only when another row follows. | – |
| Algorithm | Own merge sort, about 15 lines. One block, 8-byte prefix, keys parsed once; merge neighbours only. | An input where the prefix costs more than it saves |
| Memory limit | Cover the block, which holds rows, index, scratch and merge buffers. Document the reader separately: up to about 3× the longest row, 16–32 bytes per column (more while growing) and the header names. **The proposed "one limit covers everything" fails with `bx_table` as it is.** | A strict limit: then S3 must read lines and count delimiters without storing fields |
| Row too large | `BX_LIMIT` for a row over half the block, whether or not it spills, so the result does not depend on the other rows. Say "half" in the contract. | Real rows near the limit; then stream row bodies during the merge |
| Default | 256 MiB is safe: it is a ceiling, not a reservation. Larger limits gained nothing from 4 to 64 MiB; only avoiding the spill did (−24%). *Judgment.* | Hosts with less memory or strict overcommit; 64 MiB costs little |
| Smallest limit | 1 MiB. Less works (3,000 bytes in tests) but saves no real memory: RSS stays at 2 MiB or more. *Judgment.* | – |
| Runs | 64 KiB per run, or an eighth of the limit if smaller; as many runs at once as fit. One pass then covers about 2 GB of these rows at 16 MiB and 500 GB at 256 MiB (calculated). | Spinning or network disks |
| Temporary files | `mkstemp`, `unlink` at once, close-on-exec, `pread`/`pwrite`; two files at most. Not stdio, not `tmpfile`. No callback interface: the failure tests can rename calls, as they do for `read`. Try `O_TMPFILE` later. *Judgment.* | A caller without a file system |
| Folder | The library takes a path and never reads the environment. No path means no spill: `BX_LIMIT` when full. `bx` uses `--temp-dir`, then `TMPDIR`, then `/tmp`. *Judgment.* | – |
| Cleanup promise | "At most one empty file remains, and only if killed between two adjacent calls." Do not block signals in a library. | A demand for no gap: only `O_TMPFILE` gives it, on some Linux file systems |
| Disk promise | Input plus a length per row (1–2 bytes for rows under 16 KB), doubled if several passes are needed. | – |
| Output after failure | "No output before all input is checked." A read error in the final merge can still follow partial output, as with `select`. | A demand for all-or-nothing: write to a file and rename it |
| Library interface | `bx_sort(table, keys, count, options, out)`, shaped like `bx_filter`: it consumes a fresh table, frees everything on any return, and leaves line and column in the table. *Judgment.* | A caller that wants rows back instead of a stream |
| Statuses and exits | Keep `BX_INVALID`, `BX_WIDTH` and `BX_NOT_FOUND` at exit 3, and `BX_IO` at 4. `BX_LIMIT` and `BX_NOMEM` stay at 1, as today. `BX_IO` cannot say whether input, output or temporary storage failed, so report which one in the options or a new status. | – |

S3 must share the number parser that is private to `src/filter.c`.

## Coordinator check

Made after the study with the same prototype on the same busy macOS host. A
second Python model, written separately, matched 5,400 runs with three layouts
and three limits; 740 needed several passes. The number key held again on 30
million pairs. CPU against Apple sort at 64 MiB was .691 against 1.765 s (text)
and .722 against 2.299 s (integer), after checking for identical output.

Two gaps the study does not mention:

- **A long line is read in full before it is refused.** The prototype sets no
  line cap. Under a 1 MiB limit, single lines of 16, 64 and 256 MiB took the
  process to 20, 68 and 257 MiB before `BX_LIMIT`. Capping `bx_lines` at the
  largest row that the sort accepts would stop this. Not prototyped.
- **The list of runs is outside the block** and grows with the input: 24 bytes
  per run, doubling by `realloc`. It is small, but not covered by the limit.

## Limits

- **Unmeasured:** x86-64 of any kind; glibc 2.28; macOS 12; cold files, slow or
  network disks; files larger than 101 MB; sorting under memory pressure we
  control; real data; reading gzip; allocation failure in the prototype;
  fuzzing; `O_TMPFILE` in use; `tmpfile` under a kill; many keys in timing runs.
- `sort` was asked for the same limit but may count differently: Apple sort used
  27 MiB more than it was given. GNU sort 9.7 showed equal wall and CPU time, so
  its threads did not help here.
- The machine was swapping and busy. Differences under about 20% on macOS, or in
  the first Linux series, are not claims.
- Two early measurements were wrong and were replaced: a macOS allocation
  counter that never fired, and Linux RSS inherited from the parent process.
- Prototypes and raw samples are disposable and not committed.

**Next:** ADR 015. The maintainer decides what the memory limit covers, the
half-limit row rule, missing text values, the cleanup and output promises, and
how `BX_IO` names its cause.

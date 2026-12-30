# C1 — Reading gzip and BGZF

**Recommendation: adopt in-process decoding with system zlib**, requested
explicitly, behind a source hook in `bx_reader`. Defer libdeflate. This
departs from two of the pre-registered thresholds below; the maintainer
should accept or refuse those departures in ADR 014. The case rests on
library use and error reporting, not speed: on less compressible BGZF,
`bgzip -dc | bx` uses **less** CPU than in-process zlib.

- **Question:** should biox decode in-process, with which library and
  interface ([milestone C1/C2](../milestones/002-compressed-streams.md))?
  P01, P02, P05, P07, P09, P12; G01, G03, G04, G07–G09.
- **Alternatives:** unchanged `gzip -dc | bx`, or `bgzip -dc | bx` for BGZF;
  zlib; zlib plus libdeflate for BGZF blocks; a decoding `FILE` (`funopen`) over the unchanged library.

## Rule and predictions, fixed before measuring

Correctness is a veto. Adopt in-process only if it reports a failure the
pipeline hides, uses no more total CPU, has fixed decoder state (≤ 256 KiB)
and gives a live `head` no later. Accept wall time up to 1.5× the pipeline.
Add libdeflate only if it cuts total CPU of BGZF `inspect` or `stats` by
≥ 25%. Defer effects inside baseline noise. Limit: 45 minutes. Both numbers
were the researcher's judgment, not approved budgets.

| Prediction | Result |
| --- | --- |
| zlib passes every case; libdeflate cannot stream one large member | Held (the latter from its API, not a run) |
| libdeflate decodes BGZF about 2× faster | Less: whole-command CPU −3% to −33% |
| zlib uses 5–20% less total CPU, more wall time | Mostly held against Apple gzip; wrong against bgzip on B; on Linux it also beats GNU gzip on wall time |
| Tiny members: still beats the pipeline | Held, 2–14× less CPU |
| `fread` of 64 KiB blocks a live `head`; one byte does not | Held, but one byte costs about 24× |
| Apple gzip delivers flushed data, GNU gzip does not | Half wrong: Apple gzip holds a sync-flushed open member |

## Setup

Clean `ae6da53`. Apple M1, 16 GB, macOS 27.0.1, Apple Clang 21, `-O2 -g`
and the project's strict FP flag, zlib 1.2.12 (system), libdeflate 1.27
(Homebrew, static), Apple gzip 487.0.1, bgzip 1.25 (Homebrew, one thread,
links libdeflate). Other work was running (load 3–8). Linux: local images
only, no network. ARM64 Debian 12, GCC 12.2, zlib 1.2.13, GNU gzip 1.12. That image lacks `zlib.h`, so the build
used the macOS SDK's 1.2.12 header with Debian's library.

The scratch prototype parses gzip headers itself, calls raw `inflate` and
`crc32`, and checks CRC, length, FHCRC, BGZF block size and final marker.

Fixtures: Python 3.12, seed 7, 200,000 distinct rows repeated to 128 MiB,
zlib level 6. **A**, compressible: `sample{i%50} group{i%7} {i%100} PASS
chr{i%22+1}`. **B**, less so: 64-bit hex, `random()`, `gauss(0,1)`; both
tab-separated. Each as one member (12 / 71 MB) and as BGZF with 65,280-byte
blocks (19 / 72 MB). **Tiny**: the first 16 MiB in 100-byte members.

## Correctness, checked before timing

Reference: the original bytes, plus GNU gzip 1.10, which has its own
inflate and agreed on all ten fixtures given to it.

- 124 content cases matched with ASan and UBSan on macOS and without on
  Linux ARM64: one, many, empty and one-byte members, all optional header
  fields, stored blocks, concatenated BGZF and a 30 MB line (3 MB on Linux),
  with 1, 7 and 65,536-byte output and 1 and 65,536-byte input buffers. A
  60-case subset passed on zlib 1.2.11 (Ubuntu 22.04 ARM64) and 1.3.2
  (x86-64 Clang 22, emulated).
- Cutting three fixtures at every byte: only the two cuts between plain
  members passed. Terminal errors repeated.
- Every single-bit flip in a member: none changed output silently. Accepted
  flips were in MTIME, XFL, OS, FTEXT, deflate padding and the BGZF `BC` tag.
- Failing each zlib allocation through its hook returned an error. There
  are two; the second, the window, happens during decoding.

| Input | Apple gzip | GNU gzip 1.12 | bgzip | Prototype |
| --- | --- | --- | --- | --- |
| BGZF marker removed | **0, silent** | **0, silent** | 0, warns | truncated |
| BGZF block size wrong | **0, silent** | **0, silent** | 1 | corrupt |
| Zero bytes appended | 2 | **0, silent** | 1 | corrupt |
| Other bytes appended | 2 | 2 | 1 | corrupt |
| Cut member, bad CRC, empty input | 1 | 1 | 1 | truncated or corrupt |

`pipefail` therefore does not close the gap for gzip: with the marker
removed, `gzip -dc | bx inspect --json` under `pipefail` exits 0 with a
plausible report. The prototype exits 3 without one. With bgzip, `pipefail`
catches every failure in the table except the missing marker, which leaves
status 0 and a warning on stderr.

## Speed and memory

Median [range]; five or six alternating rounds after one warm-up, warm
files, startup and output included. CPU is user plus system for all
processes. The repeated pipeline differed by at most 4% in either metric.
"Pipeline" means `gzip -dc | bx`; the BGZF table below adds bgzip.

| macOS | Pipeline wall / CPU, s | zlib wall / CPU, s | libdeflate CPU, s |
| --- | --- | --- | --- |
| A one, inspect | .068 / .087 [.087, .087] | .067 / .065 [.065, .067] | – |
| B one, inspect | .311 / .349 [.345, .367] | .313 / .311 [.309, .327] | – |
| A BGZF, inspect | .078 / .106 [.105, .116] | .085 / .083 [.081, .085] | .068 [.067, .070] |
| B BGZF, inspect | .319 / .362 [.336, .407] | .328 / .322 [.308, .359] | .216 [.210, .226] |
| A one, stats | .271 / .322 [.321, .326] | .297 / .295 [.294, .298] | – |
| B one, stats | .304 / .531 [.528, .538] | **.494** / .493 [.491, .498] | – |
| A BGZF, stats | .271 / .337 [.335, .340] | .311 / .310 [.309, .310] | .300 [.300, .302] |
| B BGZF, stats | .293 / .519 [.517, .522] | **.495** / .494 [.491, .496] | .394 [.392, .395] |
| B BGZF, select | .708 / 1.009 [1.006, 1.015] | .975 / .971 [.965, .992] | .872 [.869, .879] |
| A tiny, inspect | .147 / .204 [.189, .220] | .057 / .055 [.052, .058] | – |
| B tiny, inspect | .358 / .517 [.509, .538] | .247 / .243 [.236, .245] | – |

| macOS, BGZF only | `bgzip -dc \| bx` wall / CPU, s | zlib CPU against it | libdeflate CPU against it |
| --- | --- | --- | --- |
| A inspect | .089 [.072, .092] / .101 [.100, .102] | −18% | −33% |
| B inspect | .209 [.203, .218] / .246 [.238, .257] | **+31%** | −12% |
| A stats | .271 [.270, .280] / .329 [.328, .332] | −6% | −9% |
| B stats | .275 [.271, .275] / .440 [.425, .444] | **+12%** | −10% |
| B select | .707 [.705, .710] / .919 [.910, .922] | **+6%** | −5% |

| Linux ARM64 | Pipeline wall / CPU, s | zlib wall / CPU, s |
| --- | --- | --- |
| A one, inspect | .451 / .521 [.514, .553] | .152 / .148 [.148, .150] |
| B one, inspect | 1.001 / 1.055 [1.054, 1.061] | .587 / .564 [.562, .569] |
| B BGZF, inspect | 1.075 / 1.127 [1.117, 1.132] | .596 / .573 [.571, .591] |
| B one, stats | 1.012 / 1.398 [1.377, 1.400] | .915 / .892 [.890, .927] |
| A tiny, inspect | 1.127 / 1.234 [1.227, 1.267] | .093 / .089 [.089, .096] |

- **Total CPU against gzip** is lower everywhere, by 4–25% on macOS
  excluding tiny members. The B BGZF `inspect` ranges overlap, so defer that one.
- **Total CPU against bgzip** is 6–31% *higher* for zlib on B and 6–18% lower
  on A. In-process libdeflate is 5–33% lower on both.
- **Wall time misses the rule** on macOS `stats` for B: 1.63× and 1.69×.
  The pipeline decodes on a second core. Against bgzip, B takes 1.57×
  (`inspect`) and 1.80× (`stats`). Both pipelines remain available to users.
- **Peak RSS**, macOS: gzip 1.2 plus bx 1.7 MiB, against 1.8 in-process
  (libdeflate 1.9; bgzip alone 6.0). Linux: 1.2 plus 1.4 against 1.5.
  RSS did not grow from a 0.1 MB to a 128 MiB table.
- **zlib state** is two allocations, 39,928 bytes, at every size tried. The
  compressed buffer (64 KiB here) is extra.
- **Line cap:** a 292 KB file holding one 300 MB line stopped at a 1 MiB
  cap with `BX_LIMIT` and 2.8 MiB peak RSS.
- **Small file** (0.1 MB): 2.3 against 3.9 ms CPU; wall time within noise.
- **Plain input:** the hook changed `inspect` and `stats` by less than the
  repeated baseline did (15 rounds).

Stale objects made the first timing run decode nothing; the output check
caught it. The first `stats` run overlapped other tests and was discarded.

## Live pipe

The producer sends three lines, then holds the pipe open for 1.5 s. Time
until `head -n 3` finishes; median of five, or two for blocked `fread`.

| Data sent | `gzip -dc \| bx head`, macOS / Linux | `fread` 64 KiB | `read(2)` 64 KiB, macOS / Linux |
| --- | --- | --- | --- |
| Sync-flushed open member | blocked / blocked | blocked | 9 / 1 ms |
| Complete plain member | 8 ms / blocked | blocked | 8 / 1 ms |
| Complete BGZF block | 10 ms / blocked | blocked | 7 / 1 ms |

One-byte `fread` was also live, but `inspect` rose from 0.07 to 1.65 s (A)
and 0.33 to 7.98 s (B; single runs). `read(2)` matched 64 KiB `fread`. The
decoder must also return output it already has before reading again, and ask
`inflate` for held output whenever the previous output buffer filled.

## Dependency facts

| | zlib | libdeflate |
| --- | --- | --- |
| License | [zlib](https://github.com/madler/zlib/blob/master/LICENSE) | [MIT](https://github.com/ebiggers/libdeflate/blob/master/COPYING) |
| Streaming | Yes | [Whole buffers only](https://github.com/ebiggers/libdeflate); fits BGZF, not one large member |
| Allocator | Per stream | [None before 1.6, process-global before 1.19](https://github.com/ebiggers/libdeflate/blob/master/NEWS.md) |
| Debian 10 (glibc 2.28) | [1.2.11](https://sources.debian.org/src/zlib/) | [1.2](https://sources.debian.org/src/libdeflate/) |
| Debian 12 / Ubuntu 22.04 | 1.2.13 / [1.2.11](https://launchpad.net/ubuntu/+source/zlib) | 1.14 / [1.10](https://launchpad.net/ubuntu/+source/libdeflate) |
| macOS | In the SDK | Not in the SDK |

- Do not call `inflateGetHeader`: [CVE-2022-37434](https://nvd.nist.gov/vuln/detail/CVE-2022-37434)
  affects its callers through 1.2.12, which covers the floors above unless
  patched. A small header parser is needed for the block size anyway.
- Do not use `gzread`: it [ignores trailing garbage and defers truncation
  errors to close](https://github.com/madler/zlib/blob/v1.2.11/zlib.h).

## Recommended C2 answers

Evidence is measured above unless marked *judgment*.

| Choice | Recommendation and reason | Overturned by |
| --- | --- | --- |
| Decoder | System zlib with our own header parser and allocator hook. Builds need zlib's development header. | A Tier 1 target without zlib, or a mismatch there |
| libdeflate | Defer. It **met** the 25% rule on B BGZF `inspect` (−33%) but not on `stats` (−20%, −3%). It would add a second path, needs Homebrew on macOS and lacks per-decoder allocators at the floors. It is also the only in-process option that used less CPU than `bgzip -dc \| bx` on B (−5% to −12%; zlib +6% to +31%). *Judgment*, and a close one, that the costs outweigh this; it can be added later behind the same interface. | A requirement that BGZF cost no more CPU than bgzip: zlib already fails it on B, so add libdeflate in C3 |
| Link flag | `-lz`, only for callers that use gzip. With a function pointer in the reader, a plain consumer linked without it; with a direct call it did not. | Shared-library packaging |
| Activation | Explicit: a separate library constructor and a CLI `--gzip` flag. With detection, files cut to 0 or 1 byte pass as plain text (`bx inspect` exits 0), breaking the every-byte-cut check, and `inspect` could no longer count compressed bytes. The cost: forgetting the flag still gives a plausible wrong report. | Evidence that users often forget it; then add a hint or detection with an opt-out |
| Statuses | Append `BX_TRUNCATED` (input ended early, marker missing, empty) and `BX_CORRUPT` (all else). CLI exit 3, invalid input; read failures stay 4. *Judgment.* | A caller needing finer causes |
| Trailing bytes | Reject all, including zeros. [RFC 1952](https://www.rfc-editor.org/rfc/rfc1952#section-2.2) allows nothing after members, and a zero tail can hide lost members. Stricter than GNU gzip. | Real zero-padded files users must read |
| Empty input | `BX_TRUNCATED` when gzip was requested; gzip and bgzip also fail. Plain empty input is unchanged. | – |
| BGZF rule | Any member with a valid `BC` field makes the input BGZF; the last member must then be an empty BGZF block. [The SAM specification](https://github.com/samtools/hts-specs/blob/master/SAMv1.tex) calls that test sufficient. Also check each block size. | Common writers that omit the marker |
| Reader | A source hook (function and context) in `bx_reader`, so `bx_lines`, tables and `inspect` work unchanged. The caller owns the decoder and both buffers and frees it after the reader. | A simpler design passing the same link and live tests |
| Compressed source | A file descriptor read with `read(2)`, isolated as platform code. A `FILE` that has been read may hold bytes `read(2)` would skip; a descriptor makes that visible. *Judgment.* | A target without POSIX I/O |
| `bx_head` | Keep `bx_head(FILE *, …)` for plain input, since `fread` readers block. Add a version over `bx_reader` that copies chunks up to the last LF. The prototype went through `bx_lines` instead, which buffers a whole line. | Plain readers that return short reads; then one function suffices |

**Rejected: decoding `FILE`.** `funopen` worked with the unmodified library,
including live `head`. But a cut member surfaced as `BX_IO`, so the cause
needs a side channel, and glibc needs the different `fopencookie`.

## Limits

- **Why depart from the wall rule?** *Judgment:* [ADR 009](../decisions/009-performance-priorities.md)
  puts correctness and memory first. A C caller gets a status without running
  a subprocess (P01), and `bx` fails on every error in the table without
  `pipefail` or an installed bgzip. Compared with bgzip under `pipefail`,
  though, only the missing marker is newly reported as a failure. If wall time matters more, the rule as
  written says reject.
- **Does bgzip change the recommendations?** No, but it narrows them. The
  rule's CPU baseline was gzip; against bgzip, zlib also misses the CPU
  condition on B. zlib stays because it handles both formats, exists on every
  target tried and gives the reporting above. CPU savings are not a reason to
  adopt it for BGZF, and deferring libdeflate is now a closer call.
- **Unmeasured:** native x86-64; glibc 2.28; macOS 12 and its zlib; RHEL 8
  packages; zlib-ng, which Fedora 45 ships as its zlib; libdeflate and
  bgzip on Linux; bgzip timing on plain gzip and live pipes; cold files; real data; non-default compression levels; fuzzing.
- Linux ran in a virtual machine. x86-64 was emulated and only checked for
  correctness. Allocation failure inside libdeflate was not tested.
- Prototypes and raw samples are disposable and not committed.

**Next:** ADR 014. The maintainer decides on zlib as a mandatory build
dependency, the `--gzip` flag, both rule departures, whether BGZF must match
bgzip's CPU cost, and rejecting zero padding.

## Coordinator addendum: threads

Measured after the study to answer a maintainer question. Feeding `bx` from
`bgzip -@N -dc` on B BGZF, same Mac (4 performance and 4 efficiency cores,
load 4), seven alternating rounds after one warm-up, identical output.
Median wall / total CPU, s:

| Source | inspect | stats |
| --- | --- | --- |
| `gzip -dc` | .293 / .327 | .298 / .526 |
| `bgzip -@1` | .199 / .233 | .276 / .438 |
| `bgzip -@2` | .099 / .267 | .232 / .448 |
| `bgzip -@4` | .077 / .314 | .232 / .447 |

`stats` stops gaining at two threads because parsing the plain table takes
about 0.22 s itself. These are separate processes, not in-process threads,
and one host. Plain gzip members cannot be split this way.

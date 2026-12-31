# Sorting checkpoint

**Revisions:** `78f161bb94753c808ed71c485d661a23f0efe3fe` for `test`, `sanitize`
and all measurements, compared where noted with `629875e`, from before the
milestone. `61e6af63c17042d489deecbbd632619d4740b4b3` for `fuzz`: it only adds a
feature macro to `tests/fuzz_sort.c`. Assessed 2026-12-31 for
[S5](../milestones/003-sorting.md#s5--checkpoint).

**Recommendation: close the milestone.** The maintainer approved closing it on
2026-12-31, if the final review passed. It did. The acceptance checks for S3 and S4
hold where they were measured, and no defect was found in sorting. Two
[open items](#open-items-outside-this-milestone) concern other commands. At equal
memory limits and with identical output, `bx sort` used 0.29–0.55× the CPU of
Apple sort and 0.45–0.66× that of GNU sort with one thread. With long keys that
share a prefix, it is only about as fast as GNU sort.

**GCC and Clang have now both run this code on Linux ARM64 and on emulated
x86-64.** The oldest glibc was 2.34 (2.28 is the target) and the oldest zlib
1.2.11 (the minimum). On emulated x86-64, `test` and `sanitize` count as failed:
Rosetta breaks one kind of check, (c). Everything else passes, one fuzz run only
with `symbolize=0` (d). A physical x86-64 host has never run this code.

**One defect was found and fixed, in a test.** The sort fuzz target had never
been built on Linux, and `make fuzz` failed there, because `tests/fuzz_sort.c`
used `fmemopen` and `open_memstream` without asking glibc to declare them. The library and `bx` were
not affected.

| When | Condition |
| --- | --- |
| Before a release | Run `make test`, `make sanitize` and `make fuzz` on a physical x86-64 host, as the [last checkpoint](003-compressed-input-checkpoint.md) already requires. |

This is one run per cell by the session that wrote this report, except where a
rerun is noted. It is not a release certification.

## Platforms

Every target of every cell used a fresh `git archive` export and default flags.
No build printed a warning, apart from the errors of the failed fuzz builds.
`test` and `fuzz` are the plain `make` targets. For `sanitize`, a script ran the
commands that `make` prints for the target, up to four at a time. Fuzzing is
10,000 runs of each of three targets with random seeds.

Containers used local images. Where a compiler was missing, it was installed
from the distribution's servers in a throwaway container with nothing of the
project in it. Project code ran unprivileged and without network.

| Target | Compiler | libc / SDK | Make | zlib | test | sanitize | fuzz | Leak control |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| macOS 27.0.1 ARM64 | Apple Clang 21.0.0 | SDK 27.0 | 3.81 | 1.2.12 | pass | pass | unmeasured | not reported |
| same, not Tier 1 | Homebrew Clang 22.1.8 | SDK 27.0 | 3.81 | 1.2.12 | not run | pass | pass | reported |
| Linux ARM64 | GCC 14.2.0 | glibc 2.41 | 4.4.1 | 1.3.1 (a) | pass | pass | n/a | reported |
| Linux ARM64 | GCC 12.2.0 | glibc 2.36 | 4.3 | 1.2.13 (a) | pass | pass | n/a | reported |
| Linux ARM64 | GCC 11.4.0 | glibc 2.35 | 4.3 | 1.2.11 | pass | pass, rerun (e) | n/a | reported |
| Linux ARM64 | Clang 19.1.7 | glibc 2.41 | 4.4.1 | 1.3.1 | pass | pass | pass | reported |
| Linux ARM64 | Clang 16.0.6 | glibc 2.36 | 4.3 | 1.2.13 | pass | pass | pass | reported |
| x86-64, emulated | Clang 22.1.8 | glibc 2.44 | 4.4.1 | 1.3.2 (b) | **fail** (c) | unmeasured | unmeasured | cannot link |
| x86-64, emulated | GCC 13.3.0 | glibc 2.39 | 4.3 | 1.3 | **fail** (c) | **fail** (c) | n/a | reported |
| x86-64, emulated | GCC 11.5.0 | glibc 2.34 | 4.3 | 1.2.11 | **fail** (c) | **fail** (c) | n/a | reported |
| x86-64, emulated | Clang 18.1.3 | glibc 2.39 | 4.3 | 1.3 | **fail** (c), rerun (e) | **fail** (c) | pass | reported |
| x86-64, emulated | Clang 22.1.8 | glibc 2.34 | 4.3 | 1.2.11 | **fail** (c) | **fail** (c) | pass, `symbolize=0` (d) | reported (d) |
| x86-64, physical | GCC and Clang | – | – | – | unmeasured | unmeasured | unmeasured | – |

The leak control is a program that loses 100 blocks on purpose. Apple Clang does
not report it, so that `sanitize` does not cover leaks. Homebrew Clang needs
`detect_leaks=1` on macOS; `sanitize` ran with it and `fuzz` without.

**(a)** These images have no `zlib.h`. Headers of the same version as the image's
library came from the Mac, 1.3.1 from Homebrew and 1.2.13 from a conda package,
and a one-line linker script pointed `-lz` to the library.

**(b)** Assembled from four local images before installing was allowed: Clang
and libc from one; Make, Python 3.9 and an unmodified zlib 1.3.2 header from the
others. It has no sanitizer or fuzzer runtime, so only `make test` could run.
The other Clang 22 cell is complete.

**(c) Caused by emulation, not biox.** Rosetta gives a process whose stdin is
closed its own program file as descriptor 0. This was shown in every x86-64
image: a C program without biox code found descriptor 0 open on itself,
`wc -c <&-` printed a size, and `bx inspect <&-` counted the bytes of `bx`. Two
checks expect a read error there, in `tests/cli_gzip.py` and in
`tests/cli_sort.py`. `make test` stops at the first; everything before it
passed. In all five cells, scratch copies of both suites without that one check
passed, with sanitizers too where they ran. That is extra evidence, not a pass.
Emulated runs are evidence of correctness only, never of speed.

**(d)** Also emulation: printing function names breaks under Rosetta in this
image. The leak control, which has no biox code, and plain `make fuzz` both
ended with a broken pipe. Both worked with `ASAN_OPTIONS=symbolize=0`, and
`make fuzz` then passed in full. No other cell needed this for its result.

**(e) Failed first runs, rerun alone from fresh exports.** With GCC 11 on ARM64,
one `bx freq` call in `sanitize` exceeded its limit of 5 seconds while other
jobs ran; the rerun passed. Load is probably the cause. With emulated Clang 18,
`make test` hung in `tests/cli_usage.py` for over two hours: Python was
apparently stuck starting a child process, and no `bx` process existed. That suite then passed
six times, and the rerun of `make test` got as far as (c). Python under Rosetta
is probably the cause. Neither cause is proven.

**Fuzzing on Linux.** At `78f161b`, `make fuzz` failed with all four Linux Clang
versions, because the sort target did not build. It had been built only on
macOS, where the declaration is always visible. The results in the table are for
the fix, `61e6af6`, on macOS too, where `make test` with Apple Clang was also
repeated and passed.

<details><summary>Images</summary>

- ARM64: GCC 14 and Clang 19 in `biox-checkpoint-bench`, a local Debian 13 image
  without a digest, so these cells cannot be reproduced exactly. GCC 12 and Clang
  16 in
  `golang:1.27.3-bookworm@sha256:972b4110ba0f47539a975c31e52c64765e1ff19f2d74469ae4a595c6676e80a5`.
  GCC 11 in
  `ubuntu:22.04@sha256:f8094bc50f643efc04935a4bc01e4050c7e117cfaefc6653c8215aa876f7762f`.
- x86-64: GCC 13 and Clang 18 in
  `ubuntu:24.04@sha256:541f4bc68ba6724c7bbf055e3f8e9fd1be134f690a5521a22e7904249ed82f09`.
  GCC 11 and Clang 22 in
  `rockylinux:9@sha256:03303863808e9cd79f0c58c833db3e5f9cde9f2abe16804a267b05dc54af86e4`.
- x86-64, cell (b): a local Ubuntu image with Clang 22, also without a digest;
  Make from `quay.io/biocontainers/picard:3.5.0--hdfd78af_1`, Python from
  `quay.io/biocontainers/python:3.9--1`, header from the lxml package in a third
  local image.
- Installed packages have the versions that the distributions served on
  2026-12-31.

</details>

## Comparison with `sort`

Fixtures, commands, rounds and the rule were fixed before timing. Synthetic
tab-separated rows, seed 7, 48 MiB per file: chromosome, position, position +
100, 48-bit hex, a decimal and a strand.

| Case | Key | Rows | Limit |
| --- | --- | --- | --- |
| text | column 4, all distinct | 1,033,643 short (49 bytes), random | 12M |
| long text | column 4, 40 bytes, the first 30 shared by all | 656,255 of 77 bytes, random | 12M |
| integer | column 2 | same as text | 12M |
| two keys | text column 1, then integer column 2 | same | 12M |
| sorted, reversed | two keys | same rows in final or opposite order | 12M |
| wide | two keys | 252,045 rows of 200 bytes, random | 12M |
| fits | two keys | as "two keys" | 256M |
| several passes | two keys | as "two keys" | 1M |

```sh
bx sort --text 1 --number 2 --memory 12M --temp-dir T FILE
LC_ALL=C sort -s -t "$TAB" -k1,1 -k2,2n -S 12M -T T FILE   # GNU: --parallel=1
```

SHA-256 of the output matched for all variants in every case before timing.
**Excluded**, because `sort` treats them differently: missing values, headers,
decimal keys, integers beyond 64 bits, bad numbers and last rows without LF.
Ties were kept, as both sorts are stable. The long text case was added after the
review, and also fixed before it was timed: in the text case the 8-byte prefix
that `bx` keeps for each row decides nearly every comparison, which favors `bx`.

- **macOS:** Apple M1, 16 GB, Apple sort 2.3 (199). Load 2.3–6.0, on battery
  power, with 14 of 15 GB of swap in use by other programs.
- **Linux ARM64:** Docker VM on the same Mac, 8 CPUs, GNU sort 9.7. Load in the
  VM 0.4–1.7.

One warm-up and seven measured rounds, order rotating. Files were warm, output
went to `/dev/null`, startup is included. Two unrelated containers restarted
about once a minute. A check of mine overlapped the start of the first Linux
series, so I repeated its first three cases alone and report the repeats; the
ratios were 0.69, 0.53 and 0.47 before and 0.66, 0.52 and 0.48 after.

**`bx sort` divided by `sort`**, median of the per-round ratios, wall time /
total CPU time. Below 1 favors `bx`.

| Case | Apple sort | GNU sort, one thread | GNU sort, default threads |
| --- | --- | --- | --- |
| text | 0.46 / 0.45 | 0.66 / 0.66 | 0.66 / 0.66 |
| long text | 0.46 / 0.46 | 0.96 / 0.96 (f) | 0.97 / 0.97 (f) |
| integer | 0.39 / 0.38 | 0.52 / 0.52 | 0.51 / 0.51 |
| two keys | 0.45 / 0.43 | 0.48 / 0.48 | 0.48 / 0.48 |
| sorted | 0.44 / 0.44 | 0.45 / 0.45 | 0.46 / 0.46 |
| reversed | 0.55 / 0.55 | 0.60 / 0.60 | 0.60 / 0.60 |
| wide | 0.45 / 0.44 | 0.56 / 0.56 | 0.54 / 0.54 |
| fits | 0.29 / 0.29 | 0.45 / 0.45 | **1.36** / 0.30 |
| several passes | 0.46 / 0.44 | 0.53 / 0.53 | 0.50 / 0.50 |

**(f)** About equal, see below. Every other median lies outside the noise band of a
repeated `sort`, whose median ratios were 0.96–1.03.

**Where `sort` is better, or close:**

- **With threads and enough memory, GNU sort finishes first:** 0.29 against
  0.40 s when all rows fit, for 3.35× the CPU. In the cases that spilled, its
  threads did not help.
- **With long keys that share a prefix, GNU sort is about as fast:** the ratio was
  0.96–0.99 in four series, the one above and three that the reviewer repeated,
  and the noise band moved by as much. The 8-byte prefix decides nothing there. On
  macOS `bx` kept its lead.
- **With several merge passes, `bx` needs about twice the disk:** 2.04× the
  input against 1.09× (Apple) and 1.17× (GNU). This is the documented cost of
  alternating between two files.
- **When all rows fit, GNU sort with one thread uses less memory:** 99 against
  120 MiB. Apple sort used 237, GNU sort with threads 178.

| Peak memory, MiB | `bx`, macOS | Apple sort | `bx`, Linux | GNU sort, one thread |
| --- | ---: | ---: | ---: | ---: |
| Limit 12M, highest case | 13.7 | 20.2 | 13.5 | 13.5 |
| Limit 256M, fits | 118.5 | 236.7 | 119.8 | 99.4 |
| Limit 1M, several passes | 2.7 | 3.2 | 2.4 | 5.5 |

| Peak temporary space / input | `bx` | Apple sort | GNU sort, 1 / default threads |
| --- | ---: | ---: | ---: |
| 12M, short rows | 1.02 | 1.00 | 1.00 / 1.00 |
| 12M, wide rows and long text | 1.01 | 1.00 | 1.00 / 1.00 |
| 256M | 0 | 0 | 0 / 0 |
| 1M | 2.04 | 1.09 | 1.17 / 1.10 |

Space was sampled every millisecond in separate runs, including files without a
name. An instrumented copy counted 10 runs for two keys at 12M, 6 for wide rows and
7 for long text. At 1M it counted 123, which need one merge pass before the final one.

<details><summary>Median [range] in seconds, and MiB/s of input by wall time</summary>

```text
macOS ARM64           wall                    CPU                    MiB/s
text      bx          0.341 [0.338, 0.443]    0.332 [0.329, 0.395]    141
          sort        0.783 [0.736, 0.818]    0.759 [0.726, 0.798]     61
long text bx          0.343 [0.335, 0.359]    0.334 [0.330, 0.336]    140
          sort        0.750 [0.731, 0.790]    0.733 [0.728, 0.759]     64
integer   bx          0.345 [0.340, 0.396]    0.337 [0.333, 0.356]    139
          sort        0.909 [0.878, 1.028]    0.896 [0.873, 0.984]     53
two keys  bx          0.496 [0.469, 0.568]    0.471 [0.462, 0.491]     97
          sort        1.182 [1.040, 1.838]    1.124 [1.035, 1.186]     41
sorted    bx          0.264 [0.262, 0.293]    0.257 [0.255, 0.262]    182
          sort        0.595 [0.587, 0.766]    0.592 [0.584, 0.618]     81
reversed  bx          0.341 [0.328, 0.369]    0.327 [0.322, 0.330]    141
          sort        0.600 [0.594, 0.765]    0.594 [0.591, 0.618]     80
wide      bx          0.150 [0.147, 0.189]    0.141 [0.140, 0.149]    320
          sort        0.338 [0.328, 0.381]    0.322 [0.320, 0.324]    142
fits      bx          0.406 [0.402, 0.460]    0.403 [0.400, 0.458]    118
          sort        1.403 [1.385, 1.522]    1.396 [1.383, 1.506]     34
passes    bx          0.596 [0.586, 0.642]    0.571 [0.563, 0.579]     80
          sort        1.302 [1.289, 1.340]    1.286 [1.284, 1.299]     37

Linux ARM64           wall                    CPU                    MiB/s
text      bx          0.284 [0.280, 0.291]    0.284 [0.280, 0.291]    169
          one thread  0.426 [0.421, 0.438]    0.426 [0.421, 0.438]    113
          default     0.426 [0.421, 0.446]    0.426 [0.421, 0.446]    113
long text bx          0.310 [0.304, 0.317]    0.310 [0.304, 0.317]    155
          one thread  0.322 [0.317, 0.353]    0.321 [0.317, 0.353]    149
          default     0.319 [0.313, 0.332]    0.319 [0.313, 0.331]    150
integer   bx          0.301 [0.297, 0.320]    0.301 [0.297, 0.320]    159
          one thread  0.582 [0.573, 0.590]    0.582 [0.573, 0.590]     82
          default     0.585 [0.582, 0.594]    0.585 [0.582, 0.594]     82
two keys  bx          0.475 [0.464, 0.547]    0.474 [0.464, 0.547]    101
          one thread  0.983 [0.974, 1.003]    0.983 [0.974, 1.003]     49
          default     0.997 [0.991, 1.017]    0.997 [0.990, 1.017]     48
sorted    bx          0.229 [0.222, 0.232]    0.229 [0.222, 0.232]    210
          one thread  0.506 [0.496, 0.612]    0.506 [0.495, 0.600]     95
          default     0.501 [0.484, 0.557]    0.501 [0.484, 0.557]     96
reversed  bx          0.332 [0.328, 0.344]    0.332 [0.328, 0.343]    144
          one thread  0.548 [0.544, 0.573]    0.548 [0.544, 0.573]     88
          default     0.559 [0.550, 0.575]    0.559 [0.550, 0.575]     86
wide      bx          0.152 [0.151, 0.160]    0.152 [0.151, 0.160]    315
          one thread  0.281 [0.270, 0.285]    0.281 [0.270, 0.285]    171
          default     0.277 [0.270, 0.294]    0.277 [0.270, 0.294]    173
fits      bx          0.397 [0.386, 0.501]    0.397 [0.386, 0.500]    121
          one thread  0.887 [0.858, 0.961]    0.886 [0.858, 0.961]     54
          default     0.290 [0.282, 0.607]    1.376 [1.293, 3.095]    165
passes    bx          0.603 [0.582, 0.613]    0.603 [0.582, 0.613]     80
          one thread  1.140 [1.123, 1.166]    1.140 [1.123, 1.166]     42
          default     1.179 [1.171, 1.304]    1.179 [1.171, 1.304]     41
```

</details>

**Memory as input grows.** Peak RSS of `bx sort` with two keys, highest of three
runs, in MiB:

| `--memory` | Host | 2× input | 5× | 10× | 20× |
| --- | --- | ---: | ---: | ---: | ---: |
| 1M | macOS / Linux | 2.69 / 2.41 | 2.69 / 2.41 | 2.69 / 2.41 | 2.69 / 2.41 |
| 4M | macOS / Linux | 5.70 / 5.44 | 5.70 / 5.43 | 5.70 / 5.45 | 5.70 / 5.42 |
| 16M | macOS / Linux | 17.70 / 17.45 | 17.70 / 17.48 | 17.70 / 17.46 | 17.70 / 17.43 |

It stays flat, at the limit plus at most 1.7 MiB.

## Older commands against `629875e`

Identical output in 13,295 random runs of the eight older commands on small
inputs, including usage errors, with the same diagnostics and exit codes. **None
of their 1,724 `filter` runs got past a usage error**, so I compared 6,000 more
that all did (seeds 101 and 102), on tables with integers up to 2^64−1, decimals,
missing values and bad numbers. None differed: 4,967 exited 0, of which 2,898 kept
rows and 1,829 kept only some, and 1,033 exited 3, of which 388 for an invalid
number. The timed runs below also matched.

Median ms; per-round wall ratios, 15 rounds on the 48 MiB file. "Copy" is a
second build of the old revision, without its lowest and highest ratio.

| Scan | macOS, old → new | New / old | Copy / old | Linux, old → new | New / old | Copy / old |
| --- | --- | --- | --- | --- | --- | --- |
| inspect | 14.5 → 14.8 | 1.015 | 0.951–1.020 | 19.0 → 18.9 | 0.997 | 0.987–1.010 |
| stats | 67.2 → 67.4 | 1.004 | 0.965–1.059 | 98.3 → 97.2 | 0.990 | 0.992–1.018 |
| filter | 123.0 → 123.0 | 1.001 | 0.979–1.006 | 97.9 → 97.8 | 0.999 | 0.981–1.029 |
| head, all rows | 2,999.4 → 2,986.7 | 0.995 | 0.783–1.039 | 194.7 → 194.2 | 0.999 | 0.983–1.034 |

No scan is slower beyond noise. **Startup on macOS is slightly slower:**
`--version` takes 1.6% (0.05 ms) more wall time, and CPU time rose by 2.5% for
`--version` and 1.8% for `head` (0.04 and 0.02 ms). On Linux no difference was
found. 300 rounds, median ratio with a bootstrap 95% interval:

| Startup | New / old, wall | New / old, CPU | Copy / old, wall | Copy / old, CPU |
| --- | --- | --- | --- | --- |
| macOS, `--version` | 1.016 [1.012, 1.023] | 1.025 [1.021, 1.029] | 1.005 [1.000, 1.009] | 1.000 [0.995, 1.004] |
| macOS, `head -n 10` | 1.011 [1.003, 1.018] | 1.018 [1.012, 1.024] | 1.002 [0.995, 1.010] | 1.001 [0.995, 1.009] |
| Linux, `--version` | 1.003 [0.997, 1.011] | 1.008 [1.000, 1.016] | 1.002 [0.993, 1.010] | 1.004 [0.992, 1.012] |
| Linux, `head -n 10` | 1.002 [0.994, 1.011] | 1.000 [0.992, 1.016] | 1.007 [1.000, 1.014] | 1.002 [0.992, 1.011] |

By the rule, a slowdown in the wall time of `head` is not established. The cause
was not tested. The slowdown comes on top of the 0.02 ms accepted at the last
checkpoint.

## Acceptance checks for S3 and S4

"Suites" are `make test` with Apple Clang on macOS and with GCC and Clang on
Linux ARM64, and `make sanitize` with these and with Homebrew Clang. On emulated
x86-64 the same tests passed up to (c), with sanitizers too. "Reviews" are the
separate S3 and S4 reviews, which ran before this checkpoint and mostly on
macOS.

| Check | Verdict | Evidence and scope |
| --- | --- | --- |
| Content (G03) | holds | Suites: 1,203 sorts of 300 random tables against a Python model, and random tables through `bx`, with several keys, ties, missing values, headers, CRLF, NUL, empty input and no final LF, from files and pipes. The reviews used two further models. Outputs of 48 MiB equal those of both `sort` programs. |
| Limits | holds | Suites: 246 sorts with several passes, 204 that merged before the end of input. The same 48 MiB file gives one checksum at 1M, 12M and 256M. |
| Memory (G04) | holds | Flat from 2 to 20 times the limit, on both hosts, above. Rows near the longest length were checked for acceptance and refusal, not for RSS here. |
| Failure coverage (G08) | holds, by injection | Suites: each allocation, create, unlink, write, read and close failed in turn. Flush and seek cannot fail separately, as `pread` and `pwrite` use neither. Also through `bx`: allocations and the close of stdout. Real full disks were tried in S3 and S4 on Linux. No real I/O error or file system that fails on close was available. |
| Cleanup | holds, with the stated gap | Suites: 28 kills at chosen calls. Reviews and S3: random kills. The only file ever left was one empty one, from a kill between create and unlink, as ADR 015 says. |
| Memory safety | holds on ARM64 | Sanitizers above, leak detection on both systems, and the fuzz target that compares limits, on macOS and Linux. On emulated x86-64 fuzzing passed, and the sanitizers found nothing up to (c). Unmeasured on physical x86-64. |
| Unchanged paths | holds | Identical results, above. The check asks for results only; startup on macOS is slightly slower. |

G07: macOS ARM64 passes. Linux ARM64 passes with GCC and Clang. Linux x86-64 has
only emulated runs, which fail (c), and is unmeasured on physical hardware,
which a release needs.

## Does this change ADR 015?

**No.** The rule fixed before timing would have contradicted the ADR's cost
argument if `bx` had needed over 1.5× the CPU of one-thread `sort` in any case, or
peaked more than 4 MiB above the limit. The worst were 0.99×, in one of the series
with long keys, and 1.7 MiB. Temporary space, the memory outside the limit and the
kill gap are as documented.

The ADR quotes CPU ratios of the prototype. The product's cover more cases and
reach higher: 0.29–0.55 against the ADR's 0.32–0.40 for Apple sort, with seven of
nine cases above that range, and 0.45–0.66 against 0.56–0.74 for GNU sort, except
0.96–0.99 for long text. The decision does not rest on the difference. GNU sort's
lead with threads is a fact for a later decision on threads
([ADR 010](../decisions/010-explicit-parallelism.md)), not a reason to reopen this
one: no real workload is known to be limited by sorting.

## Open items outside this milestone

Both predate the milestone.

- **Only `bx sort` checks for a write error that appears when stdout is closed.**
  Some file systems report a lost write only then. The other commands flush, but do
  not check the close, so they could exit 0 there. Found by reading; no such file
  system was available to reproduce it.
- **`bx head` without `--gzip` is slow on macOS:** about 3.0 s for 48 MiB, against
  0.2 s on Linux. Since the first version it copies one character at a time with
  `getc`. That is a likely cause; it was not profiled.

## Process record

Minutes, from the coordinator's log. Waiting for the maintainer is not included,
except in S2.

| Stage | Implementing or drafting | Reviewing or checking | Total | Planned approvals | Maintainer decisions | Corrections or unblocking |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| S0 | not logged | – | – | 1 | 0 | 0 |
| S1 | 21 | 2 | 23 | 0 | 0 | 0 |
| S2 | 12 | – | 12 | 2 | 7 | 0 |
| S3 | 73 + 5 | 15 + 6 | 99 | 1 | 0 | 0 |
| S4 | 16 + 4 | 10 + 3 | 33 | 1 | 0 | 0 |
| S5 | 26 + 12 + 186 + 20 | 25 + 4 + 5 | 278 | 1 | 1 | 1 |
| **Total** | **375** | **70** | **445** | **6** | **8** | **1** |

- S0 had no worker, and the coordinator's time was not logged separately. Its
  approval covered S1.
- S1's check found two gaps: line length and the list of runs were not limited.
- S2 was drafted in under a minute. Its 12 minutes run from start to acceptance
  and so include waiting for the maintainer. Its approvals were for the study and
  draft, and for the ADR and starting S3. The seven decisions came in one answer.
- S3's approval covered the fixes, the merge and starting S4. Six choices beyond
  the ADR were accepted with it and are not counted as decisions. S4's approval
  covered the fixes, the merge and starting S5.
- The S3 review found one harmless contract mismatch and test gaps. The S4 review
  found a check that had no effect on macOS, closing a duplicate of stdout, which
  the coordinator had missed.
- About 140 of S5's 186 minutes were the hang in (e). The coordinator watched only
  for the finished handoff and did not notice; the maintainer asked why it took so
  long, which is counted as unblocking. Later runs had time limits and a stall
  alert. The approval covered the installs, the merge and closing. The decision was
  to fix the fuzz target within S5.

## Unmeasured

- **Physical x86-64: every check, and all speed.** Required before a release.
- Apple Clang fuzzing and leak detection, Apple Clang 14, upstream Clang 14 to 17
  on x86-64, a macOS 12 runtime, glibc 2.28 to 2.33, separate ARM64 Linux hardware.
- Timing of other combinations of key, order, row length and limit; more than two
  keys, decimal keys, files over 48 MiB, cold files, slow or network disks, output
  to a disk, compressed input, real data.

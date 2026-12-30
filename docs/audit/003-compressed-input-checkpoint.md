# Compressed input checkpoint

**Revision:** `eb4dd2bccc9b470dae79ab6b66ddc4c8fd4d4ee6`, except the runs of the
N01 fix. Where noted, compared with
`d656511f2b9182620383bf6659b20137e3358f80`, from before the milestone.
Assessed 2026-12-30 and 31 for [C5](../milestones/002-compressed-streams.md#c5--checkpoint).

**Recommendation: close the milestone.** The maintainer approved closing it on
2026-12-30, if the final review passed. It did. The acceptance checks for C3 and C4
hold where they were measured, with one exception: `bx` starts about 0.02 ms
slower on macOS, a cost that the maintainer accepted. No new product defect was
found. The only test failure that emulation does not explain (N01) is fixed, but
the fix has not been run against real zlib-ng.
Native x86-64 is unmeasured.

**The rule for reopening libdeflate and threads fired.** On B BGZF, `stats`
took 1.83× the wall time of the bgzip pipeline; ADR 014 had accepted 1.80×. I
recommend deferring them anyway, for [the reasons below](#does-this-change-adr-014).
The maintainer asked for the reasons and has not asked to reopen it, so both
stay deferred for now.

| When | Condition |
| --- | --- |
| Before a release | Run `make test`, `make sanitize` and `make fuzz` on a physical x86-64 host. |
| When next touched | Fix or document the known `error_line` defect (below). |

This is one run per cell by the session that wrote this report, not a release
certification.

## Platforms

Every cell used a fresh `git archive` export and default flags. Containers ran
unprivileged and without network after compilers and zlib headers had been
installed. No build printed a warning. Fuzzing is 10,000 runs of each of the
two targets with random seeds. A deliberate leak was reported in every
cell but the Apple Clang one, so its `sanitize` does not cover leaks. Homebrew
Clang needs `detect_leaks=1` on macOS.

**x86-64 was emulated** by Rosetta in Docker Desktop on the same Mac. That is
correctness evidence only, and weaker than the physical Intel host of
[H06](../research/002-tier1-matrix.md).

| Target | Compiler | libc / SDK | Make | zlib | test | sanitize | fuzz |
| --- | --- | --- | --- | --- | --- | --- | --- |
| macOS 27.0.1 ARM64 | Apple Clang 21.0.0 | SDK 27.0 | 3.81 | 1.2.12 | pass | pass | unmeasured |
| same, not Tier 1 | Homebrew Clang 22.1.8 | SDK 27.0 | 3.81 | 1.2.12 | not run | pass | pass |
| Linux ARM64 | GCC 14.2.0 | glibc 2.41 | 4.4.1 | 1.3.1 | pass | pass | n/a |
| Linux ARM64 | Clang 19.1.7 | glibc 2.41 | 4.4.1 | 1.3.1 | pass | pass | pass |
| Linux ARM64 | GCC 11.4.0 | glibc 2.35 | 4.3 | **1.2.11** | pass | pass | n/a |
| Linux ARM64 | Clang 16.0.6 | glibc 2.36 | 4.3 | 1.2.13 | pass | pass | pass |
| x86-64, emulated | GCC 13.3.0 | glibc 2.39 | 4.3 | 1.3 | **fail** (a) | **fail** (a) | n/a |
| x86-64, emulated | Clang 18.1.3 | glibc 2.39 | 4.3 | 1.3 | **fail** (a) | **fail** (a) | pass |
| x86-64, emulated | GCC 11.5.0 | glibc 2.34 | 4.3 | **1.2.11** | **fail** (a) | **fail** (a) | n/a |
| x86-64, emulated | Clang 22.1.8 | glibc 2.34 | 4.3 | **1.2.11** | **fail** (a) | **fail** (a) | pass (b) |
| x86-64, emulated | Clang 14.0.6 | glibc 2.39 | 4.3 | 1.3 | **fail** (a) | **fail** (a) | pass |
| x86-64, emulated | GCC 16.2.1 | glibc 2.44 | 4.4.1 | zlib-ng 2.3.3 | **fail** (N01) | not run | n/a |
| x86-64, emulated | Clang 23.1.8 | glibc 2.44 | 4.4.1 | zlib-ng 2.3.3 | **fail** (N01) | **fail** (N01) | pass (b) |
| x86-64, physical | GCC and Clang | – | – | – | unmeasured | unmeasured | unmeasured |

Header and runtime zlib versions were equal in every cell. zlib 1.2.11, the
minimum in [ADR 014](../decisions/014-compressed-input.md), is Ubuntu 22.04's
and Rocky Linux 9's package, with their patches.

**(a) Caused by emulation, not biox.** The last group of checks in the last
suite, `tests/cli_gzip.py`, closes stdin and expects a read error. Rosetta gives such
a process its own program file as descriptor 0, so `bx inspect <&-` counts the
bytes of `bx`. In the same container a C program without biox code found
descriptor 0 open on itself, `wc -c <&-` printed a size, and `bx` at `d656511`,
which has no gzip code, behaved the same. On native ARM64 all of them reported
a bad descriptor. Everything before that check passed. A scratch copy without
the closed-stdin case then passed the rest, plain and sanitized, with every
compiler above but Clang 14. That is extra evidence, not a pass.

**(b)** `llvm-symbolizer` crashes under Rosetta, which ended the first leak
control and fuzz run on Rocky Linux. Both worked with
`ASAN_OPTIONS=symbolize=0`, which changes only how reports are printed. The
Fedora Clang cell used it from the start.

On macOS, `make fuzz` with `detect_leaks=1` reports a leak in libFuzzer's own
memory thread, with no biox code in the trace. The documented command passes.

<details><summary>Images</summary>

- ARM64: Debian 13 (a local image with GCC 14, based on `debian:13`; it has no
  digest, so this cell cannot be reproduced exactly);
  `ubuntu:22.04@sha256:f8094bc50f643efc04935a4bc01e4050c7e117cfaefc6653c8215aa876f7762f`;
  Debian 12 from `golang:1.27.3-bookworm@sha256:972b4110ba0f47539a975c31e52c64765e1ff19f2d74469ae4a595c6676e80a5`
- x86-64: `ubuntu:24.04@sha256:541f4bc68ba6724c7bbf055e3f8e9fd1be134f690a5521a22e7904249ed82f09`;
  `rockylinux:9@sha256:03303863808e9cd79f0c58c833db3e5f9cde9f2abe16804a267b05dc54af86e4`;
  `fedora:45@sha256:a7d72ba2745b100a3351087472e5ee7b2450af7cf331e7673007e3817612839c`

</details>

## Findings

**N01 · Low · test only · fixed. `make test` failed with zlib-ng.** At `eb4dd2b`,
`tests/alloc.c` expected classic zlib's two allocations, 39,928 bytes.
zlib-ng, which Fedora 45 ships as its zlib, makes one of 42,112. The library
was not at fault: with the counts changed in a scratch copy, every later suite
of `make test` passed up to (a) with GCC, and the unchanged fuzz targets passed.
Of the later sanitized suites, only `tests/cli_gzip.py` was run, without (a).

`694b9780373af506f259acaabc32136a79256a84` fixes the test. It inflates the same
data directly to count zlib's allocations, and expects those plus the decoder's
own state. In scratch copies it still failed when an allocation bypassed the
decoder's hook, and passed when a wrapper merged zlib's two allocations into
one. **It has not been run against real zlib-ng.** At that commit, from fresh
exports and without warnings:

| Target | Compiler | zlib | test | sanitize | Leak control |
| --- | --- | --- | --- | --- | --- |
| macOS ARM64 | Apple Clang 21.0.0 | 1.2.12 | pass | pass | not reported |
| macOS ARM64 | Homebrew Clang 22.1.8 | 1.2.12 | not run | pass | reported |
| Linux ARM64 | GCC 14.2.0 | 1.3.1 | pass | pass | reported |
| Linux ARM64 | Clang 19.1.7 | 1.3.1 | pass | pass | reported |

No product code changed, so the matrix above and fuzzing were not repeated.

**Known, open, not fixed.** `bx_freq_read` and `bx_numeric_read` set
`error_line` when a read fails, although `biox.h` says it is zero for errors
that do not concern a row. It predates this milestone. `bx` does not print that
line for compressed input errors.
*Later note (2026-12-31): fixed after this assessment, outside the milestone.*

## Performance

Fixtures, commands, rounds and the rule were fixed before timing. Synthetic
data as in the [C1 study](../research/003-compressed-input.md): 128 MiB
decoded, zlib level 6. **A** is compressible (12 MB as gzip, 19 MB as BGZF).
**B** is less so (71 and 72 MB). **Tiny** is the first 16 MiB in 100-byte members.
Commands: `inspect`, `stats -c 3` (A) or `-c 2` (B), `select -c 1,3`.
SHA-256 of the output of all variants matched that for the plain table before
timing, on both hosts.

- **macOS:** Apple M1, 16 GB, Apple Clang 21, zlib 1.2.12, Apple gzip 487.0.1
  (not GNU), bgzip 1.25. Nine rounds. Load 2.8 to 4.2.
- **Linux ARM64:** Docker VM on the same Mac, GCC 14.2, zlib 1.3.1, GNU gzip
  1.13, bgzip 1.21. Seven rounds. Load in the VM 1.0 to 1.7.

One bgzip thread; both bgzips use libdeflate. Files were warm, output went to
`/dev/null` and startup is included. Order rotated after one warm-up round. No
build or container of this task was active. Two unrelated containers kept
restarting about once a minute.

**`bx --gzip` divided by the pipeline**, median of the per-round ratios, wall
time / total CPU time of all processes. Below 1 favors `bx --gzip`; above 1
favors the pipeline. `~` is within the noise of a repeated gzip pipeline.

| Input, command | macOS, gzip | macOS, bgzip | Linux, gzip | Linux, bgzip |
| --- | --- | --- | --- | --- |
| A gzip inspect | 1.14 / 0.77 | – | 0.33 / 0.28 | – |
| A gzip stats | 1.09 / 0.92 | – | 1.11 / 0.58 | – |
| A gzip select | 1.02 / 0.98 | – | 1.12 / 0.64 | – |
| B gzip inspect | 1.01~ / 0.90 | – | 0.56 / 0.52 | – |
| B gzip stats | 1.63 / 0.93 | – | 0.86 / 0.62 | – |
| B gzip select | 1.38 / 0.96 | – | 0.76 / 0.59 | – |
| A BGZF inspect | 1.12 / 0.80 | 1.01~ / 0.83 | 0.38 / 0.33 | 1.10 / 0.95 |
| A BGZF stats | 1.15 / 0.92 | 1.15 / 0.95 | 1.04 / 0.58 | 1.25 / 0.98 |
| A BGZF select | 1.03 / 0.98 | 1.03 / 0.99 | 1.18 / 0.66 | 1.18 / 0.98 |
| B BGZF inspect | 1.05 / 0.93 | 1.46 / 1.26 | 0.55 / 0.52 | 1.74 / 1.44 |
| B BGZF stats | 1.68 / 0.95 | 1.83 / 1.16 | 0.86 / 0.62 | 2.09 / 1.23 |
| B BGZF select | 1.38 / 0.97~ | 1.38 / 1.07 | 0.76 / 0.59 | 2.09 / 1.27 |
| A tiny inspect | 0.46 / 0.35 | – | 0.08 / 0.07 | – |
| A tiny stats | 0.77 / 0.49 | – | 0.12 / 0.10 | – |
| A tiny select | 1.31 / 0.81 | – | 0.13 / 0.12 | – |
| B tiny inspect | 0.74 / 0.49 | – | 0.61 / 0.53 | – |
| B tiny stats | 0.83 / 0.55 | – | 0.70 / 0.55 | – |
| B tiny select | 1.03 / 0.64 | – | 0.62 / 0.51 | – |

- **The pipeline often finishes first.** It decodes on a second core. On macOS
  it wins wall time in 13 of 18 cases, by up to 1.8×. On
  Linux, GNU gzip is slower and wins only the four compressible `stats` and
  `select` cases, but bgzip wins every BGZF case, by up to 2.1×.
- **Total CPU against gzip** is lower in every case: 2–23% on macOS and 34–72%
  on Linux, and up to 93% for tiny members. One macOS case is within noise.
- **Total CPU against bgzip** depends on the data. On A it is 1–17% lower. On B
  it is **7–26% higher on macOS and 23–44% higher on Linux**. For `stats` on
  macOS it is 16% higher, against 12% in the C1 study.
- **Memory:** `bx --gzip` peaks at 1.7–1.8 MiB on macOS and 1.5–1.8 on Linux. The pipeline needs two
  processes: 1.1–1.5 MiB for gzip, or 6.0 (macOS) and 2.0 (Linux) for bgzip,
  plus 1.3–1.8 for `bx`.

The repeated pipeline's median ratio was 0.97–1.02 in every case except Linux
tiny members (0.96–1.08), which also had outliers of several seconds.

<details><summary>Median [range] in ms, and MiB/s of decoded input</summary>

```text
macOS ARM64                  wall                 MiB/s    CPU
A gzip inspect  bx --gzip      63 [63, 64]         2016      63 [63, 63]
A gzip inspect  gzip | bx      56 [56, 60]         2294      81 [81, 83]
A gzip stats    bx --gzip     293 [293, 300]        436     292 [292, 299]
A gzip stats    gzip | bx     268 [267, 331]        477     319 [317, 358]
A gzip select   bx --gzip    1384 [1378, 1394]       92    1383 [1377, 1393]
A gzip select   gzip | bx    1357 [1354, 1364]       94    1409 [1405, 1423]
B gzip inspect  bx --gzip     303 [301, 311]        422     302 [300, 310]
B gzip inspect  gzip | bx     300 [297, 318]        427     333 [330, 394]
B gzip stats    bx --gzip     489 [487, 536]        262     488 [486, 516]
B gzip stats    gzip | bx     300 [299, 362]        427     524 [523, 626]
B gzip select   bx --gzip     948 [947, 952]        135     947 [946, 950]
B gzip select   gzip | bx     686 [684, 688]        187     991 [989, 996]
A BGZF inspect  bx --gzip      80 [79, 94]         1595      78 [78, 86]
A BGZF inspect  gzip | bx      72 [67, 73]         1787      99 [98, 101]
A BGZF inspect  bgzip | bx     79 [61, 79]         1623      94 [93, 95]
A BGZF stats    bx --gzip     309 [308, 324]        414     308 [307, 321]
A BGZF stats    gzip | bx     269 [268, 270]        476     334 [333, 336]
A BGZF stats    bgzip | bx    268 [267, 321]        478     325 [324, 404]
A BGZF select   bx --gzip    1401 [1396, 1473]       91    1399 [1395, 1450]
A BGZF select   gzip | bx    1357 [1354, 1375]       94    1424 [1420, 1445]
A BGZF select   bgzip | bx   1360 [1352, 1393]       94    1418 [1409, 1460]
B BGZF inspect  bx --gzip     304 [302, 306]        422     302 [301, 305]
B BGZF inspect  gzip | bx     290 [288, 293]        442     325 [323, 345]
B BGZF inspect  bgzip | bx    207 [195, 219]        617     241 [229, 285]
B BGZF stats    bx --gzip     490 [489, 492]        261     489 [488, 491]
B BGZF stats    gzip | bx     291 [290, 343]        440     515 [513, 616]
B BGZF stats    bgzip | bx    268 [262, 272]        478     423 [421, 444]
B BGZF select   bx --gzip     948 [946, 973]        135     947 [945, 965]
B BGZF select   gzip | bx     685 [684, 698]        187     978 [977, 1065]
B BGZF select   bgzip | bx    687 [684, 697]        186     888 [881, 899]
A tiny inspect  bx --gzip      59 [58, 60]          272      58 [57, 59]
A tiny inspect  gzip | bx     126 [124, 132]        127     168 [161, 186]
A tiny stats    bx --gzip      92 [91, 94]          175      91 [90, 93]
A tiny stats    gzip | bx     121 [116, 129]        132     186 [182, 210]
A tiny select   bx --gzip     226 [225, 231]         71     225 [225, 229]
A tiny select   gzip | bx     173 [172, 177]         92     276 [275, 283]
B tiny inspect  bx --gzip     239 [239, 243]         67     238 [238, 242]
B tiny inspect  gzip | bx     326 [322, 330]         49     483 [468, 487]
B tiny stats    bx --gzip     267 [266, 271]         60     266 [266, 270]
B tiny stats    gzip | bx     321 [320, 354]         50     490 [485, 564]
B tiny select   bx --gzip     326 [325, 329]         49     325 [324, 329]
B tiny select   gzip | bx     317 [315, 344]         51     512 [505, 562]

Linux ARM64                  wall                 MiB/s    CPU
A gzip inspect  bx --gzip     147 [144, 156]        874     146 [144, 156]
A gzip inspect  gzip | bx     449 [442, 462]        285     523 [516, 538]
A gzip stats    bx --gzip     492 [490, 499]        260     492 [490, 499]
A gzip stats    gzip | bx     441 [435, 499]        290     852 [843, 935]
A gzip select   bx --gzip     672 [667, 697]        191     671 [667, 696]
A gzip select   gzip | bx     599 [594, 635]        214    1043 [1035, 1137]
B gzip inspect  bx --gzip     560 [550, 572]        229     559 [550, 572]
B gzip inspect  gzip | bx    1005 [996, 1038]       127    1078 [1069, 1133]
B gzip stats    bx --gzip     877 [865, 949]        146     877 [865, 949]
B gzip stats    gzip | bx    1039 [1007, 1070]      123    1470 [1404, 1506]
B gzip select   bx --gzip     781 [774, 831]        164     781 [774, 831]
B gzip select   gzip | bx    1021 [1011, 1029]      125    1321 [1308, 1327]
A BGZF inspect  bx --gzip     182 [182, 183]        702     182 [181, 183]
A BGZF inspect  gzip | bx     486 [482, 521]        263     562 [557, 600]
A BGZF inspect  bgzip | bx    167 [143, 169]        767     193 [188, 198]
A BGZF stats    bx --gzip     528 [525, 532]        242     528 [525, 532]
A BGZF stats    gzip | bx     507 [496, 579]        253     913 [903, 1012]
A BGZF stats    bgzip | bx    424 [415, 450]        302     541 [526, 589]
A BGZF select   bx --gzip     711 [706, 741]        180     711 [705, 741]
A BGZF select   gzip | bx     608 [605, 611]        211    1089 [1082, 1094]
A BGZF select   bgzip | bx    603 [597, 622]        212     720 [711, 752]
B BGZF inspect  bx --gzip     570 [563, 612]        224     570 [563, 612]
B BGZF inspect  gzip | bx    1026 [1023, 1054]      125    1103 [1098, 1130]
B BGZF inspect  bgzip | bx    329 [324, 333]        389     396 [391, 401]
B BGZF stats    bx --gzip     890 [888, 954]        144     890 [888, 954]
B BGZF stats    gzip | bx    1046 [1027, 1085]      122    1459 [1426, 1528]
B BGZF stats    bgzip | bx    429 [423, 438]        298     731 [723, 741]
B BGZF select   bx --gzip     791 [784, 808]        162     791 [784, 807]
B BGZF select   gzip | bx    1037 [1028, 1070]      123    1339 [1326, 1408]
B BGZF select   bgzip | bx    378 [376, 440]        338     625 [620, 713]
A tiny inspect  bx --gzip      95 [93, 102]         168      95 [93, 102]
A tiny inspect  gzip | bx    1205 [1179, 1296]       13    1324 [1294, 1438]
A tiny stats    bx --gzip     137 [136, 146]        117     137 [136, 146]
A tiny stats    gzip | bx    1185 [1174, 1203]       14    1339 [1323, 1357]
A tiny select   bx --gzip     163 [157, 4093]        98     163 [157, 4059]
A tiny select   gzip | bx    1353 [1180, 2014]       12    1570 [1352, 2419]
B tiny inspect  bx --gzip     314 [312, 319]         51     313 [312, 319]
B tiny inspect  gzip | bx     511 [494, 621]         31     589 [569, 736]
B tiny stats    bx --gzip     372 [361, 638]         43     372 [361, 638]
B tiny stats    gzip | bx     536 [484, 636]         30     682 [594, 795]
B tiny select   bx --gzip     368 [350, 557]         44     368 [350, 556]
B tiny select   gzip | bx     651 [506, 692]         25     832 [611, 866]
```

</details>

**Memory as input grows.** Peak RSS of `bx` at 1, 16, 128 and 512 MiB decoded,
for plain, gzip and BGZF, with `inspect`, `stats`, `select` and `freq` (7 keys):
flat within 0.02 MiB in every row on both hosts. Compressed input adds 0.09–0.11
MiB on macOS and 0.12–0.18 on Linux.

**Live pipe.** The producer flushes, then keeps the pipe open. Time to the
first 10 lines, 20 tries, startup excluded:

| Lines flushed | `bx head --gzip`, macOS / Linux | `gzip -dc \| bx head`, macOS / Linux |
| --- | --- | --- |
| 20 | 0.84 / 1.08 ms | not within 3 s, 0 of 20 |
| 200,000 | 1.08 / 0.93 ms | 1.21 / 2.25 ms |

**Plain input against `d656511`.** Identical output. Median ms; the last two
columns are per-round ratios. "Copy" is a second build of the old revision, with
the lowest and highest ratios left out.

| Scan | macOS, old → new | New / old | Copy / old | Linux, old → new | New / old | Copy / old |
| --- | --- | --- | --- | --- | --- | --- |
| inspect, 128 MiB | 33.8 → 33.9 | 1.001 | 0.982–1.020 | 48.7 → 48.8 | 0.999 | 0.983–1.027 |
| stats, 128 MiB | 266.5 → 267.0 | 0.995 | 0.971–1.021 | 396.1 → 393.3 | 0.992 | 0.986–1.007 |
| freq, 128 MiB | 144.4 → 144.5 | 0.999 | 0.957–1.005 | 136.9 → 136.8 | 0.996 | 0.983–1.003 |
| head, all of 16 MiB | 988.3 → 979.3 | 0.996 | 0.973–1.023 | 67.2 → 66.6 | 0.994 | 0.988–1.024 |
| head, 10 lines | 2.2 → 2.2 | **1.022** | 0.954–1.021 | 0.3 → 0.3 | 1.095 | 0.868–1.242 |

Fifteen rounds on macOS, 11 on Linux. The four scans show no slowdown. The
10-line `head`, which is almost all startup, is above the band on macOS, so the
rule claims a slowdown. I repeated it for 300 rounds. That makes the band of the
plan, nearly the full range, too wide to decide anything (0.65–2.17), so I rely
on the median per-round ratio with a bootstrap 95% interval:

| 300 rounds, macOS | Wall, new / old | CPU, new / old | Wall, copy / old |
| --- | --- | --- | --- |
| `head -n 10` | 1.011 [1.006, 1.015] | 1.019 [1.016, 1.022] | 0.996 [0.992, 1.000] |
| `--version` | 1.006 [1.001, 1.010] | 1.015 [1.010, 1.016] | 0.997 [0.994, 1.001] |

**Startup is about 0.02 ms (1%) slower, distinguishable from noise.** Loading
zlib is a likely cause, not a tested one.

Peak RSS of plain `head` rose by about 0.11 MiB on Linux, from 1.21 to 1.32 MiB.
Other plain scans, and all on macOS, stayed within 0.02 MiB.

## Acceptance checks for C3 and C4

"Suites" are `make test` and `make sanitize`, with 2,285 gzip cases. They passed
on macOS and Linux ARM64. On emulated x86-64 with classic zlib, everything up to
the closed-stdin check (a) passed; the rest ran only in a scratch copy, and not
with Clang 14. With zlib-ng the suites stopped at N01. Later ones ran only
in scratch copies, and most of the sanitized ones not at all (N01). The C4 review ran before this checkpoint; only
a test and documentation changed since.

| Check | Verdict | Evidence and scope |
| --- | --- | --- |
| Content | holds | Suites; both fuzz targets; 18 large outputs identical per host. |
| Errors | holds | Suites: cuts at every byte, checksums, lengths, trailing bytes, marker, repeated errors. |
| Failure behavior | holds | `tests/cli_gzip.py` for all eight commands, with reports silent. The README states the limits. |
| Memory (G04) | holds | Flat RSS above; the same decoder allocations for 500,000 lines or 3,000 members. The C4 review confirmed that `bx` holds a whole 64 MiB line, as documented. |
| Failure coverage (G08) | holds with classic zlib | 3 decoder and 146 `bx --gzip` allocation failures, each read, sanitizers, fuzzing. The fixed test has not run with real zlib-ng. |
| Latency (G03) | holds | Table above, macOS and Linux ARM64. |
| Unchanged paths | **not met as written**, accepted | Results are identical, also in 17,695 random runs of the C4 review, and scans are not slower. Startup on macOS is about 0.02 ms (1%) slower, beyond noise. The maintainer accepted this cost on 2026-12-30. |

G07: macOS ARM64 and Linux ARM64 pass. Linux x86-64 is unmeasured natively.
Emulation does not explain N01: a physical host with zlib-ng would have met it.

## Does this change ADR 014?

**The rule fixed before timing fired.** It reads: "The ADR's reasons are
contradicted, and its deferrals should be reopened, if on macOS B BGZF the
in-process cost exceeds what the ADR accepted by more than noise".

| B BGZF, `bx --gzip` against | Accepted | macOS | Linux ARM64 |
| --- | ---: | ---: | ---: |
| bgzip, `stats` wall | 1.80× | **1.83×** | **2.09×** |
| bgzip, `inspect` CPU | 1.31× | 1.26× | **1.44×** |
| gzip, `stats` wall | 1.7× | 1.68× | 0.86× |

All nine macOS `stats` rounds were above 1.8 (1.805 to 1.882), and the excess of
1.6% is outside the noise band of 0.970 to 1.014. The rule covers macOS, where
the ADR's figures come from. On Linux the cost against bgzip is clearly higher:
up to 2.09× the wall time and 1.44× the CPU.

**Recommendation: keep libdeflate and threads deferred all the same.** This
sets the rule's consequence aside, so it is for the maintainer to decide. It
stands for now and can be reopened at any time.

- The macOS excess is small.
- The ADR's trigger is a real workload limited by decoding. This is synthetic
  data, and no such workload is known.
- `bgzip -dc | bx` is available to anyone who needs the speed.
- libdeflate would add a second dependency and decode path. In-process
  libdeflate and threads were not measured here, and never on Linux.

The Linux figures are the stronger argument against deferral. If BGZF on Linux
becomes a main workload, study libdeflate there first: it should save CPU as
well as time, while threads save only time.

## Process record

Minutes. Waiting for the maintainer is not included.

| Stage | Implementing or drafting | Reviewing or checking | Total | Planned approvals | Maintainer decisions | Corrections or unblocking |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| C0 | 3 | – | 3 | 1 | 0 | 0 |
| C1 | 17 | 3 | 20 | 1 | 0 | 0 |
| C2 | 5 | – | 5 | 1 | 0 | 0 |
| C3 | 19 + 7 | 10 + 25 | 61 | 2 | 3 | 0 |
| C4 | 86 | 22 | 108 | 1 | 1 | 0 |
| **C0–C4** | **137** | **60** | **197** | **6** | **4** | **0** |
| C5 | 95 + 12 | 10 + 9 | 126 | 1 | 2 | 0 |
| **All** | **244** | **79** | **323** | **7** | **6** | **0** |

- C1's approval followed one round of maintainer questions. Its check includes
  one coordinator correction. C2 was drafted in under a minute; the rest was
  acceptance.
- C3's approvals were for the follow-up and the merge, which also started C4.
  C4's merge approval also started C5.
- C5's approval covered the corrections, their review, the merge and closing. The
  decisions were to accept the startup cost and not to rerun Fedora. The
  coordinator's own checks and closing edits in C3–C5 were not timed.
- C5's first review asked for changes to this report, not to `bx`.
- Two earlier reviews found test gaps, not wrong behavior: C3's first the held output
  gap, its second the limit on a plain member after a BGZF block.

## Unmeasured

- Physical x86-64: every check, and all speed. A closed stdin on x86-64.
- The fixed N01 test with real zlib-ng. zlib-ng on ARM64 or without emulation,
  and its speed.
- Apple Clang fuzzing and leak detection, Apple Clang 14, a macOS 12 runtime.
- glibc 2.28 with this code (H06 covered the earlier code; the oldest here is
  2.34), and separate ARM64 Linux hardware.
- Cold files, real data, other compression levels, compressed `freq`, `filter`,
  `schema` and `validate` speed, and more than one bgzip thread.

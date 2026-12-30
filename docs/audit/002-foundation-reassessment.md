# Foundation reassessment after hardening

**Revision:** `a74a6958ca62f10085ef4a52065922a8681adfa8`, compared with the
audited `c92a6bb7293eeb11a648606599f844abd6af957a`. Assessed 2026-12-30 for the
[checkpoint](../milestones/001-foundation-hardening.md#checkpoint).

**Recommendation: expand features, with the conditions below.** Seven of the
eight [audit](001-foundation.md) findings are closed and F06 is partly closed.
No Critical, High or Medium defect was found, and no slowdown was
distinguishable from noise. This is not a release certification.

## Conditions

| When | Condition |
| --- | --- |
| Before the next feature | Document the low-digit change in ADR 012 (N01). Test the two uncovered allocation paths (N02). |
| With each feature | Fail its new allocations in tests (G08). Rerun the affected Tier 1 cells, since the H06 matrix covers only this code. |
| Before a release | Decide on continuous testing. Verify or withdraw the unmeasured Apple floors. Approve performance budgets if any are to be gates. |

## Method

A fresh reviewer session, which had not written the code, assessed a clean
detached worktree. It received the requirements and both revisions, but not
the coordinator's suspicions. It reported without fixing anything. The
coordinator then replayed one main audit example for each of F01–F05, F07
and F08 on both revisions, both new findings, and measured performance. All
builds used separate `git archive` exports.

Host: Apple M1, macOS 27.0.1, Apple Clang 21.0.0, Make 3.81. Homebrew Clang
22.1.8 for fuzzing and leak detection.

| Check at the target | Result |
| --- | --- |
| `make test`, `make sanitize` | pass, no warnings or sanitizer reports |
| `make fuzz` with Homebrew Clang | 10,000 runs pass, seed 2741340876; a further 64,607 runs pass, seed 20261230 |
| `make sanitize` with Homebrew Clang and leak detection | pass; a deliberate leak was reported |
| 6,000 random CLI cases on both revisions | 386 differences, all explained by F01 or F04 |
| 21 fixes or checks removed one at a time, then `make test` | 18 caught, 3 missed (N02) |

## Audit findings

| ID | Verdict | Old → new behavior |
| --- | --- | --- |
| F01 projection | closed | The example's two keys merged → stay distinct. Random tables matched an independent model. |
| F02 rounding | closed | Downward mode read `1e400` as `DBL_MAX` → `BX_FENV`, results unchanged. No reads before rejection. |
| F03 pipelines | closed as scoped | Statuses remain `0 3 0` by design. The README recipe kept the old report on failure and signals. |
| F04 selectors | closed | Header `18446744073709551616x` was rejected → works in all five commands that select columns. |
| F05 accuracy | closed as scoped | The cancellation example still sums to 0. Documentation now qualifies the claim. |
| F06 verification | **partly closed** | H05 and H06 criteria are met. N02, continuous testing and some platforms remain. |
| F07 diagnostics | closed | `error_column` stayed 10 after a later width error → 0. |
| F08 usage errors | closed | `select -c 1, missing-file` exited 4 → 2. `inspect --bad --json` printed text → JSON. |

## Goals

| Goal | Result | Scope |
| --- | --- | --- |
| G01 Embed | pass | README example against the header and archive only |
| G02 Retain results | pass | Tests, sanitizers, leak check and injected failures |
| G03 Stream semantics | pass | Tests, fuzzing, projection model, file and pipe input, early `head` |
| G04 Memory | pass | Flat from 10,000 to 1,000,000 rows at 100 keys, 1.67–1.72 MiB |
| G05 Numerical fidelity | pass | Integer boundaries; sample variance within 1.8e-15 of Python at offsets 0, 1e9 and 1e15 |
| G06 Interfaces | pass | Help, discovery, JSON, statuses and bytes; see N01 |
| G07 Portable builds | pass | macOS tested here. Linux inherited from the [H06 matrix](../research/002-tier1-matrix.md): only documentation changed since. Apple floors unmeasured. |
| G08 Failure coverage (proposed) | **fail** | Project tests reach 11 of 13 allocation sites. Separate probes of the other two passed. |
| G09 Performance (proposed) | measured, no gate | Below |

G10 was out of scope.

## New findings

**N01 · Low · introduced. Some `stats` results differ in their last digits.**
`-ffp-model=strict` (`Makefile`) also stops Clang from combining multiply and
add. ADR 012 does not mention it. On macOS ARM64:

```sh
printf '0.1\n0.7\n1.3\n' | ./bx stats --json
```

Variance was `0.23999999999999996`, now `0.23999999999999994`. Accuracy is
equivalent, so this is not a wrong result, but byte comparisons with saved
output can fail. GCC 14 on Linux ARM64 gave the same value at both revisions
for this input. Clang on Linux ARM64 was not checked.
**Action:** add a sentence to the ADR 012 migration section.

**N02 · Low · test gap. Two allocation paths can lose their checks unnoticed.**
No test makes allocation fail in `bx_parse_f64` (`src/numeric.c:73`) or
`cli_columns_parse` (`src/cli_table.c:18`). Removing the `!locale` check in
`bx_parse_f64` still passes `make test`. The current code is correct. That
check predates hardening; `cli_columns_parse` is new.
**Action:** cover both paths in the allocation tests.

## Performance

This also supplies the comparison H02a required before integration, which was
not recorded then. One million rows, warm files, whole `bx` process, output
discarded. Twelve rounds alternated the old build, an identical copy of it
and the new build. Outputs matched byte for byte before timing.

**macOS ARM64**, Apple Clang 21:

| Scan | Median ms, old → new | New vs old, % [range] | Old vs its copy, % [range] | Peak MiB, old → new |
| --- | ---: | ---: | ---: | ---: |
| stats | 58.1 → 57.1 | -2.1 [-3.6, +16.1] | -0.4 [-15.3, +12.1] | 1.64 → 1.66 |
| groups64 | 88.2 → 87.6 | -1.0 [-1.7, +6.4] | +0.0 [-1.7, +2.4] | 1.69 → 1.70 |
| groups200k | 527.1 → 526.8 | -0.1 [-3.6, +1.5] | -0.3 [-2.4, +1.6] | 54.44 → 54.45 |
| schema | 68.7 → 69.5 | +1.0 [-0.2, +2.4] | +0.1 [-1.0, +7.9] | 1.64 → 1.66 |
| filter | 123.1 → 123.4 | +0.3 [-0.9, +3.2] | +0.2 [-0.5, +4.7] | 1.69 → 1.70 |
| select | 269.8 → 271.0 | +0.5 [-7.5, +9.8] | -0.1 [-3.3, +2.7] | 1.69 → 1.70 |
| freq | 31.3 → 31.3 | +0.4 [-2.7, +1.2] | -0.4 [-3.7, +0.8] | 1.67 → 1.69 |

**Linux ARM64**, GCC 14.2.0, glibc 2.41, Docker Desktop VM on the same Mac:

| Scan | Median ms, old → new | New vs old, % [range] | Old vs its copy, % [range] | Peak MiB, old → new |
| --- | ---: | ---: | ---: | ---: |
| stats | 90.3 → 89.4 | -0.9 [-2.1, +0.4] | -0.1 [-0.9, +23.4] | 1.33 → 1.39 |
| groups64 | 116.9 → 116.2 | -0.6 [-3.1, +17.6] | -0.4 [-2.8, +0.3] | 1.31 → 1.39 |
| groups200k | 452.5 → 455.7 | +0.8 [-1.0, +3.3] | +0.4 [-1.7, +10.7] | 45.65 → 45.15 |
| schema | 94.2 → 95.6 | +1.1 [+0.8, +19.6] | -0.0 [-1.6, +5.0] | 1.39 → 1.33 |
| filter | 129.9 → 130.6 | +0.6 [-1.7, +2.8] | +0.2 [-2.5, +2.3] | 1.39 → 1.39 |
| select | 101.7 → 102.5 | +0.9 [-0.1, +1.2] | +0.1 [-0.6, +3.9] | 1.13 → 1.14 |
| freq | 27.6 → 27.8 | +0.6 [-1.5, +5.9] | +0.3 [-2.0, +2.3] | 1.38 → 1.39 |

Every median change is within the range seen between the old build and its
own copy. Changes of about 1%, such as Linux `schema`, cannot be ruled out.
Linux memory is one separate run per scan. Linux x86-64, cold files and
Clang on Linux are unmeasured.

Rows are `key<TAB>v` with 8-digit keys and values 1.25 or 3.25. `groups200k`
has 200,000 keys; the others have 64. `filter` uses `v >= 2`, `select` uses
columns 2,1, and `stats`, `freq` and `schema` read the header.

<details><summary>Individual samples, ms</summary>

```text
macOS ARM64
stats      old  58.9 58.1 57.4 58.1 57.5 58.1 58.1 58.2 58.7 57.7 58.9 68.3
stats      copy 58.7 58.6 59.2 65.1 57.2 58.0 57.0 58.0 58.1 58.4 58.2 57.8
stats      new  57.1 57.0 57.6 58.9 56.3 56.5 56.7 56.9 57.2 57.5 56.8 79.3
groups64   old  89.6 87.7 88.7 88.0 87.0 87.1 88.3 88.8 88.8 87.7 87.9 88.3
groups64   copy 89.0 87.6 88.3 88.4 86.6 87.7 87.9 87.4 88.9 87.8 89.4 90.4
groups64   new  88.2 93.3 87.2 86.8 88.4 89.7 87.7 87.5 87.4 87.5 86.9 88.2
groups200k old  542.6 526.8 529.7 527.3 522.8 528.5 527.0 525.3 537.8 523.9 524.8 528.4
groups200k copy 529.4 529.3 525.6 535.6 522.8 522.8 534.9 522.4 526.4 527.2 524.0 523.4
groups200k new  523.2 524.0 537.9 533.1 521.3 528.0 525.1 525.6 530.0 523.0 528.7 532.0
schema     old  68.5 69.2 69.3 69.2 68.7 68.3 69.1 68.4 68.4 68.8 68.7 69.0
schema     copy 68.5 68.7 68.7 69.3 69.0 68.4 74.6 68.4 68.5 68.1 69.1 69.2
schema     new  70.2 69.6 70.0 69.4 69.3 69.5 69.0 69.2 69.3 69.1 69.6 69.8
filter     old  123.1 122.7 124.3 122.9 123.0 123.5 122.8 123.1 123.6 122.8 123.7 122.8
filter     copy 123.0 124.8 125.5 123.2 122.3 123.5 123.7 123.8 123.7 128.7 123.1 122.7
filter     new  123.4 122.7 123.2 123.9 123.0 123.4 123.8 123.5 124.2 126.7 123.0 123.3
select     old  269.5 269.8 269.1 273.4 270.2 272.7 297.9 269.7 269.3 270.4 269.1 269.5
select     copy 271.2 270.0 276.3 270.1 271.4 271.1 288.0 268.9 269.4 269.6 270.3 268.3
select     new  271.0 271.0 270.2 300.3 271.5 273.1 275.6 271.4 270.8 270.3 270.5 270.7
freq       old  31.8 30.7 30.9 31.3 31.3 31.2 32.1 31.0 31.3 31.0 31.3 31.3
freq       copy 31.1 31.0 30.9 31.1 30.9 31.1 30.9 31.2 31.3 31.2 31.0 30.9
freq       new  31.3 31.1 31.0 31.3 31.1 31.4 31.3 31.2 31.6 31.2 31.5 31.3
Linux ARM64
stats      old  90.4 90.0 90.8 90.4 90.2 90.5 90.1 90.2 90.9 90.4 89.2 90.2
stats      copy 90.3 90.8 90.3 90.4 90.1 90.3 111.2 90.3 90.1 90.2 92.2 89.9
stats      new  89.4 89.5 90.0 89.6 89.3 89.7 89.3 90.0 89.0 89.2 89.5 89.4
groups64   old  120.0 116.9 117.3 116.5 116.7 116.6 116.5 117.0 116.8 117.6 118.1 116.6
groups64   copy 116.6 116.5 116.7 116.3 116.8 116.7 116.4 116.3 117.1 116.7 116.7 116.2
groups64   new  116.3 116.6 116.4 116.0 116.8 116.2 116.8 116.0 115.9 115.8 116.0 137.1
groups200k old  456.1 455.6 453.6 450.0 449.6 452.1 455.2 450.2 451.8 452.9 456.2 450.8
groups200k copy 457.5 504.4 486.8 479.7 453.2 450.1 451.9 452.0 453.8 455.0 448.6 451.0
groups200k new  464.3 456.2 465.6 463.0 454.8 457.7 455.2 465.0 451.1 453.5 451.6 453.0
schema     old  94.5 94.6 96.1 94.1 94.8 93.8 94.0 94.3 93.3 93.6 94.0 95.0
schema     copy 99.2 93.5 94.5 94.6 93.6 94.7 93.9 93.7 94.5 94.3 94.1 94.2
schema     new  95.5 95.4 97.2 112.5 95.8 95.3 95.4 95.4 96.0 94.3 95.9 95.8
filter     old  129.8 132.4 131.2 130.8 129.1 131.0 131.0 129.9 129.7 130.0 129.5 128.2
filter     copy 129.7 129.1 131.2 130.3 131.7 128.2 133.4 130.0 131.6 130.7 129.8 131.1
filter     new  130.9 130.2 130.9 129.7 129.9 134.6 130.8 130.2 130.8 130.8 130.4 128.9
select     old  101.7 101.6 101.6 101.7 101.5 102.9 101.8 101.7 101.4 101.8 102.4 101.9
select     copy 104.9 102.1 101.2 101.9 102.4 102.3 101.4 101.3 105.4 102.2 102.3 101.6
select     new  102.3 102.7 102.3 102.6 102.3 103.8 102.3 102.8 102.7 102.7 102.3 102.3
freq       old  27.5 27.6 27.6 27.5 27.6 27.4 27.4 27.9 27.7 27.7 27.7 27.9
freq       copy 27.8 27.8 27.8 27.4 27.4 27.3 27.4 27.3 28.3 27.7 27.9 28.2
freq       new  27.5 28.5 27.8 27.8 27.8 27.5 27.9 27.5 27.4 27.6 28.3 29.5
```

</details>

## H01 pilot

| Question | Evidence |
| --- | --- |
| Missed defects | None found in H01, including by the random comparison above. |
| Elapsed time | Unmeasured. Commits put the milestone and the H01 fix six minutes apart, which does not show effort. |
| Human intervention | Unmeasured; not recorded. |
| Coordination cost | Unmeasured for H01. This assessment took one reviewer session about 12 minutes, plus coordination. |

Separate review looks worthwhile: H02a, H02b, H04a, H04b and H06 each have a
later commit labeled as a review or follow-up. Keep the current process, and
record interventions and elapsed time for the next task before adding
automation.

## Deferred or unmeasured

- Apple Clang 14, a macOS 12 runtime, Apple Clang fuzzing and separate ARM64
  Linux hardware.
- The audit's advice to document what `bx_reader_next`, `bx_value_parse`,
  `bx_moments_summary`, `bx_inspect` and `bx_head` leave behind on failure.
  H03 did not adopt it and no deferral was recorded.
- LF as a library table delimiter: accepted, but projecting two fields then
  writes two rows. The CLI rejects it. Older than hardening and undocumented.
- Allocation failures inside libc, C++ and other bindings, and concurrent use.

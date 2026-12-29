# H06 — Tier 1 build and test matrix

Do the build and tests at `78d56cc14a7f166a480e95c34d06d1e87525a4fa` hold
on every Tier 1 target of [ADR 008](../decisions/008-platform-support.md)?
Which provisional floors survive? P09; G01, G07; audit F06. A failing suite
or any compiler warning fails a cell. Measured 2026-12-29.

## Method

One `git archive` of the revision, extracted afresh for every compiler and
target, so no cell reuses build products. Each cell runs `make CC=<cc> test`,
which includes the public-header consumer (G01), then `make CC=<cc> sanitize`
and, for Clang, `make CC=<cc> fuzz` (10,000 seeded runs, random seed).
Clang 15 on ARM64 ran only `test`. Default flags. Record exit status and count `warning:` lines.

Container cells ran unprivileged and without network. Base images, plus
their packaged compiler, sanitizer runtime, Make and Python:

- `debian:13@sha256:db311a288aef4e4e0a3c2c1de9a948150774c7a16ac449fc117c899faff8902c`
- `debian:12@sha256:b67460dbc208490b4a9bc304fbf64bdbba683ac535343686e2fe5639eeffd9e6`
- `rockylinux:8@sha256:bb506c7fb739275cb4af329f8ff21c558af43b4398bf1bb3d93ae417dac92732`
  with `gcc-toolset-11`
- `ubuntu:22.04@sha256:f8094bc50f643efc04935a4bc01e4050c7e117cfaefc6653c8215aa876f7762f`
  for Clang 15 only

Linux x86-64 is a physical Intel i7-12700 (kernel 7.3.6). Linux ARM64 is
Docker Desktop's VM on an Apple M1 (kernel 7.0.14-linuxkit): native ARM64
instructions, not separate hardware. No cell used emulation.

## Tier 1 results

| Target | Compiler | libc / SDK | Make | test | sanitize | fuzz |
| --- | --- | --- | --- | --- | --- | --- |
| Linux x86-64 | GCC 14.2.0 | glibc 2.41 | 4.4.1 | pass | pass | n/a |
| Linux x86-64 | Clang 19.1.7 | glibc 2.41 | 4.4.1 | pass | pass | pass |
| Linux x86-64, no container | GCC 16.2.1 | glibc 2.44 | 4.4.1 | pass | pass | n/a |
| Linux x86-64, no container | Clang 23.1.5 | glibc 2.44 | 4.4.1 | pass | pass | pass |
| Linux ARM64 | GCC 14.2.0 | glibc 2.41 | 4.4.1 | pass | pass | n/a |
| Linux ARM64 | Clang 19.1.7 | glibc 2.41 | 4.4.1 | pass | pass | pass |
| macOS 27.0.1 ARM64 | Apple Clang 21.0.0 | SDK 27.0 | 3.81 | pass | pass | unmeasured |

No warnings in these cells. GCC has no libFuzzer (n/a). Apple Clang was not
used to fuzz (the audit found its libFuzzer runtime missing); Homebrew Clang 22.1.8 passed `fuzz` on the same Mac, which is
not Apple Clang evidence.

**Leaks.** A deliberate leak was reported in every Linux container
configuration used for `sanitize` and on the x86-64 host, so a sanitizer pass there includes
leak detection. The first,
single-block control missed its leak with Clang 14 on x86-64. A second,
losing 100 blocks from another function, was reported there (99 of 100).
On macOS the single-block control was not reported: leaks are unmeasured.

## Provisional floors

| Candidate | Linux x86-64 | Linux ARM64 |
| --- | --- | --- |
| GCC 11 (11.2.1) with glibc 2.28, Make 4.2.1 | test, sanitize pass | test, sanitize pass |
| Clang 14 (14.0.6), glibc 2.36 | test, sanitize, fuzz pass | **test, sanitize fail** |
| Clang 15 (15.0.7), glibc 2.35 | unmeasured | **test fails**; others not run |
| Clang 16 (16.0.6), glibc 2.36 | unmeasured | test, sanitize, fuzz pass |

Make 3.81 passed on macOS. Apple Clang 14 and a macOS 12 runtime are
unmeasured: the Mac's binary has a minimum OS of 27.0.

**Clang 14 and 15 on ARM64.** Both warn that they override unsupported
rounding modes and floating-point exceptions
(`-Wunsupported-floating-point-opt`), so `-ffp-model=strict` does not take
effect. `tests/fenv.c:153` then aborts: under `FE_UPWARD`,
`1.0 + 0x1p-54 > 1.0` is false. This stops `make test`. Clang 14's `fuzz`
exits 0, but with the same warnings, so it is not a clean pass.

Run separately with Clang 14 on ARM64, the accuracy and both CLI suites
passed, as did a scratch copy of `tests/fenv.c` without that assertion.
The library's `BX_FENV` checks therefore worked in those tests. No wrong
result was seen, but the build lacks the floating-point semantics that the
Makefile requests. That is not evidence that such a build is safe.

## Conclusion

Each Tier 1 target passes with a current compiler, so G07's matrix has
evidence at this revision. This is one run per cell, not continuous coverage.
The GCC 11 and glibc 2.28 candidates hold on both Linux targets. Upstream
Clang 14 holds on x86-64 but not on ARM64.

**Recommendation, since adopted in ADR 008:** set the Linux ARM64 floor to Clang 16
in ADR 008 and keep 14 for x86-64. The alternative, weakening the check or
silencing the warning, would hide missing strict floating-point support.

Still open: continuous testing (no CI or hosting decision), Apple floors,
and separate ARM64 Linux hardware.

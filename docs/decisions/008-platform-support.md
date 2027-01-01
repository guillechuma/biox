# ADR 008 — Focus on three Tier 1 targets

**Status:** Accepted priorities. Minimum versions below are provisional
validation targets, not verified support claims. Upstream Clang on Linux
ARM64 raised from 14 to 16 after the [H06 matrix](../research/002-tier1-matrix.md).
[ADR 017](017-first-release.md) supersedes the macOS and Apple Clang minimums.

**Decision.** Prioritize the environments used to run pipelines and develop
on modern Macs. Tier 1 is the intended continuous test matrix: a known
regression there blocks release. Record absent coverage as unmeasured, not
passing. Tier 2 is best effort; do not let it delay Tier 1 work.

| Tier | Target | Compiler coverage sought |
| --- | --- | --- |
| 1 | Linux glibc, x86-64 | GCC and Clang |
| 1 | Linux glibc, ARM64 | GCC and Clang |
| 1 | macOS, ARM64 | Apple Clang |
| 2 | macOS x86-64, Linux musl on x86-64/ARM64, WSL2 x86-64 | As available |
| Future | Native Windows, WebAssembly | No current commitment |

32-bit native systems are initially out of scope. An observed build on a
Tier 2 system does not promote it to Tier 1.

**Build baseline.** Keep [C17](001-c17.md). Evaluate GCC 11+, upstream
Clang 14+ (16+ on Linux ARM64), Apple Clang 14+, glibc 2.28+, macOS 12+
and GNU Make 3.81+. On Linux ARM64, Clang 14 and 15 ignore the strict
floating-point mode the build requests, and `make test` fails.
These are independent lower-bound candidates, not a promise that every
combination exists. Check real compiler, SDK, libc and runtime combinations.
In particular, building on a newer host does not verify its oldest runtime.

Keep the default CPU path portable within each target. Do not require C23,
AVX2, AVX-512, native-only build flags, Docker or Python to run the library
or CLI. Python is a development dependency. Specialized paths need a tested
portable fallback and evidence of benefit. No dispatch mechanism is required
today. Check platform dependencies such as locale-specific decimal parsing;
do not infer musl compatibility from a glibc test.

**Why.** Supporting every platform equally would dilute testing resources;
optimizing only for the developer's host would miss common deployment
environments. Prefer source portability and minimal runtime dependencies.

**Revisit when** the G07 matrix has evidence at the proposed minimums,
downstream requirements change, or a new dependency changes the floor.

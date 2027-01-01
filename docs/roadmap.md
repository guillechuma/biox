# biox roadmap

## Foundation checkpoint

The static library and CLI currently cover byte streams, delimited tables, FASTQ,
typed comparisons, sorting, schema inference and single-pass aggregations. The
ten commands are `inspect`, `head`, `validate`, `select`, `schema`, `filter`,
`sort`, `freq`, `stats` (including grouped summaries) and `fastq stats`. See the
[command line](cli.md) and [library](library.md) guides for actual semantics and limitations. This is an
experimental foundation, not a stable ABI or a release assessment.

## Decision framework

Use the [principles](principles.md) to compare alternatives, the
[goals](goals.md) to specify evidence and the [research protocol](research/README.md)
to test uncertain claims. The [skill evaluations](../evals/README.md)
exercise these workflows separately from the code audit.

## Approved direction

The current 0.x series permits approved breaking changes. Migrate callers
before removing old paths. Stabilize during 1.0-beta and commit to documented
source, CLI and machine contracts at 1.0. ABI guarantees remain undecided.

Focus on glibc Linux x86-64 and ARM64 plus macOS ARM64. Establish correctness,
predictable memory and single-core performance before optional acceleration.
See the [scorecard](goals.md#performance-scorecard) for measurements to
calibrate after the audit, not pre-existing release thresholds.

## Current milestone

[FASTQ and FASTA](milestones/004-sequences.md) adds the first biological formats.
[ADR 018](decisions/018-sequences.md) settles the contract, following this
[study](research/005-sequences.md). FASTQ (Q2) is done. FASTA (Q3) is next.

## Closed milestones

The x86-64 run that the checkpoints below require before a release passed on
2027-01-01 at `fdddd98`, on a physical Intel Core i7-12700 (glibc 2.44, zlib 1.4):
`make test` and `make sanitize` with GCC 16.2.1 and Clang 23.1.5, and `make fuzz`
with Clang. Repeat it if library or CLI code changes before the release.

[Sorting with a memory limit](milestones/003-sorting.md) added `bx_sort` and
`bx sort`, following [ADR 015](decisions/015-external-sort.md) and this
[study](research/004-sorting.md). Its [checkpoint](audit/004-sorting-checkpoint.md)
requires a run on a physical x86-64 host before a release.

The [compressed input milestone](milestones/002-compressed-streams.md) added
streaming gzip and BGZF, following [ADR 014](decisions/014-compressed-input.md). Its
[checkpoint](audit/003-compressed-input-checkpoint.md) requires a run on a
physical x86-64 host before a release.

Foundation hardening is closed. The [independent audit](audit/001-foundation.md)
assessed `c92a6bb`; the [milestone](milestones/001-foundation-hardening.md) set
its scope; the [reassessment](audit/002-foundation-reassessment.md) lists the
conditions that still apply to new features and releases.

## Engineering phases

These phases can overlap; the milestone defines the immediate scope.

| Phase | Work | Evidence to move on |
| --- | --- | --- |
| Hardening | Address confirmed correctness, memory, I/O and numerical issues first. | Regression cases demonstrate each fix; relevant tests, sanitizers and fuzz runs pass. |
| API and architecture | Resolve approved ownership, diagnostic and module-boundary changes. | Public header, examples, glossary and behavior agree; compatibility impact recorded. |
| Performance | Establish repeatable baselines and profile representative data before optimization. | Before/after results include correctness, throughput and peak memory, including high cardinality and long rows. |
| Portability and distribution | Exercise the Tier 1 compiler matrix and verify provisional floors; plan CI and packaging. | Reproducible clean builds, tested embedding example, supported toolchains and platform dependencies documented. |
| Features | Choose the next user-driven capability after reviewing readiness. | Specify the library contract, resource bounds, CLI semantics and tests before implementation. |

Candidates for later work include format identification and metadata, and
language bindings. None requires a new framework by default. Keep biological format
support separate from general table and byte-stream semantics.

## Architecture decisions

- [001 — C17 baseline](decisions/001-c17.md)
- [002 — Library first](decisions/002-library-first.md)
- [003 — Memory ownership](decisions/003-memory-ownership.md)
- [004 — Streaming data](decisions/004-streaming-data.md)
- [005 — Concrete before generic](decisions/005-concrete-before-generic.md)
- [006 — Numerical stability](decisions/006-numerical-stability.md)
- [007 — Compatibility policy](decisions/007-compatibility-policy.md)
- [008 — Platform support](decisions/008-platform-support.md)
- [009 — Performance priorities](decisions/009-performance-priorities.md)
- [010 — Explicit parallelism](decisions/010-explicit-parallelism.md)
- [011 — Projection round trips](decisions/011-projection-round-trips.md)
- [012 — Floating-point environment](decisions/012-floating-point-environment.md)
- [013 — CLI usage precedence](decisions/013-cli-usage-precedence.md)
- [014 — Compressed input](decisions/014-compressed-input.md)
- [015 — External sort](decisions/015-external-sort.md)
- [016 — Same input and output file](decisions/016-same-input-output.md)
- [017 — Installation and platforms for the first release](decisions/017-first-release.md)
- [018 — FASTQ and FASTA](decisions/018-sequences.md)

New records should state the decision, alternatives, consequences and a
reason to revisit it. When a decision changes, link the superseding record
rather than silently rewriting its rationale.

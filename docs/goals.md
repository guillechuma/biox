# What success means for biox

A human, agent or C client should be able to reproduce the same analysis
without losing data, requiring a seekable input by accident, or guessing
what a failure means. These checks turn that outcome into review questions.
See [principles](principles.md) for trade-offs and [roadmap](roadmap.md) for
sequencing. No row below is a recorded pass or a release certification.

**Reading the scorecard.** Contract checks follow existing documented
behavior. Proposed checks need evidence or an agreed budget before they
become release gates. Commands are starting points, not proof of coverage.
For each assessment record revision, platform, exact fixture and command,
observed result, and **pass / fail / unmeasured** for the scoped claim.
A missing test or platform is unmeasured. Keep measurements in the audit
or a [research record](research/README.md), never as permanent promises here.

## Contract checks

| ID / outcome | Acceptance and how to check | When to recheck |
| --- | --- | --- |
| G01 Embed without the CLI | Build with `make`; compile the README consumer against only the public header, archive and system libraries. Compare its line count with `bx inspect --json` on empty, binary and unterminated input. No CLI linkage, library diagnostics or process exit. | API, packaging, new operations |
| G02 Retain results safely | `make test` and `make sanitize`: overwrite borrowed input, grow maps and free readers before checking retained keys. No changed results or sanitizer reports. Check each failure against its stated guarantee, not a universal rollback rule. | Allocation, ownership or cleanup changes |
| G03 Preserve stream semantics | `make test` and `make fuzz`: raw lines concatenate to exactly the input bytes independently of scratch size. Check CRLF, embedded NUL, trailing empty fields and no final LF. Selected field and split agree. Pipe and file results agree; `head` returns without waiting for producer EOF. | Reader, parser, projection changes |
| G04 Keep memory explainable | Verify retained state against the documented bound: inspection fixed scratch; row operations longest line and width; grouping distinct key bytes and group count plus row storage. Compare fixed-width repeated-key and all-unique workloads. Unexpected growth at fixed width and cardinality requires investigation; RSS alone is not proof of a leak. | Storage or algorithm changes |
| G05 Numerical fidelity | `make test`: compare exact integer ordering at signed/unsigned and 2^53 boundaries; check empty and singleton summaries. For the existing large-offset fixture compare sample variance/stddev with Python statistics at relative tolerance 1e-12. Verify merge partitions separately. Do not generalize this tolerance to every scale. | Parsing, floating-point, merge or compiler changes |
| G06 Reproducible interfaces | `make test`; compare `./bx --help` and `./bx commands --json` with working commands. Parse actual JSON and verify version, keys, ordering, status and stderr on success and malformed input. Byte transforms preserve documented bytes. | Flags, output, errors, commands |

## Verification and proposed gates

G07 sets the Tier 1 release policy; verification of its matrix is pending.
G08–G10 describe proposed checks, not approved numerical release thresholds.

| ID / outcome | Acceptance and measurement | Trigger |
| --- | --- | --- |
| G07 Portable builds | Use a fresh checkout per compiler: `make CC=cc test` with actual OS, architecture, compiler, libc/SDK and Make versions recorded. Exercise GCC and Clang on glibc Linux x86-64 and ARM64, and Apple Clang on macOS ARM64. No new warnings or failing tests. Tier 1 regressions block release; verify provisional floors separately per [ADR 008](decisions/008-platform-support.md). | Build, platform, dependency or release changes |
| G08 Failure coverage | For each changed allocation path, inject failure at each allocation point in an isolated test. Check status, documented output state, cleanup and safe reuse. No leaks, crashes or silently accepted partial results. Sanitizer success alone does not test allocation failure. | New allocating paths and hardening |
| G09 Performance without semantic loss | Start with `make bench` and `make bench-freq`. Record median wall time, spread, MiB/s and peak RSS where measured. Compare matching output on repeated, unique, wide and long-key data. For a decision, alternate baseline/candidate on the same host; defer if effect cannot be separated from noise or memory trade-off lacks approval. | Optimization claims and regressions |
| G10 Useful agent guidance | Run the [decision cases](../evals/README.md) in independent sessions. Require concrete evidence, a falsifier and respect for scope. Track task failures, not agreement with a preferred conclusion. Compare against a no-skills control before attributing an improvement. | Changes to skills, model or guidance |

## Compatibility checkpoints

Apply [ADR 007](decisions/007-compatibility-policy.md) alongside G01 and
G06. In 0.x, require approved migrations and updated callers, not a frozen
API. At beta, test representative downstream clients. From 1.0, replay
prior source consumers, CLI invocations and machine contracts as separate
compatibility checks across 1.x. Binary compatibility remains a separate
decision. A successful recompile is not an ABI test.

## Performance scorecard

Use the [priority order and classes](decisions/009-performance-priorities.md)
to choose the relevant metrics. Record **unmeasured** for missing evidence,
and **not applicable** with a reason where a metric has no meaning. These
are measurement definitions, not claims about existing benchmark coverage.

| Metric | Unit | Measurement and guardrail |
| --- | --- | --- |
| Sustained throughput | MiB/s | Input bytes / 2^20 / wall seconds. Separate warm and cold inputs; state whether startup and output are included. |
| Record throughput | records/s | Input records processed per wall second. Define a record, size distribution and filter selectivity. |
| Peak memory | MiB | Peak resident set size (RSS) for the stated process scope. Compare growth with row count at fixed width and cardinality. |
| Memory per distinct key | bytes/key | At fixed row count and key length, estimate incremental bytes divided by the increase in distinct keys. Label RSS estimates versus allocated bytes and show resize steps. |
| Allocation frequency | allocations/million rows | Count allocation and reallocation calls in a stated scope, normalize by rows processed and separate setup from steady state. |
| Startup latency | ms | Measure process launch through exit on a fixed minimal invocation such as `bx --version`; label it a startup proxy. |
| Time to first result | ms | From process launch to the first complete result visible to a pipe consumer. State producer pacing and buffering; distinguish reports that require EOF. |
| CPU efficiency | CPU seconds/GiB | Total user plus system CPU seconds across the measured work per GiB of input. Report wall time separately. |
| Binary footprint | MiB | Compare like-for-like artifacts with identical optimization, stripping and linkage. Report CLI and library separately. |
| Scaling efficiency | ratio, % | For future parallel paths, speedup = serial time / time at N workers; efficiency = speedup / N. Include merge cost, concurrent jobs and peak RSS. |

**Calibration plan.** Establish the reference host, toolchain and fixtures
after review. Start with `make bench` (warm 64 MiB input, 80-byte lines)
and `make bench-freq` (100,000 rows, repeated/unique/long/wide cases).
The latter checks ordered key/count pairs, not equivalent formatting, and
reports RSS for bx only. These scripts report medians, not a noise floor.
Capture individual samples for regression decisions. Add representative
pipe, numeric and grouped fixtures before extrapolating beyond these checks.

Follow the [research protocol](research/README.md): verify results first,
repeat the unchanged baseline, alternate candidate and baseline runs, and
report median and spread. Defer a speed claim if ordinary run-to-run
variation could explain it. Track resource costs alongside speed.

## Decisions awaiting evidence

- Verify minimum compiler, OS and libc combinations on the Tier 1 matrix.
- Select reference hosts and representative input sizes, then propose
  throughput targets, memory budgets and regression thresholds for approval.
- Decide whether to guarantee a stable ABI before promising binary support.
- Investigate SIMD or opt-in workers only after profiling the serial path.

No unverified platform claim, hard performance threshold or optimization
is authorized by this scorecard.

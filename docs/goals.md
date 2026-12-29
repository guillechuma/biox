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

## Evidence still needed / proposed gates

| ID / outcome | Proposed acceptance and measurement | Trigger |
| --- | --- | --- |
| G07 Portable builds | Fresh checkout per compiler: `make CC=cc test` with actual compiler identity recorded. Exercise Apple Clang on macOS and GCC/Clang on glibc Linux. No new warnings or failing tests. Record missing configurations separately; these are targets, not a tested matrix. | Build, platform, dependency or release changes |
| G08 Failure coverage | For each changed allocation path, inject failure at each allocation point in an isolated test. Check status, documented output state, cleanup and safe reuse. No leaks, crashes or silently accepted partial results. Sanitizer success alone does not test allocation failure. | New allocating paths and hardening |
| G09 Performance without semantic loss | Start with `make bench` and `make bench-freq`. Record median wall time, spread, MiB/s and peak RSS where measured. Compare matching output on repeated, unique, wide and long-key data. For a decision, alternate baseline/candidate on the same host; defer if effect cannot be separated from noise or memory trade-off lacks approval. | Optimization claims and regressions |
| G10 Useful agent guidance | Run the [decision cases](../evals/README.md) in independent sessions. Require concrete evidence, a falsifier and respect for scope. Track task failures, not agreement with a preferred conclusion. Compare against a no-skills control before attributing an improvement. | Changes to skills, model or guidance |

## Maintainer decisions still open

1. Which matters most on representative data: pipeline latency, sustained
   throughput, or peak memory under high cardinality? Pick a reference host
   and input sizes before setting a performance budget.
2. Which minimum compiler/libc versions must the project support? Verify
   the proposed matrix before promising support.
3. Which public API and JSON compatibility guarantees should become release
   gates? The current C API is experimental.

Until those decisions are made, preserve existing behavior and report
trade-offs. Do not invent a numeric speed target, memory ceiling or support
guarantee on the maintainer's behalf.

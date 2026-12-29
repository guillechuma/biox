# Independent foundation audit — session prompt

Perform a comprehensive engineering audit of this repository, biox. Act as a
senior C systems engineer, library designer, performance engineer and
independent code reviewer. Do not assume previous decisions are correct.
Be critical, pragmatic and evidence-driven.

**Audit only.** The sole tracked change should be the report at
`docs/audit/001-foundation.md`. Do not modify production code, existing tests,
build files, this prompt or other documentation. Normal ignored build outputs
are fine. Use a temporary directory outside the repository for diagnostic
programs, logs and synthetic inputs. Preserve existing work. Do not commit,
push or start remediation. If the report already exists, ask before replacing it.

## Project vision

biox aims to be a fast, general-purpose bioinformatics toolkit for data
analysis, manipulation and file operations, designed for humans, agents and
embedding into other programs. The library is the product. The CLI is its
first customer. Design references include SQLite, klib, HTSlib, Redis, Unix
coreutils, jq and SeqKit. Assess the current implementation, not hypothetical
features or parity with those projects.

## Engineering principles to evaluate

- Modern, disciplined, relatively boring C17. Minimal dependencies, portable
  public interfaces and straightforward embedding.
- Explicit ownership and lifetimes. Borrow for processing, own for retention.
- Stream data and bound resource use where practical.
- Small, concrete, composable primitives. Generalize only when justified by
  real uses. Prefer a functional core and imperative shell where useful.
- Deterministic behavior, precise domain vocabulary, reliable diagnostics
  and machine-readable interfaces.
- Correctness before optimization. Measure before claiming performance.

Use [principles](../principles.md) and [goals](../goals.md) as hypotheses
to check, not as findings or evidence of passing. Map relevant findings
to P/G IDs. Identify any inappropriate or unmeasurable criteria. Keep
unapproved targets separate from contract violations. The skill evaluations
are a distinct exercise; do not launch additional agent sessions for them.

Apply ADRs 007–010 at the current 0.x stage. Review the four compatibility
surfaces separately. Identify missing Tier 1 evidence without treating
provisional minimum versions as verified. Classify workloads before judging
memory and throughput. Use the [scorecard](../goals.md#performance-scorecard)
to distinguish measured costs from gaps; do not invent budgets or require
future SIMD, parallel execution or ABI guarantees for this checkpoint.

## First steps

1. Record the reviewed commit (`git rev-parse HEAD`), working-tree status,
   OS, architecture, toolchains and relevant flags. Distinguish any local
   changes from the baseline. Do not reset the working tree.
2. Inventory the tracked files. Read `AGENTS.md`, `README.md`, `docs/`
   including decisions, `include/`, `src/`, `tests/`, `bench/`, `Makefile`
   and the remaining project files. Understand the code before proposing
   changes. Compare implementation with stated contracts.
3. Run `make test`, `make sanitize`, `make fuzz`, `make bench` and
   `make bench-freq` where supported. See `AGENTS.md` for the alternative
   Clang invocation. Prefer a fresh build of the reviewed revision. Do not
   delete pre-existing work or install missing tools. Record commands,
   outcomes, skipped checks and reasons. A single platform does not establish
   portability; distinguish inspection from executed tests.
4. Use small independent reproductions or reference calculations where
   appropriate. Use synthetic data, not private datasets. Keep workloads
   comparable and describe limitations. Test failures are evidence to
   investigate, not permission to change the code.

## Audit dimensions

1. **Architecture:** module boundaries, responsibility, dependency direction,
   separation of library and CLI, cohesion, coupling, duplication, unnecessary
   or missing abstractions and long-term maintainability.
2. **Public API:** naming, signatures, argument order, ownership, lifetimes,
   initialization, cleanup, output guarantees on failure, encapsulation,
   future API/ABI evolution, embedding and language interoperability.
3. **C correctness and memory safety:** undefined behavior, overflow,
   truncation, allocation and reallocation failure, pointer validity,
   aliasing, alignment, cleanup, empty inputs, malformed input and boundaries.
4. **Performance:** complexity, allocation frequency, copies, repeated parsing,
   locality, peak memory, read-ahead, high cardinality and streaming behavior.
   Identify measured bottlenecks separately from plausible ones.
5. **Numerical correctness:** decimal parsing, locale, precision, missing
   values, sample and population semantics, overflow, underflow, cancellation,
   statistical stability and merging across partitions.
6. **Data modelling:** domain vocabulary, documentation versus code, inference,
   type promotion, comparisons, row and header semantics, composition and
   suitability for future data formats and operations.
7. **CLI and agents:** consistency, argument parsing, discoverability, help,
   JSON validity and schemas, diagnostics, exit codes, pipeline behavior,
   ordering and reproducibility.
8. **Testing:** unit and integration coverage, strength of assertions,
   property and differential tests, fuzzing, sanitizer coverage, failure
   injection, regression gaps and missing boundary cases.
9. **Portability and distribution:** C17 compliance, GCC and Clang, Linux and
   macOS, platform dependencies, build correctness, CI and packaging readiness.
10. **Engineering conventions:** readability, idioms, documentation quality,
    contributor experience and suitability for work by humans and agents.

## Report requirements

Save the report in `docs/audit/001-foundation.md`. Include:

- Executive summary and readiness assessment for the next development phase.
- Scope, revision, environment, commands, results and limitations.
- Current architecture and dependency diagram; strengths worth preserving.
- Findings prioritized as Critical, High, Medium, Low or Optional. Define
  severity by impact and likelihood. Do not fill categories artificially.
- For each finding: stable ID, category (confirmed defect, risk, design
  preference or speculative improvement), severity, file and line references,
  concrete evidence or reproduction, impact, recommended action, trade-offs,
  estimated effort and a verification or regression test.
- Performance and memory observations, public API review and testing gaps.
- Proposed architectural improvements, an incremental prioritized remediation
  plan with dependencies, and things explicitly **not** to change.

Do not invent problems or recommend complexity for its own sake. Explain
uncertainty. Mark unverified claims as such. Finish by presenting a concise
summary to the user and wait for approval before any implementation changes.

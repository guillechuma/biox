# Foundation hardening

Scope drawn from the [audit of c92a6bb](../audit/001-foundation.md).
Use the [workflow](../workflow.md) for individual assignments. This is a
plan, not a live ticket board or a release guarantee. Start with H01; stage
H02 research and H06 platform checks independently when resources allow.

## H01 — Projection round trips (F01)

Preserve selected field bytes and order when output is parsed again with
that delimiter. If projected content ends in CR and the input ending is LF,
write CRLF as the terminator. The final content byte can be a separator.
Otherwise preserve existing bytes, including the sole empty field at EOF
exception. Do not change raw line parsing, quoting or duplicate-name rules.

- Demonstrate the audit's two-key example before and after, through the C
  writer and the CLI pipeline. Assert exact bytes, not just counts.
- With CR delimiter, input `a\r\rb\n` and zero-based indices `[0, 1]`,
  require `a\r\r\n`, retaining the second empty field.
- Compare reparsed slices to the original selection across LF, CRLF, EOF,
  empty and binary fields, headers, reordered/repeated indices and small
  reader buffers. Include seeded fuzz coverage, sanitizers and `make test`.
- Document the narrow byte-contract change in the public API, examples,
  glossary and a numbered decision with migration guidance.

## H02 — Numeric contracts (F02, F05)

- **H02a:** Implement the approved [ADR 012](../decisions/012-floating-point-environment.md)
  following the [rounding study](../research/001-floating-point-environment.md).
  Add a standalone public consumer to the test suite covering all four modes,
  valid subnormals, overflow, preserved results and caller rounding, no I/O
  on environment rejection, and unaffected nonnumeric operations. Verify
  scalar, grouped, ungrouped, inference, schema, predicate and filter paths.
  Check both Tier 1 libc families and compare actual scan costs to the base
  before integration. Keep H02b and summation changes separate.
- **H02b:** Separately qualify low-bit accuracy claims. Compare well-conditioned
  partitions and the audit cancellation case against exact sums of the input
  doubles. Report absolute error near zero. Do not freeze an erroneous result
  as the expected answer or replace the summation algorithm without evidence.

## H03 — Selectors and diagnostics (F04, F07)

Classify the complete selector before range conversion. Test huge digit
prefixes with and without suffixes, zero, leading zeros and grammar-specific
restrictions in frequency, stats, grouping, projection and predicates. Keep
integer parser status precedence separate. In a separate change, specify
borrowed diagnostic lifetimes and verify failed name/index lookups followed
by success, width failure or EOF. Repeated terminal results must be stable.

## H04 — Pipeline and CLI reliability (F03, F08)

- **H04a — Pipeline reliability (F03):** Documentation and tests only.
  Show how to check every pipeline stage before publishing results. Exercise
  late failures, closed consumers and ordinary I/O errors separately. Keep
  streaming and library signal behavior.
- **H04b — CLI consistency (F08):** Compare help, discovery and actual
  commands for aliases, JSON placement, malformed lists and `--` filenames.
  Agree on any diagnostic or exit precedence changes before implementing them.

## H05 — Durable verification (F06)

Compile and run a standalone consumer against only the public header and
archive. Make allocation failures repeatable in test builds: replay the
grouped probe, then cover ranking and schema. Verify promised old results,
cleanup and successful retry at each injected failure. Ensure test assertions
are active. Seed long and boundary inputs, including 127/128-byte decimals.
Check that library writes report stream errors themselves: the CLI's final
flush check currently hides a `bx_write` that ignores them.
No product allocator API or new runtime dependency.

## H06 — Tier 1 evidence (F06)

Use clean isolated builds on glibc Linux x86-64 and ARM64 (real GCC and
Clang) and macOS ARM64 (Apple Clang). Record actual platform, compiler and
libc/SDK versions, suite and consumer results, and available sanitizer/fuzzer
coverage. Mark missing runners unmeasured, not passing. Verify provisional
floors separately. Agree on hosting and runner costs before enabling CI.

## Checkpoint

Independently reassess the integrated revision against the audit examples
and [project goals](../goals.md). Identify unresolved risks, missing evidence
and explicit deferrals before deciding whether to expand features. Evaluate
the H01 pilot for missed defects, human intervention, elapsed time and
coordination cost before adding more automation.

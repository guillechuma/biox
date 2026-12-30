# ADR 012 — Check rounding at numerical boundaries

**Status:** Accepted for 0.x. Extends [ADR 006](006-numerical-stability.md).
See [H02a measurements](../research/001-floating-point-environment.md).

**Decision.** Require binary64, gradual underflow, masked traps, stable
round-to-nearest (`FE_TONEAREST`) throughout each numerical call, and builds
without unsafe floating-point optimizations. Only rounding is checked at
runtime. Read the calling thread's mode; never set it or cache it between
calls. Operations can raise floating-point exception flags. Callers must
keep the environment stable, including during stream callbacks.

Append `BX_FENV` to `bx_status` for non-nearest or indeterminate rounding.
For otherwise valid calls, reject before rounding-dependent work. Preserve
results and accumulators on rejection. Do not treat this as bad input,
a range error, or evidence that a column is text.

- Check standalone decimal conversions (including f64 values, decimal
  literals and decimal inference), moment additions, merges and summaries.
  Delegating to another checked operation need not check twice.
- Check **once before I/O** in each numeric, grouped or schema scan and
  each numeric filter. A schema scan may encounter decimals even when its
  first field is text. An integer predicate can match decimal fields.
  Reject even on empty streams. Leave input, output (including headers)
  and fresh table state untouched; report no offending row or column
  (`error_line = 0`). Use private cores inside scans, not checked public
  entry points per row.
- Leave integer-only parsing, comparison of already parsed values,
  nonnumeric predicates/filters and byte operations independent of rounding.

**Alternatives.** A documented precondition alone leaves silent wrong results.
Finite saturation defeats finiteness checks; rejecting every libc `ERANGE`
loses valid subnormals. Setting and restoring the mode exposes a temporary
environment to callbacks and introduces restoration failures. Rechecking
inside loops can penalize every observation.

**Migration.** Existing enum values stay unchanged. Update exhaustive status
handlers and bindings. Embedders using directed rounding must arrange a
supported environment around these calls or handle `BX_FENV`. The CLI
reports an environment failure as exit 1, not a row, usage or variance
error. No new flags or report fields.

The required compiler flags can also change the last digits of `stats`
results, because Clang's `-ffp-model=strict` stops combining multiply and add.
On macOS ARM64 the variance of 0.1, 0.7 and 1.3 went from
`0.23999999999999996` to `0.23999999999999994`. Neither is more accurate in
general ([N01](../audit/002-foundation-reassessment.md#new-findings)). Compare
saved results with a tolerance, or regenerate them, rather than byte for byte.

**Revisit** if a supported platform cannot reliably report its mode, or
if a consumer requires directed rounding or stronger environment isolation.

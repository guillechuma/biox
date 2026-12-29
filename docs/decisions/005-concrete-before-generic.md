# ADR 005 — Prefer concrete primitives before generic frameworks

**Status:** Accepted

**Decision.** Start with typed structures and named operations. Extract
shared behavior when actual consumers demonstrate the same invariants.
Use pure transformations where practical and explicit mutation for reusable
storage, iteration and aggregation.

**Why.** A generic container framework, callback pipeline or extensive
macro system would impose type, lifetime and debugging costs before we know
the requirements. A specialized implementation is easier to inspect and
measure, but unchecked duplication can cause behavioral drift.

**Consequences.** `bx_map` maps byte keys to unsigned 64-bit values. That
supports counts, column positions and indices into typed accumulator arrays.
Grouped and ungrouped statistics share numeric field handling rather than
building two parsers. Keep type-specific error and ownership contracts
visible even when sharing implementation.

**Revisit when** multiple working implementations repeat a substantial
algorithm or a measured limitation warrants a common abstraction. Compare
the resulting caller code, memory costs and failure semantics first.

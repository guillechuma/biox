# ADR 007 — Stabilize documented contracts at 1.0

**Status:** Accepted. The current 0.x series is experimental.

**Decision.** Track four compatibility surfaces separately. Stability is a
release commitment, not an accidental consequence of publishing a header.

| Surface | What compatibility means | How to check it |
| --- | --- | --- |
| C API (source) | Documented calls, types, ownership, errors and behavior remain usable after recompilation. | Compile and run previous consumer fixtures against the new public header and library. |
| C ABI (binary) | Already compiled consumers remain usable without recompiling against new layouts, calling conventions or symbols. | Separate decision before promising binary compatibility. Static linking today does not establish this guarantee. |
| CLI | Documented commands, flags, defaults, stream behavior and exit codes retain their meanings. | Replay prior invocations, including failing commands and pipelines. |
| Machine interfaces | Versioned JSON reports, diagnostics and discovery retain documented fields, types and semantics. | Replay saved consumer expectations for each supported schema, including missing values and ordering. |

| Stage | Change policy |
| --- | --- |
| 0.x | Approved breaking changes allowed. Document the migration and update callers in the same change. |
| 1.0-beta | Stabilize the proposed public surface with downstream users. Require explicit review and migration instructions for remaining breaks. |
| 1.0 | Commit to the documented C source API, CLI and machine interfaces. Decide ABI scope separately; no implied guarantee. |
| 1.x | Preserve those commitments. Add compatible functionality; defer incompatible removal to the next major version. |
| 2.0 and later major transitions | Permit deliberate, documented breaks with migration guidance. |

**Migrate callers, then delete legacy APIs.** Inventory callers, including
examples, tests and tooling. Move them to the replacement, verify behavior,
then remove the old path when the maturity policy permits. During 0.x avoid
permanent wrappers for hypothetical consumers. During 1.x migrating internal
callers alone does not permit removing a supported public contract. A JSON
schema version is independent of the product version; bumping it alone does
not keep old consumers working.

**Why.** Freezing everything now would slow design improvements. Leaving
compatibility undefined indefinitely would shift migration costs to users.

**Revisit when** preparing beta or a shared library, or when downstream
consumers need explicit binary guarantees. See [ADR 002](002-library-first.md).

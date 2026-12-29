# ADR 011 — Preserve projected fields on reparse

**Status:** Accepted for 0.x ([H01](../milestones/001-foundation-hardening.md),
[audit F01](../audit/001-foundation.md)).

**Decision.** For `bx_table_write` and `bx select`, preserve selected field
bytes and order when read with the same delimiter. If the joined fields end
in CR and the input ending is LF, write CRLF as the ending. The content CR
can be a separator before a final empty field. Keep all other output bytes
unchanged, including the existing LF for a sole empty field at EOF.

**Why.** Copying LF literally turns the last CR into part of the terminator.
That can merge distinct keys or drop a field. Rejecting such rows would
exclude valid input. Changing how readers strip CRLF would reinterpret raw
input for all consumers.

**Consequences and migration.** Affected rows grow by one byte. For example,
selecting the first field of `a\r\tx\n` now writes `a\r\r\n` instead of
`a\r\n`. Update byte fixtures, offsets and raw line limits accordingly.
Strip only one LF or CRLF with `bx_line_content`, not all trailing CR bytes.
Regenerate affected projections from the source: the old bytes alone cannot
recover lost content. No signatures, flags, exit codes, JSON schemas or
header uniqueness rules change. Repeated columns can still produce duplicate
header names.

**Revisit when** introducing a different table framing or escaping format.

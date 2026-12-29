# ADR 004 — Prefer single-pass streaming

**Status:** Accepted

**Decision.** Support non-seekable input. Separate chunks, physical lines,
fields and logical records. Use pull iterators, borrowed views and reusable
spill buffers. Let operations retain only the state they actually require.

**Why.** Whole-file loading and mandatory memory mapping exclude pipes and
can make large inputs impractical. Read boundaries must not change results.
A full schema pass before every filter would also prevent simple pipelines.

**Consequences.** Streaming is not always bounded memory. Rows may span
chunks; line storage can grow with the longest row. Frequencies and grouped
statistics retain distinct keys. Projection and filtering may have written
earlier rows when a later row fails. Summary commands can defer output
until the scan succeeds. Block reads can wait on live pipes; `head` uses
stdio character reads to stop at the requested newline.

**Revisit when** an operation requires random access or global ordering.
Specify memory limits, spill behavior, seekability and cleanup before adding
a separate execution path. Preserve the streaming path where possible.

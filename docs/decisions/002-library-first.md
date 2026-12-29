# ADR 002 — Build the library first

**Status:** Accepted

**Decision.** Expose reusable operations through `include/biox.h`. The CLI
translates flags, coordinates streams, prints results and maps failures to
exit codes. Test public operations independently of the executable.

**Why.** Humans and agents need predictable commands, while other programs
need the same behavior without starting a subprocess or parsing a report.
A CLI-only implementation is initially shorter but makes those uses diverge.

**Consequences.** Library functions return statuses rather than printing
diagnostics or exiting. They may write requested data to explicit streams.
CLI presentation, JSON and user-facing positions are separate from library
results. A static archive and public header are the current delivery format;
a public function is not yet a promise of permanent ABI stability.

**Revisit when** a second consumer exposes missing context or awkward
contracts. Keep presentation-only helpers private rather than exporting
every function used by the CLI.

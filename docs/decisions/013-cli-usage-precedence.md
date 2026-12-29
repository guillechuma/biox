# ADR 013 — Report usage errors before opening input

**Status:** Accepted for 0.x ([H04b](../milestones/001-foundation-hardening.md),
[audit F08](../audit/001-foundation.md)).

**Decision.** Usage errors (exit 2) come before opening the input, and a
failure to open it (exit 4) comes before errors in its data (exit 3).

- `select` checks its complete column list before opening the file. Whether
  a name exists or a position is in range depends on the data: exit 3.
- All five reports (`inspect`, `freq`, `stats`, `schema`, `validate`) honor
  `--json` anywhere before `--`, including after the argument in error.

The order covers only those three events. Read failures (4) occur when the
stream reaches them. Unsupported rounding (1) is found while parsing a decimal
filter literal, before opening for ungrouped stats on a named column, or after
opening for other numeric scans. Allocation can fail at any stage.

**Why.** A command that can never succeed should say so whether or not its
file exists. Diagnostics should not change format with argument order.

**Consequences and migration.** Two behaviors change; messages do not.

| Command | Before | Now |
| --- | --- | --- |
| `bx select -c 1, missing-file` | 4, cannot open input | 2, usage error |
| `bx inspect --bad --json` | 2, text | 2, JSON |

Scripts that treat 4 as a missing file should expect 2 for a malformed list.
Parse `inspect` diagnostics as JSON whenever `--json` precedes any `--`.
Valid commands, report fields and discovery JSON are unchanged.
`tests/cli_usage.py` compares help, discovery and behavior with a
handwritten table; update it with any option.

**Revisit when** a command takes several inputs, or if help, discovery and
behavior keep drifting despite the table.

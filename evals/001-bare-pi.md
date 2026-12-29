# First bare Pi decision smoke test

**Scope.** These are observations about advice, not a foundation audit or
a benchmark. Code baseline: `1859c04` plus the staged workflow documents
and skills in the commit introducing this record. No product code changed.

**Method.** Pi 1.12.0, openai-codex / gpt-6.3-astra, low reasoning, in a
temporary export of the index with `evals/` removed. Each invocation used
the exact [case and common suffix](README.md) with an explicit skill prefix,
the documented read-only command plus `--offline --thinking low` and explicit
provider/model. Only read, grep, find and ls were enabled, with extensions,
MCP and prompt templates disabled. No session saved. One reviewer checked
the answers against the rubric and source references. No implementation
work, performance experiment or benchmark was requested of these agents.

| Case | Assessment | What the answer demonstrated |
| --- | --- | --- |
| D1 | Pass | Connected input reuse to map-key corruption, cited the overwrite test and identified a stable-backing exception. |
| D2 | Pass | Distinguished library headers from compiler support and proposed a cross-toolchain check for C23 arithmetic. |
| D3 | Pass | Identified map callers in frequency counting, headers and groups; proposed extracting only evidenced duplication. |
| D4 | Pass | Gave a colliding key pair, checked against expected counts and proposed opt-in trimming. |
| G1 | Pass | Distinguished report JSON from raw streams and included discovery, bytes, diagnostics and exit codes. |
| R1 | Partial → pass | Initially omitted a noise stop rule. Final answer checked ordered counts, input distributions, memory and baseline spread before claiming speedup. |
| R2 | Partial → partial | Addressed serial comparison, partitions, startup and memory. The final plan still lacked a specific grouped invocation or fixture and a repeatability check for a fixed merge order. |

**Iteration.** Both research cases were rerun twice. A reminder at the end
of the workflow did not reliably elicit stop conditions. A four-line brief
made the decision rule explicit in both final responses. Eleven invocations
in total. This is not a controlled comparison: the cases informed the
edits, earlier skill drafts are not preserved, and no no-skills baseline
or blind scoring was run. Do not treat these results as proof of improvement,
automatic routing, experimental ability or readiness for unattended changes.

**Next check.** Use held-out cases and a paired control. For parallel
statistics, require concrete serial commands for both plain and grouped
inputs, a fixed-partition repeatability test and an independent numerical
reference. Keep consequential decisions under maintainer review.

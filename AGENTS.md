# Working on biox

biox is a C17 library for streaming data analysis, with bioinformatics as
the long-term focus. The current implementation handles byte streams,
plain delimited tables and FASTQ. The library is the product; `bx` is its first client.

## Start here

1. Check `git status --short`. Preserve existing work. Read the requested
   task before changing anything; an audit is not permission to fix findings.
2. Read [the public API](include/biox.h) and the relevant
   [command line](docs/cli.md) or [library](docs/library.md) guide, [glossary](docs/glossary.md),
   [architecture](docs/architecture.md) and [conventions](docs/conventions.md).
3. See [the roadmap](docs/roadmap.md) for priorities and links to the
   decisions behind them. Treat decisions as context, not proof of correctness.
   The [foundation audit prompt](docs/audit/001-foundation-prompt.md) is a
   separate task, not a standing instruction to run an audit.

For delegated work, follow the [development workflow](docs/workflow.md)
and the milestone that defines the task. The current one is
[FASTQ and FASTA](docs/milestones/004-sequences.md) (Q tasks). Closed:
[sorting](docs/milestones/003-sorting.md) (S tasks),
[compressed input](docs/milestones/002-compressed-streams.md) (C tasks) and
[hardening](docs/milestones/001-foundation-hardening.md) (H tasks).
Only the coordinator delegates. A task brief authorizes only its stated
scope; independent reviewers report findings without fixing them.

## Decision workflows

For consequential choices, consult [principles](docs/principles.md) and
[goals](docs/goals.md). Apply the relevant ones, not a checklist on every
edit. Distinguish commitments, proposed thresholds and measured results.
When a decision depends on evidence, use the [research protocol](docs/research/README.md).
Stay within the requested scope. No skill authorizes extra changes.

Choose the smallest relevant workflow: `design-principles` for trade-offs,
`project-goals` for measurable acceptance, or `empirical-research` for
experiments. Invoke with `/skill:<name>` in Pi or `/<name>` in Claude Code.
The shared skills are optional; the documents work without either harness.

## Design constraints

- Keep public operations usable without the CLI. Put declarations in
  `include/biox.h`, implementation in `src/`, and argument handling and
  presentation in `src/cli*.c`. Keep the library free of process exits,
  diagnostics and mutable global state. Explicit output streams are fine.
- Prefer small, concrete primitives. Separate transformations from I/O.
  Mutate caller-owned state explicitly rather than hiding state in helpers.
- Borrow for processing; own for retention. Document lifetimes, allocation,
  invalidation and failure behavior. Check allocation arithmetic. Never
  assume input bytes are NUL-terminated, valid UTF-8 or seekable.
- Preserve exact input semantics unless the user requests transformation.
  State memory costs in terms of line length, field count and distinct keys.
  Do not call a streaming algorithm constant-space without checking.
- Keep C17 and minimal dependencies. Isolate platform APIs. Don't use
  fast-math, silently coerce numeric types or rely on map traversal order.
- Use deterministic CLI output, data on stdout, diagnostics on stderr.
  Keep help, `bx commands --json`, versioned reports and examples in sync.
  Treat changes to public signatures, exit codes or JSON fields as explicit
  compatibility decisions. For approved 0.x breaks, migrate callers, then
  delete legacy APIs. Follow the [compatibility policy](docs/decisions/007-compatibility-policy.md).
- Prioritize [Tier 1](docs/decisions/008-platform-support.md). Preserve the
  serial default. Evaluate throughput alongside predictable memory using
  the [scorecard](docs/goals.md#performance-scorecard).

## Verify changes

Run from the checkout root. Build products are `bx` and `build/libbiox.a`.
Update the Makefile source list and header dependencies for new modules.

| Command | Purpose |
| --- | --- |
| `make` | Build with C17 and the project's warnings |
| `make test` | C unit tests and CLI integration tests (Python 3, Bash) |
| `make sanitize` | Unit and CLI tests with ASan and UBSan |
| `make install` / `make uninstall` | Copy to or remove from `prefix` (default `/usr/local`) |
| `make fuzz` | 10,000 runs of each libFuzzer target with a compatible Clang |
| `make bench` / `make bench-freq` | Stream and frequency benchmarks |

Apple Clang can lack libFuzzer. With Homebrew LLVM 22 installed, use
`make fuzz CC="$(brew --prefix llvm@22)/bin/clang"`. Do not install tools
without authorization. Use a fresh build when changing compilers or flags.

For implementation changes, add focused tests and run `make test`. Run
sanitizers and fuzzing for changes to memory, parsers or numeric code.
Check boundaries, reused storage, failure paths and deterministic behavior.
For performance claims, report environment, workload and comparable
measurements. State what was skipped and why. Never commit generated
artifacts, local datasets, credentials or benchmark scratch files.

Document changed contracts and record significant design changes in a new
numbered decision record. Keep commits scoped to the requested work.

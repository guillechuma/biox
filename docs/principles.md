# How biox makes engineering decisions

These are decision rules, not a feature list or a claim that today's code
satisfies them. They distill the [foundation decisions](roadmap.md#architecture-decisions).
Use the [goals](goals.md) to check outcomes. Cite only the rules that
actually decide a trade-off.

**When rules compete:** protect correctness, explicit semantics and ownership
first. Within those constraints prefer the simplest portable design that
meets the user's measured needs. Do not silently relax a contract to meet a
target. Bring compatible alternatives and the cost of each to the maintainer
when a product priority, resource budget or public contract must change.

## P01 — The library is the product

A C caller should not have to shell out or parse a report to get a result.
Put reusable operations behind the public API; leave flags, presentation
and exit codes to the CLI. Keep CLI-only formatting private. Check by
compiling a small consumer and comparing its result with the command (G01).

## P02 — Correctness before throughput

Speed only counts for equivalent work. A faster parser that drops an empty
last field fails even if the average row is correct. An approximation is a
different, explicitly selected contract with an error bound. Compare to a
reference before measuring speed (G03, G05, G09).

## P03 — Borrow for processing, own for retention

A view is cheap while its source is stable. A retained map key into reused
reader scratch is not. Copy it or prove the backing store outlives every
borrow and cannot move or change. Verify by overwriting input and forcing
growth before checking retained data (G02, [ADR 003](decisions/003-memory-ownership.md)).

## P04 — Make resource costs explicit

State what grows, its units and failure behavior. A grouped scan stores
distinct keys and accumulators; a one-pass algorithm is not necessarily
constant-space. Measure repeated and unique keys separately. An explicitly
unbounded operation must disclose its limits, not promise bounded RSS (G04).

## P05 — Stream by default

Preserve stdin and single-pass use unless the operation intrinsically needs
global order or random access. An optional regular-file optimization must
keep the pipe path. Exercise both, including chunk boundaries and a producer
that stays open when testing early termination (G03, G04).

## P06 — Prefer concrete abstractions

Start with real callers. A map of byte keys to indices plus typed accumulators
already supports grouping. Extract common behavior when maintaining separate
implementations causes drift, not just because two loops look similar.
Show the caller code and tests that become simpler (G01, G10).

## P07 — Preserve information

Distinguish empty, absent, malformed and explicitly missing. Do not silently
trim keys, round integer identifiers or coerce parse errors to missing. An
explicit transformation may change bytes; document its scope and test both
the transformed and unchanged paths (G03, G05).

## P08 — Humans and agents are equal consumers

Keep diagnostics actionable, ordering deterministic and machine outputs
versioned. A byte-preserving pipeline is itself a machine interface: do not
wrap `filter` output in JSON by default. Check actual stdout, stderr, exit
status and discovery metadata, including arbitrary bytes (G06).

## P09 — Portability is a feature

Keep C17 as the baseline. Prefer a standard or isolated platform path over
a mandatory new toolchain or dependency. An optimization with a portable
fallback can qualify if both paths are tested. Verify on supported systems,
not just a developer's laptop (G07, [ADR 001](decisions/001-c17.md)).

## P10 — Make claims executable

Turn recurring mistakes into tests, checks or invariants. A comment saying
"don't forget command discovery" is weaker than a consistency check. When
judgment cannot be automated, record the evidence and an explicit review
trigger. Re-run the check after the relevant change (G08–G10).

## P11 — Optimize the baseline before scaling out

Keep a portable single-threaded path. Profile it before adding workers.
A faster isolated job can slow a scheduler running many jobs; measure both.
Parallel work must be explicitly requested and preserve ordering, error and
numerical contracts (G05, G06, G09, [ADR 010](decisions/010-explicit-parallelism.md)).

## P12 — Prefer predictable resources to marginal speed gains

P04 asks what the cost is; P12 decides which cost to accept. Prefer bounded
streaming over a small speedup that requires retaining a dataset. A modest
fixed allocation may be worth a reproducible gain. Compare peak memory and
throughput at different input sizes and key cardinalities before deciding
(G04, G09, [ADR 009](decisions/009-performance-priorities.md)).

## Authority and change

Within an approved task, agents can choose local implementation details,
run bounded checks and recommend alternatives. Ask before redefining goals,
accepting compatibility breaks, adding mandatory dependencies, spending on
external experiments or taking irreversible actions. Research and review
are not approval to implement. Preserve IDs; record a significant change
and its revisit trigger in a new decision record rather than rewriting history.

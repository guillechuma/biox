# Compressed input streams

Read gzip and BGZF from the library and `bx`. Builds on the closed
[foundation checkpoint](../audit/002-foundation-reassessment.md) and its
conditions for new features. Use the [workflow](../workflow.md) for
individual assignments. **Closed 2026-12-31:** the
[checkpoint](../audit/003-compressed-input-checkpoint.md) has the results and
what a release still needs.

**Outcome.** The library and all eight file commands read gzip and BGZF
from files or non-seekable streams in one serial pass, and report every
detectable corruption or truncation.

**Excluded.** Compressed output, zstd, random access and indexes,
multithreading, BAM/VCF or other biological formats, and new CI.

## Input contract

- Decode every member in order, including empty members. BGZF is
  multi-member gzip with a block size in each header and a final empty block.
- Input that ends inside a member is an error, as is a bad checksum, length
  or header. If the input is BGZF, a missing final marker is an error too.
- Plain gzip cut exactly between members is indistinguishable from a
  complete file. Document this gap; do not guess.

The BGZF rule is deliberately stricter than the baseline. Measured at
`d656511` on macOS with Apple gzip 487.0.1 and bgzip 1.25: `gzip -dc`
accepts a missing marker silently with status 0; `bgzip -dc` warns with
status 0. For a cut member or bad checksum, `gzip` fails but the downstream
`bx inspect` still exits 0 with a plausible report.

## C1 — Research

Follow the [research protocol](../research/README.md); report as
`docs/research/003-compressed-input.md`. Scratch prototypes only. Limit: 45
minutes of worker time, then report what remains unmeasured.

- Compare system zlib, libdeflate and the unchanged `gzip -dc | bx`
  pipeline. Consider license, streaming ability, allocation control, linking
  cost for C callers and availability on Tier 1 targets and their floors.
- Compare ways to connect a decoder to `bx_reader`, `bx_lines` and
  `bx_head`. Cover ownership, error reporting, compatibility and latency on
  a live pipe.
- Verify decoded bytes and failures before timing anything.
- Recommend, with the evidence that would overturn the recommendation. If no
  candidate justifies in-process decoding, say so.

## C2 — Decision

Record as ADR 014. The maintainer accepts it before C3 starts. Settle:

- decoder and dependency, including any new link flag for C callers;
- activation: explicit request or detection. Today `bx inspect x.gz` counts
  the compressed bytes;
- status codes and CLI exit codes for corrupt and truncated input;
- bytes after the last member, including zero padding, and empty input;
- the reader interface and what replaces or supplements `bx_head(FILE *, …)`.

## C3 — Library

Implement the decoder and public API with tests and documentation. No CLI
changes. Separate implementation from review.

## C4 — CLI

Expose it in `inspect`, `head`, `freq`, `stats`, `filter`, `select`, `schema`
and `validate`. Keep help, `bx commands --json`, JSON diagnostics and README
in sync. Separate implementation from review.

## Acceptance checks for C3 and C4

- **Content:** results equal those for the uncompressed input: one, many and
  empty members, optional header fields, members and lines spanning reads,
  and one-byte buffers.
- **Errors:** cut a small fixture at every byte; corrupt checksums and
  lengths; append trailing bytes; remove the BGZF marker. Only a plain gzip
  cut between members may pass. Terminal errors repeat.
- **Failure behavior:** summary commands print no report. `head`, `select`
  and `filter` may already have written rows. `head` does not check input
  beyond where it stops; document this.
- **Memory (G04):** decoder state is fixed as input grows. A small file can
  expand into one huge line: keep the library's line cap effective and
  document that `bx` sets none.
- **Failure coverage (G08):** fail each new allocation, including those made
  by a decoder library. Run sanitizers and a fuzz target for compressed input.
- **Latency (G03):** on a live pipe whose producer has flushed the needed
  lines, `head` returns without waiting for the end of input and no later
  than `gzip -dc | bx head`.
- **Unchanged paths:** uncompressed results are identical, with no slowdown
  distinguishable from noise.

## C5 — Checkpoint

- Rerun every Tier 1 target of [ADR 008](../decisions/008-platform-support.md),
  recording decoder library versions. Mark missing targets unmeasured.
- Compare against `gzip -dc | bx` per G09: matching output first, then
  alternating runs. Report wall time, total CPU time and peak memory of all
  processes. The pipeline can use two cores, so wall time alone misleads.
- Record the process figures below. The maintainer decides whether to close.

**Process record.** For every stage from C0, log start and end, worker time
and maintainer interventions. Count planned approvals separately from
corrections, decisions and unblocking. Keep the live log outside Git and
commit the totals with the checkpoint assessment.

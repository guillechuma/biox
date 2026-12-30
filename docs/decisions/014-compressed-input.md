# ADR 014 — Decode gzip and BGZF in the library

**Status:** Accepted for 0.x ([C2](../milestones/002-compressed-streams.md),
[study](../research/003-compressed-input.md)). Implemented in the library
and in `bx --gzip`.

**Decision.** Decode gzip and BGZF in-process, serially, with system zlib,
and only when the caller asks. Any detectable corruption or truncation is an
error.

## Input rules

| Input | Result |
| --- | --- |
| One or more complete members, including empty ones | Decoded in order |
| Ends inside a member; zero bytes long; BGZF without its final marker | `BX_TRUNCATED` |
| Bytes after the last member that begin a gzip header and then stop | `BX_TRUNCATED`: they cannot be told from a cut member |
| Bad header, data, checksum, length or BGZF block size; any other bytes after the last member, including zeros; not gzip | `BX_CORRUPT` |
| BGZF block that decodes to more than 65,536 bytes | `BX_CORRUPT` once the limit is passed |
| Extra field that does not divide into subfields, or `BC` subfields that disagree | `BX_CORRUPT` |
| Plain gzip cut exactly between members | Accepted: it is a valid file. Document this gap. |

A member with a `BC` extra subfield of length 2 makes the whole input BGZF.
The last member must then be an empty BGZF block. So plain gzip appended to
BGZF is `BX_TRUNCATED`. Any empty BGZF block serves as the marker.

**Clarified after C3 review** (maintainer, 2026-12-30). The block limit, both
extra-field rules and the header-start rule above were added. gzip and bgzip
accept an extra field that does not divide into subfields. We start strict,
because accepting more later is compatible. Also accepted as implemented:

- Reserved header flags and the optional header checksum are checked.
- Reads interrupted by a signal (`EINTR`) are retried. A nonblocking
  descriptor with no data fails with `BX_IO`.
- The source hook in `bx_reader` is public.
- Compilation fails if `zlib.h` is older than 1.2.11.

## Library

Two layers, both usable without the CLI. Names are provisional; C3 review
settles exact signatures within these contracts.

1. **Decoder.** Compressed bytes in, plain bytes out. No I/O. The caller
   says when input has ended, which is how truncation is known. It holds
   private zlib state and never exposes `zlib.h` in `biox.h`. Free it
   explicitly. It parses gzip headers itself and does not call
   `inflateGetHeader` or `gzread`.
2. **Source.** Reads a borrowed file descriptor with `read(2)`, runs the
   decoder and supplies chunks to `bx_reader` through a new function and
   context pair. `bx_lines`, tables and `bx_inspect` need no changes. The
   caller supplies the compressed buffer and closes the descriptor.

- **Hook.** `bx_reader` gains two members. `bx_reader_init` leaves them empty
  and plain reads behave as before. The source must outlive its reader.
- **Descriptor.** Reads run ahead, and bytes already buffered in a `FILE` are
  not seen. Pass a descriptor nothing else has read from.
- **Latency.** Return decoded bytes before reading again, including output
  zlib still holds.
- **Errors.** Append `BX_TRUNCATED` and `BX_CORRUPT` to `bx_status`. Read
  failures stay `BX_IO` with `errno`; failed allocations are `BX_NOMEM`.
  Terminal statuses repeat.
- **Unverified output.** A member's checksum follows its data, so chunks can
  arrive before an error. Trust results only after `BX_EOF`.
- **Head.** Keep `bx_head(FILE *, …)` for plain input. Add a version that
  takes a `bx_reader`, writes complete chunks up to the last requested LF and
  buffers no lines. Input past that point is not checked.
- **Memory.** zlib allocates a fixed amount, 39,928 bytes where measured,
  plus caller buffers. Output length is unbounded: a tiny file can hold one
  huge line, so use the `bx_lines` cap for untrusted input.

## CLI

All eight file commands accept `--gzip`, for a file or stdin. Without it,
bytes are read exactly as today, so `bx inspect x.gz` still counts
compressed bytes. Both new statuses exit 3, as text or JSON. Reports print
nothing on failure; `head`, `select` and `filter` may have written rows.

If the zlib that `bx` runs with does not match the `zlib.h` it was built with,
it exits 1 with its own message, not 3: the input is not at fault (maintainer
decision, 2026-12-30).

## Why

- **Errors.** With `gzip -dc | bx`, a cut member or bad checksum needs
  `pipefail` to be noticed. A missing BGZF marker exits 0 even then, with
  `gzip` or `bgzip`.
- **Library use.** A C caller gets a status without running a subprocess.
- **Not speed.** Total CPU was 4–25% below the gzip pipeline on macOS,
  excluding tiny members, but 6–31% above the bgzip pipeline on less
  compressible BGZF. There `stats` took 1.7× the wall time of the gzip
  pipeline and 1.8× that of bgzip, since a pipeline uses two cores. The study
  had set a limit of 1.5×. Accepting this ADR accepts that. Pipelines remain
  available.

## Alternatives

- **libdeflate for BGZF.** Uses 5–12% less CPU than the bgzip pipeline on
  that table, and cut `inspect` CPU by 33% against zlib, enough to meet the
  study's own threshold for adding it. Deferred anyway: a second dependency
  and path, absent from the macOS SDK, and no streaming for ordinary gzip.
- **Threads.** BGZF blocks can be decoded in parallel; one gzip member
  cannot. Deferred under [ADR 010](010-explicit-parallelism.md). Against the
  gzip pipeline, two bgzip threads cut `inspect` wall time by two thirds but
  `stats` by a fifth. The source layer can gain either option without
  changing readers.
- **Detecting gzip automatically.** Changes what existing commands count,
  and a file cut to one byte would pass as text.
- **A decoding `FILE`.** Not portable, and reports corruption as an I/O error.
- **One combined decoder and reader**, as in the study's prototype. Less
  code, but it cannot decode memory and is harder to fuzz. The split has not
  been prototyped, so C3 must repeat the live-pipe and small-buffer checks.

## Consequences and migration

- Building biox needs zlib 1.2.11 or later with its header. `bx` links it.
  C programs need `-lz` only if they use gzip. This was measured with the
  static archive on macOS; C3 tests it on every platform it builds on.
- `bx_reader` grows. Recompile callers and create readers with
  `bx_reader_init`. A positional initializer may warn about missing members.
- New status values follow the existing ones, so existing numbers keep their
  meaning. Code that switches on every status needs two more cases.
- Forgetting `--gzip` can still produce a plausible report about compressed
  bytes. Show the flag prominently in help and README.
- No existing flag, exit code or JSON field changes. Discovery gains `--gzip`.

**Revisit when** users often forget the flag, a common writer omits the BGZF
marker or pads with zeros, decoding cost limits a real workload, or a
Tier 1 target lacks zlib.

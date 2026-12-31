# C conventions

- Target C17 on macOS and Linux. Keep compiler extensions and external
  runtime dependencies out of the public interface. Use the Makefile warning
  flags; test with sanitizers before publishing a new primitive.
- Public names start with `bx_` (constants `BX_`). Keep helpers static.
  Use `size_t` for memory sizes and indices, `uint64_t` for stream totals
  and counts. Check size calculations before allocating or incrementing.
- A zero-initialized owner is empty. Do not copy a live owner. Clear keeps
  storage; free releases and resets it. Pointers are required unless the
  header explicitly allows NULL. Treat internal representation as read-only.
- Borrow for immediate processing. Copy for independent lifetime. A slice is
  length-delimited; never call strlen on arbitrary file data.
- Return `bx_status` for fallible operations. Document what happens to outputs
  on failure. Distinguish normal exhaustion, missing values and empty values.
  Release resources on every path. The library never exits or prints errors.
- Use zero-based indices inside the library, one-based column numbers and
  physical line diagnostics for users. Compare raw bytes without locale,
  normalization or implicit trimming. Break ties deterministically.
- CLI results go to stdout; diagnostics go to stderr. Keep JSON versioned
  and valid for arbitrary input bytes. Check deferred stream errors at flush
  and, in the CLI, at the close of stdout that ends every success.
- Test empty input, boundary values, reused storage and failures. Cross-check
  optimized paths against simpler reference implementations. Benchmark
  representative distributions, not just a single throughput number.

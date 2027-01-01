# ADR 017 — Installation and platforms for the first release

**Status:** Accepted for 0.x (2027-01-01).

**Installation.** `make install` copies `bx`, `biox.h`, the static library and a
pkg-config file to `/usr/local`. It follows the GNU conventions that htslib,
zstd and lz4 also use: `prefix`, `bindir`, `includedir`, `libdir` and `DESTDIR`.
`PREFIX` works too. Paths must be absolute. `make uninstall` removes only those
four files, by name.

- There is no shared library: it would promise a stable ABI, which is undecided.
- `biox.pc` therefore lists zlib for every program, even one that never reads gzip.
- There is no configure script or CMake file: the build has one dependency and no
  options. Prebuilt binaries and distribution packages can follow a release.

**Platforms.** For macOS, support version 15 and later on Apple silicon, with
Apple Clang 17 or later: the oldest pair that is tested on every change. This
replaces the unverified macOS 12 and Apple Clang 14 in
[ADR 008](008-platform-support.md). Older systems may work but are untested.

**Performance.** No limit blocks 0.1.0. Shared test machines vary too much to
enforce one. Run the benchmarks by hand before claiming a change in speed.

**Revisit when** a downstream user needs a shared library or an older macOS,
GitHub retires its macOS 15 machines, or a fixed benchmark host exists.

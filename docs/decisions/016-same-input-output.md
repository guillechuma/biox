# ADR 016 — Refuse to write into the input file

**Status:** Accepted for 0.x (2027-01-01).

**Decision.** Every command that reads input stops if its input and stdout are
the same regular file, that is, if `fstat` gives the same device and inode for
both. It exits 4 after opening the input and before reading, writing or creating
a temporary file. Any way to name or redirect the file counts: `-`, links, `>`,
`>>` and `1<>`. Pipes, terminals and devices such as `/dev/null` are never
refused.

**Why.** `bx head -n 99999999 a >> a` read its own output and grew the file until
the disk was full. With less input, and for reports and sorts, it appended to the
input once. `bx` must never modify its input file.

**Exit code.** 4, because the files that were opened are at fault, not the command
line (2) or the data (3). In the order of [ADR 013](013-cli-usage-precedence.md) it
comes directly after a failure to open the input: usage errors, opening, same
file, data. The JSON error has no `errno`, because no call failed.

**Alternatives.** GNU coreutils 9.7 on Linux is more permissive (checked with a
4-byte file):

| Command | `cat` | `sort` |
| --- | --- | --- |
| `a >> a`, `< a >> a` | Refuses, exit 1 | Appends, exit 0 |
| `a > a` | Exit 0, file empty | Exit 0, file empty |
| `a 1<> a` | Exit 0, same bytes | Exit 0, sorted in place |
| Empty `a >> a` | Exit 0 | Exit 0 |

`sort -o a a` also sorts in place. Refusing only what can loop would depend on the
command, options, buffer sizes and file offsets. One rule for all commands is
easier to predict, and also reports the loss in `a > a` instead of exit 0.

**Consequences and migration.** These commands succeeded before and now exit 4.

- Appending to the input on purpose needs a temporary file:
  `bx inspect a > b && cat b >> a`.
- `bx sort --text 1 a 1<> a` worked only because a sort reads everything first.
  Write a new file and rename it.
- `bx sort --text 1 a > a` still loses the data, because the shell empties the file
  first.
- Each run makes two more `fstat` calls. For the smallest input that added about 4 µs
  to 255 µs in a Linux ARM64 container, and about 10 µs to 1.6 ms on macOS.

**Not covered.** `bx` sees only its own descriptors, so `cat a | bx head >> a` is not
detected. Stderr is not compared either: with `2>> a`, a diagnostic is appended to
the input. `bx` writes at most one, when it has stopped reading, so this cannot
loop. With `>> a 2>&1`, that diagnostic is the refusal itself.

**Revisit when** a command takes several inputs, writes to a named file or can
safely replace its input.

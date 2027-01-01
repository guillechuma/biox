# biox glossary

These definitions are part of the API contract. When adding an abstraction,
document what it represents, who owns it, how long it lives, its units and
limits, and an example where a nearby term would mean something different.

## Memory

- **Byte** — one 8-bit unit. Lengths and offsets count bytes, not Unicode
  characters. Offsets start at zero. A range includes its start and excludes
  its end.
- **Slice** (`bx_slice`) — a borrowed view of contiguous bytes. It never owns
  storage. Empty slices compare equal regardless of pointer. NUL is data.
- **Slice vector** (`bx_slices`) — owns an array of slice descriptors, not
  their bytes. Length and capacity count descriptors. Growth can move the
  array. Copying a descriptor does not extend the lifetime of its bytes.
- **Buffer** (`bx_buf`) — owns resizable heap storage. Length counts valid
  bytes; capacity counts allocated bytes. Growth may relocate storage.
  Clear retains capacity; free releases it. Appending a view of the same
  buffer is not supported.
- **Map** (`bx_map`) — owns distinct byte keys and associates each with a
  single unsigned 64-bit value. Key equality compares length and bytes, with
  no case folding or text normalization. Empty keys and embedded NULs are
  valid. Length counts entries, not the sum of their values.
- **Cursor** — a position for enumerating map entries, initialized to zero.
  It is not a stable entry identifier. Mutating the map invalidates cursors
  and keys borrowed through iteration.
- **Arena** (`bx_arena`) — hands out aligned regions of caller-owned storage.
  Reset invalidates all regions together. Alignment alone does not change
  C's effective-type rules: use allocated storage for arbitrary typed objects.
- **Borrow** — use without taking ownership. The owner must outlive the view.
  To retain a line after advancing, copy it into a separate owned buffer.

## Streams and text

- **Stream** — ordered bytes, not necessarily seekable. The caller closes it.
- **Chunk** — one read from a reader, borrowed until its next read. Boundaries
  have no meaning in the input format. Block reads may wait for a full chunk
  or EOF on a pipe. For early termination on live input use `bx_head`, or
  `bx_reader_head` with a gzip source, which returns what it has.
- **Reader source** — a function and context that supply a reader's chunks in
  place of a `FILE`. The reader borrows the context, which must outlive it.
- **Newline** — one LF byte. CRLF contributes one newline.
- **Raw line** — bytes through the next LF inclusive, or a nonempty final
  fragment. Concatenating raw lines reproduces the exact input. Empty input
  has zero lines; a single LF has one line.
- **Line content** — a borrowed view excluding one final CRLF or LF. A lone
  CR stays. An empty content view is not EOF.
- **Line limit** — maximum raw bytes per line, including the terminator.
  Zero rejects every line. This bounds accepted length, not heap capacity:
  spill storage grows geometrically and is reused. A line ending at EOF
  without LF also uses spill storage.
- **Field** — for `bx_split`, the bytes between single-byte delimiters or
  input boundaries. Each delimiter adds one field. Empty input yields one
  empty field; `a,,` yields three fields, two empty. A missing field is one
  whose position does not exist. The field limit rejects a whole split,
  never truncates it, and does not limit previously reserved capacity.
- **Column** — a field position, zero-based in `bx_field` and one-based in
  CLI arguments. A name resolves to one such position.
- **Selector** — text choosing a column in a CLI argument or predicate. Only
  ASCII digits: a one-based position. Anything else: an exact header name,
  subject to each command's grammar (no leading dash; no comma in a list).
  The whole token decides, not whether its numeric prefix fits an integer.
- **Row** — in a plain delimited table, the fields of one physical line,
  excluding its line terminator. Row fields borrow bytes until the next read.
- **Header** — an optional first row naming columns. Indexed headers have
  nonempty, byte-distinct names. Numeric selection in ungrouped stats/freq can instead
  skip the first line without interpreting it.
- **Structural schema** — the expected number of fields and optional mapping
  of names to positions. It does not impose data types or value constraints.
- **Inferred schema** — the ordered columns of a structurally valid table,
  with a suggested type and missing count for each. Inference describes
  observed bytes; it does not enforce a type or rewrite data.
- **Unknown** — no present values in the column. This differs from **text**,
  which means at least one present value and no common supported scalar type.
- **Scalar** (`bx_value`) — a type tag and one value. Text borrows bytes.
  A zero-initialized scalar represents a missing observation, distinct from
  a column whose type has not yet been inferred.
- **Predicate** — a reusable comparison against a typed literal. It borrows
  its column name and any text literal from the expression. A filter keeps
  matching rows, in input order, without changing their fields.
- **Projection** — emit selected fields of a row in a specified order, without
  changing field contents or sorting rows. Preserve the separator and ending,
  except that a trailing content CR (including a separator before an empty
  field) requires CRLF instead of LF, and a sole empty field at EOF gets LF.
- **Frequency** — number of data lines having exactly the same selected
  bytes. Total includes repeated and empty values, excluding the header.
  Distinct counts the number of unique byte strings. Percentages use total
  as the denominator; an empty input produces no percentage rows.
- **Record** — a logical unit defined by a format, not by the reader. A quoted
  CSV field can span physical lines. A field can be empty without being
  missing. Format-specific code decides how to interpret it.
- **Position** — byte offsets are zero-based; human-facing line numbers are
  one-based. A stream's current file position may be ahead of the logical
  position because the reader buffers data.

## Sorting

- **Sort key** (`bx_sort_key`) — a column, text or numeric, and a direction.
  Later keys break ties. Rows equal on all keys keep their input order.
- **Missing key** — an empty field or the exact missing token. It comes last in
  both directions, for text as well.
- **Memory limit** — bytes for all that a sort holds itself. The table reader is
  outside it. Unlike a line limit it does not limit the input.
- **Run** — sorted rows in a temporary file. They were neighbours in the input.
- **Merge pass** — combining stored runs into fewer, longer ones.
- **Temporary storage** — at most two unlinked files in the caller's directory.
  Failures there are `BX_TEMP`, never `BX_IO`.

## Compressed input

- **Member** — one gzip header, its compressed data and a trailer holding a
  checksum and length. A gzip file is one or more members; their outputs are
  concatenated. A member can be empty. Boundaries have no meaning in the
  output: a line can span members.
- **BGZF** — gzip in which each member, called a block, records its own
  compressed size in a `BC` extra subfield and decodes to at most 65,536
  bytes. biox treats input with any such member as BGZF.
- **Marker** — the empty BGZF block that must end BGZF input. Its absence
  means the input was cut. Plain gzip has no equivalent.
- **Decoder** (`bx_gzip_decoder`) — turns compressed bytes from memory into
  plain bytes. It owns zlib's state, never the input or output.
- **Gzip source** (`bx_gzip_source`) — a decoder plus a borrowed descriptor
  and compressed buffer. It is a reader source.
- **Truncated** — more input was required: it was empty, stopped inside a
  member or lacked the BGZF marker. **Corrupt** — the bytes present are
  wrong, including any that follow the last member, unless they begin another
  gzip header: that is a cut member.

## Sequences

- **Title** — the bytes after `@` or `>` on the first line of a record. Its **name** ends at the
  first space or tab; its **description** is everything after that byte.
- **Sequence record** (`bx_seq`) — borrowed name, description, sequence and quality. Here a
  record is a read or a FASTA sequence, not a line or a table row.
- **Read** — one record of a FASTQ file.
- **Letter** — one byte of a sequence. It counts as it stands: `a` and `A` are both A.
- **Alphabet** (`bx_alphabet`) — the letters that the caller accepts. It is never detected.
- **Ambiguity code** — a letter for several possible bases, such as N. Reports count these as
  **other letters**. They are valid, unlike a byte outside the alphabet.
- **Quality** — one byte per letter. Its **score** is the byte minus 33, and the error that it
  stands for is 10^(−score/10). An empty quality belongs to an empty read; no quality means that
  the record has no scores at all, as in FASTA.
- **Mean error, mean quality** — the average of those errors over all scored letters, and the
  score of that average. Not the average of the scores.
- **N50** — the largest length L such that records of length L or more hold at least half of all
  letters. Not a median of lengths.
- **Cause** (`bx_seq_error`) — why a sequence file is malformed. The status says only that it is.
- **Open record** — in sequence statistics, one that was given in pieces and has not ended. It
  is not in the counts.

## Numeric summaries

- **Group** — all rows sharing an exact byte key. Keys are labels, not
  inferred numbers or missing markers. First appearance determines output
  order. The group exists even if every measurement is missing.
- **Observation** — a selected, finite numeric value. Count excludes missing
  values. A present empty field or an exact missing token increments missing;
  a malformed decimal or absent column is an error.
- **Population variance** — sum of squared deviations from the mean divided
  by n valid observations. One observation gives zero.
- **Sample variance** — the same numerator divided by n-1, defined for n ≥ 2.
  Standard deviation is the square root of the corresponding variance.
- **Accumulator** — a fixed-size summary of observations so far. Merging
  combines disjoint groups, including missing counts, without replaying rows.

## Outcomes

- **Diagnostic** — on a table, the column position or borrowed selector name
  explaining a failure. A failed resolution's diagnostic lasts until the
  next valid `bx_table_resolve`, read or free. The read-only lookup
  `bx_table_column` never changes it. A terminal read's diagnostic lasts
  until free. A failed resolution does not change the table's status.

`BX_RANGE` means a nonzero number could not be represented as a finite,
nonzero double.

`BX_OK` means a result was produced; `BX_EOF` means normal exhaustion.
`BX_NOT_FOUND` means an absent key or field, not a stored zero or an empty key.
`BX_INVALID` rejects malformed arguments, `BX_OVERFLOW` signals an
unrepresentable size or value, and `BX_LIMIT` signals a configured policy
limit. Neither is an allocation failure (`BX_NOMEM`). `BX_IO` means a stream
operation failed. `BX_TRUNCATED` and `BX_CORRUPT` describe compressed input
only; a failed read of it is still `BX_IO`. `BX_MALFORMED` means that a sequence file
breaks its format, and comes with a cause, record and line. `BX_TEMP` means that temporary
storage failed, not the input or output. Library statuses are not CLI exit codes.

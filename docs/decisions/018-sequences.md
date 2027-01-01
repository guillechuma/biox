# ADR 018 — Read FASTQ and FASTA strictly

**Status:** Accepted 2027-01-01 ([Q1](../milestones/004-sequences.md),
[study](../research/005-sequences.md)).

**Decision.** Read four-line FASTQ one whole read at a time, and FASTA in pieces
of any size. Anything outside the contract below is an error with a record, a line
and a cause. biox repairs and guesses nothing.

## Records

- **Title:** the bytes after `@` or `>`. The name ends at the first space or tab,
  and the description is everything after that one byte. The name must not be empty.
  CR is an error anywhere in a title. Other control bytes are kept.
- **Sequence:** the original letters without line endings, in their original case.
- **Quality:** the original bytes, `!` to `~`. A score is the byte minus 33. An
  empty quality differs from none, so a record has a flag. Phred+64, used by some
  Illumina files before 2011, looks like very high scores. biox does not guess: the
  report shows the lowest and highest score.
- **`bx_seq`** serves both formats. A FASTA record read in pieces has no whole
  sequence, so its iterator exposes the name and description itself. No second
  record type is needed.
- **Ownership:** all parts of a FASTQ record are borrowed until the next read or
  free. A FASTA title lasts until the next record, and a piece until the next call.

## Alphabets

| Alphabet | Accepted, in both cases |
| --- | --- |
| Any (FASTA without `--alphabet`) | A–Z, `*`, `-`, `.` |
| DNA | A C G T R Y S W K M B D H V N |
| RNA | The same with U instead of T |
| Protein | A–Z and `*`. Published codes use all 26 letters, so this finds only digits and punctuation. |

The caller chooses. `U` in DNA and `T` in RNA are errors, as are gaps, `.` and `*`
in both.

## Accepted and rejected

| Case | FASTQ | FASTA |
| --- | --- | --- |
| No final line ending, CRLF, LF and CRLF mixed, an empty file | accept | accept |
| Empty sequence | accept | accept |
| Sequence over several lines | `BX_SEQ_PLUS`; `BX_SEQ_LENGTH` if only the quality is wrapped | accept |
| Blank line | `BX_SEQ_START`, or the cause for the line it replaces | ignore everywhere |
| Record does not start with `@` or `>` | `BX_SEQ_START` | `BX_SEQ_START`, before the first record only |
| Empty name | `BX_SEQ_NAME` | same |
| CR in a title, also from CR-only line endings | `BX_SEQ_TITLE`, also for the `+` line | same |
| Byte outside the alphabet, including space and lone CR | `BX_SEQ_LETTER` | same |
| Name after `+` differs or is empty. Only the name is compared; a bare `+` is normal. | `BX_SEQ_PLUS_NAME` | – |
| Quality byte outside `!` to `~` | `BX_SEQ_QUALITY` | – |
| Lengths differ | `BX_SEQ_LENGTH` | – |
| File ends before the fourth line | `BX_SEQ_END` | – |
| Repeated names | not checked | not checked |

- Lines are checked in order; within a line, bytes before length. This makes the
  reported cause unique. A title with both a CR and an empty name is therefore
  `BX_SEQ_TITLE`, and so is a `+` line with both a CR and another name. The CR of a
  CRLF ending is not content. A line that does not start with its `@` or `+` is no
  title or `+` line, so it is `BX_SEQ_START` or `BX_SEQ_PLUS` whatever follows.
- **An empty read at the end needs the line ending of its quality line.** Without
  it there is no fourth line: `@r\n\n+\n` is `BX_SEQ_END`.
- A FASTQ file cut at any byte gives an error or exactly the whole reads before the
  cut. A FASTA file cut in a title or sequence is still valid and not detected.

## Library

The Q2 part is implemented; `biox.h` documents it in full. Names for Q3 are provisional, and its
review settles exact signatures.

```c
/* Appended to bx_status: BX_MALFORMED, "malformed sequence file". */

typedef enum { BX_ALPHABET_ANY, BX_ALPHABET_DNA, BX_ALPHABET_RNA, BX_ALPHABET_PROTEIN } bx_alphabet;

typedef enum {
    BX_SEQ_NONE, BX_SEQ_START, BX_SEQ_NAME, BX_SEQ_TITLE, BX_SEQ_LETTER, BX_SEQ_PLUS,
    BX_SEQ_PLUS_NAME, BX_SEQ_QUALITY, BX_SEQ_LENGTH, BX_SEQ_END
} bx_seq_error;
const char *bx_seq_error_string(bx_seq_error error);

typedef struct {
    bx_slice name, description, sequence, quality;
    int has_quality;
} bx_seq;

/* Q2. Borrows lines exclusively. */
typedef struct {
    bx_lines *lines;
    bx_alphabet alphabet;
    bx_seq record;
    uint64_t number;      /* records started, one-based */
    uint64_t line;        /* last line read, one-based */
    bx_seq_error error;   /* set only with BX_MALFORMED */
    uint8_t byte;         /* the rejected byte, for BX_SEQ_LETTER and BX_SEQ_QUALITY */
    bx_status status;
    bx_buf storage;       /* private */
} bx_fastq;
bx_fastq bx_fastq_init(bx_lines *lines, bx_alphabet alphabet);
bx_status bx_fastq_next(bx_fastq *reads);
void bx_fastq_free(bx_fastq *reads);

/* Q3. Borrows reader exclusively. Also holds number, line, error and status,
   as above, and private parser state. */
bx_fasta bx_fasta_init(bx_reader *reader, bx_alphabet alphabet, size_t max_title_bytes);
bx_status bx_fasta_next(bx_fasta *fasta);              /* sets name, description */
bx_status bx_fasta_piece(bx_fasta *fasta, bx_slice *piece);
/* Collect the rest of the current sequence. BX_LIMIT above max_letters. */
bx_status bx_fasta_read(bx_fasta *fasta, size_t max_letters, bx_buf *storage, bx_seq *out);
void bx_fasta_free(bx_fasta *fasta);

/* width 0: one line. Without quality: FASTA. */
bx_status bx_seq_write(const bx_seq *record, size_t width, FILE *out);
/* DNA or RNA only. out holds sequence.len bytes and must not overlap. */
bx_status bx_reverse_complement(bx_slice sequence, bx_alphabet alphabet, uint8_t *out);

/* Q2, used by both. Zero-initialize. */
bx_status bx_seq_stats_add(bx_seq_stats *stats, const bx_seq *record);
bx_status bx_seq_stats_piece(bx_seq_stats *stats, bx_slice piece);
bx_status bx_seq_stats_end(bx_seq_stats *stats);       /* ends a record given in pieces */
bx_status bx_seq_stats_merge(bx_seq_stats *into, const bx_seq_stats *from);
bx_status bx_seq_stats_summary(const bx_seq_stats *stats, bx_seq_summary *out);
void bx_seq_stats_free(bx_seq_stats *stats);
```

- **Statuses repeat.** Every status but `BX_OK` is terminal and repeats on all later
  calls, as in `bx_lines`. In nested FASTA loops, an error from a piece therefore
  comes back from the next `bx_fasta_next`. On any failure the record, title and
  piece are empty.
- **Exception:** `bx_fasta_piece` before the first record is `BX_INVALID` and
  changes nothing.
- **Pieces** are never empty, except for the one that ends a sequence. It repeats
  until the next record. Piece boundaries have no meaning. Letters before a bad
  byte come first, and the error on the next call, so the letters seen do not
  depend on the buffer size.
- **Leaving a sequence early** is allowed. `bx_fasta_next` reads and checks the rest.
- **Line numbers.** With `BX_SEQ_END` the line is the last one present. With
  `BX_LIMIT` the long line is the one after `line` for FASTQ, and `line` itself for
  a FASTA title.
- **The rejected byte** lets a caller explain an error. `bx` names `--alphabet rna` only
  when a U, in either case, was rejected in DNA.
- **Writing** checks the record first and writes nothing if reading it back would
  differ: an empty name, a space or tab in it, CR or LF in the title, a byte outside
  the "any" alphabet or quality range, or unequal lengths (`BX_INVALID`). It
  writes LF, a bare `+` and a space before the description. A `width` other than 0 for a
  record with quality is `BX_INVALID` too, and so is a quality without `has_quality`, which
  would be lost. An empty FASTA sequence gets no line.
- **Statistics.** A call that fails leaves all totals unchanged. Pieces join them only
  when their record ends. While a record is open, adding, merging and summarizing are
  `BX_INVALID`, because each would miss or split it. An empty piece opens nothing.
- **Reverse complement** keeps case and handles every ambiguity code. It returns
  `BX_INVALID` for a letter outside the alphabet. Reversing a read's quality is a
  separate, explicit step.

## Statistics

All counts are integers. Merging and order therefore cannot change a result.

| Value | Definition |
| --- | --- |
| Shortest, longest, mean length | Over all records, empty ones included. Mean is letters / records. |
| N50 | The largest length L such that records of length L or more hold at least half of all letters. 0 if there are records but no letters. |
| GC | (G + C) / (A + C + G + T + U), both cases. SeqKit divides by all letters. |
| Other letters | Accepted letters that are not A, C, G, T or U: the ambiguity codes. They are not errors. |
| Q20, Q30 | Share of bases with a score of at least 20, or 30. All quality values count only bases that have a score. |
| Mean error | Sum of count × 10^(−score/10), divided by bases. 94 literal weights, added from the highest score to the lowest. |
| Mean quality | −10 log10(mean error), over all bases, not the mean of scores or read averages. 50 bases at Q2 and 50 at Q40 give Q5, not Q21. |

A value with a zero denominator is undefined: `null` in JSON, `NA` in text. So are the
lengths without records and the scores without quality. A count that does not fit 64 bits is
`BX_OVERFLOW`. The summary returns `BX_FENV` in an unsupported rounding mode
([ADR 012](012-floating-point-environment.md)); counting and merging use only integers.

**Same bytes everywhere.** The mean error uses only basic operations and had the
same bits on macOS ARM64 and on glibc ARM64 and x86-64. `log10` did not. The library therefore
returns the mean error, and `bx` prints quality **with two decimals only**, in text
and JSON, folding −0 to 0. Other values follow the existing rule, 17 digits
in JSON and 15 in text.

## Commands

```sh
bx fastq stats reads.fq.gz --gzip --json
bx fasta stats genome.fa --alphabet dna
```

- `--alphabet`: `dna` (default) or `rna` for FASTQ; `dna`, `rna` or `protein` for
  FASTA, otherwise "any". GC and other letters appear only for DNA and RNA.
- JSON: `schema_version`, `records`, `letters`, `shortest`, `longest`,
  `mean_length`, `n50`; for DNA and RNA `gc`, `other_letters`; for FASTQ
  `lowest_score`, `highest_score`, `q20`, `q30`, `mean_error`, `mean_quality`.
  Shares are fractions from 0 to 1. Text shows the same values in the same order.
- The report appears only after the whole input is read and closed without error. In an
  unsupported rounding mode, `bx` exits 1 before it opens the input.
- `bx` sets no limit on a FASTQ record. Library callers cap `bx_lines`.
- `bx commands --json` lists the command as `"name":"fastq stats"`, after the existing
  entries, which do not change.

| Exit | Cause |
| --- | --- |
| 0 | The whole file is valid under the chosen alphabet |
| 1 | Allocation, overflow, unsupported rounding, or a title over the limit |
| 2 | Usage |
| 3 | `BX_MALFORMED`, damaged or cut gzip |
| 4 | Input or output failure |

```text
bx: reads.fq: record 3, line 12: sequence and quality lengths differ; FASTQ with wrapped lines is not supported
```

JSON errors add `record` and `line` to the existing `code` and `message`. Some
messages give a hint: `BX_SEQ_PLUS` and `BX_SEQ_LENGTH` say that wrapped FASTQ is not
supported, and a `U` in DNA names `--alphabet rna`. Damaged gzip has no record or line.

## Memory

- **FASTQ:** proportional to the longest record, about twice its bytes in the one
  case measured (68 MiB for 32 million bases, so 64 MiB of sequence and quality).
- **FASTA:** the reader's buffer and the longest title, whatever the sequence
  length. `bx` limits a title to 16 MiB (*judgment*), so that a damaged file or a
  small gzip file with one huge line cannot fill memory.
- **Statistics:** fixed tables and one entry per distinct length. *k* lengths
  need at least k(k−1)/2 letters, so 10^12 letters give at most 1.4 million.

## Why

- SeqKit `stats` and seqtk return exit 0 for cut files. SeqKit and seqtk read a
  FASTA file with CR-only endings as one empty record. samtools turns `1` into C.
- FASTQ on `bx_lines` reuses tested code. A dedicated scanner saved 17–19% CPU on
  short reads on macOS and 3–5% on Linux, and about 5% once bases are counted. The
  agreed limit was 20%.
- FASTA memory stayed at 1.7 MiB for one sequence of 250 million letters, on one
  line or in lines of 60.

## Alternatives

- **One status per cause.** Nine more codes in an enum shared by all modules.
- **Reuse `BX_INVALID`.** It already means a wrong argument, or a zlib mismatch. A
  caller could not tell its own mistake from a bad file.
- **Accept an empty last read without its line ending.** It gives no wrong data, but
  needs a special rule and hides a cut.
- **Count unknown letters instead of rejecting them.** Files with `.` would pass, but
  exit 0 would promise little.
- **Accept wrapped FASTQ.** The paper allows it and recommends against it. `@` and
  `+` are valid quality bytes, so errors become harder to locate.
- **Our own logarithm.** About 15 lines and the same bits everywhere tested. Two
  decimals from `log10` leave a chance of about 1 in 10^12 per report. Use our own
  if that is too much, or if the library should return quality.
- **Return whole FASTA sequences only.** Memory would grow with the chromosome.

## Consequences and migration

- No existing signature, flag, exit code or JSON field changes. Code that switches
  on every status needs one more case.
- Aligned FASTA with gaps, and DNA with `.`, can be checked only without
  `--alphabet`, so without GC. FASTQ with `.`, `-` or `*` cannot be summarized.
- The milestone's "otherwise exit 3" becomes 1, 3 or 4, as in the table.
- New public code needs the tests listed in the milestone, one for each cause.

**Revisit when** real files contain `.` or wrapped reads, a caller needs reading
without counting to be faster, a system prints a different mean error, or aligned
FASTA becomes a use case.

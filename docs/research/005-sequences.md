# Q1 — Reading FASTQ and FASTA

**Recommendation: keep the proposed contract, with changes.** Build FASTQ on
`bx_lines` and FASTA in pieces on `bx_reader`. Add one status, `BX_MALFORMED`,
with a cause, record and line in the iterator. The plan needs six corrections:
a lone CR in a title must be an error, "exit 3 for every failure" conflicts with
the other commands, the alphabet is missing from the interface, blank FASTA
lines need one rule, letters outside the alphabet should be errors, and FASTA
memory also includes the longest title. The maintainer accepted
[ADR 018](../decisions/018-sequences.md) on 2027-01-01.

- **Question:** the contract, interface and reports of
  [the milestone](../milestones/004-sequences.md). P01–P05, P07; G01, G03, G04, G09.
- **Alternatives:** the unchanged system; a dedicated FASTQ scanner; whole FASTA
  sequences in memory; `libm` or our own logarithm for quality.

## Rules and predictions, fixed before measuring

Correctness is a veto. Keep `bx_lines` unless a dedicated scanner uses at least
20% less CPU on short reads, beyond noise (the coordinator's threshold). Reject
FASTA pieces if memory grows with sequence length. Print a value only if its
bytes are equal on every system tried, or it uses only basic IEEE operations.
Limit: 45 minutes, 10 GB.

| Prediction | Result |
| --- | --- |
| A scanner saves 15–30% on short reads | Held on macOS (17–19%), wrong on Linux (3–5%) |
| Under 10% on long reads | Held |
| Checking bytes costs more than finding lines | Not measured |
| FASTA memory within 1 MiB of a tiny file | Held, within 0.1 MiB |
| One line at least 1.5× faster than lines of 60 | Held for reading alone (2.1×), wrong with counting (1.1×) |
| Each tool accepts something the plan rejects | Held |
| The FASTQ paper allows wrapped lines and does not mention empty reads | Held |
| The paper, or real files, show `.` as a base | Wrong for the paper; no evidence found for files |
| No tool rejects blank FASTA lines | Wrong: `samtools faidx` does inside a sequence |
| `log10` differs between macOS and glibc, but not at two decimals | Held |

## Setup

`c635221`, clean. Apple M1, 16 GB, macOS 27, Apple Clang 21, `-O2 -g
-ffp-model=strict`. Linux: ARM64 containers from local images, no network: Debian
13 with GCC 14 and glibc 2.41, Debian 12 with GCC 12.2 and glibc 2.36, Ubuntu
22.04 with glibc 2.35. **Poor timing conditions:** battery, load 13–38 from other
work, 17 of 18.4 GB swap in use. Files were warm.

Fixtures come from one C program with SplitMix64, seed 7: 900,000 reads of 150
bases (314 MB); 10,000 reads of 654 to 281,393 bases, mean 16,542 (331 MB); one
sequence of 250 million letters, on one line and in lines of 60; and its first
1,000 letters.

## The contract against published sources

- **[Cock et al. 2010](https://www.ebi.ac.uk/europepmc/webservices/rest/PMC2847217/fullTextXML)**,
  passages on the format and its test cases, from the open full text. Sequences
  "can be line wrapped", but it recommends four lines. It calls IUPAC codes
  "wise", says that lower case or a gap "may make sense", and forbids spaces and
  tabs. Quality is ASCII 33–126. Parsers should accept LF and CRLF, and reject
  cut reads, unequal lengths and bad quality bytes. Text after `+` is optional
  and was originally a full repeat of the title. I found nothing on empty reads,
  blank lines or `.`.
- **[Nucleotide codes](https://iubmb.qmul.ac.uk/misc/naseq.html)** (NC-IUB): A C G
  T/U and R Y S W K M B D H V N. Lower case is equivalent. Gap is not a code.
- **Amino acids:** the [1983 rules](https://iupac.qmul.ac.uk/AminoAcid/A2021.html)
  give 20 letters, B, Z, X and U. The committee later
  [added O](https://iubmb.qmul.ac.uk/newsletter/2009.html), and the
  [INSDC table](https://www.insdc.org/submitting-standards/feature-table/) lists J.
  **Together they use all 26 letters**, so a protein check finds only digits and
  punctuation. None defines `*` for stop, which is a file convention. The three
  pages other than O were read through an automatic extract.
- **Test files:** 59 FASTQ files in Biopython's `Tests/Quality`. The prototype
  rejected all 22 `error_*` files. Of the other 37 it rejected only
  `longreads_original_sanger`, `tricky` and `wrapping_original_sanger`, which wrap
  lines. In `wrapping_original_sanger` only the quality is wrapped, so the error
  is "lengths differ" on line 4. That message should mention wrapped lines too.
  `misc_rna_original_sanger` needs the RNA alphabet.

## What the tools do

SeqKit 2.4.0, seqtk 1.3-r117-dirty and samtools 1.25 on files of a few lines.
"ok" means accepted with exit 0. "0!" means an error message, or lost data, with
exit 0. The plan's four-row table was confirmed.

| FASTQ | SeqKit `stats` | SeqKit `seq` | seqtk `seq` | samtools `import` | Proposed |
| --- | --- | --- | --- | --- | --- |
| Last quality cut, or quality too long | 0! | 255 | 0! drops it | 1 | error |
| First quality short, second read intact | 0! | 255 | 0! drops both | 1 | error |
| Space or DEL in quality | ok | ok | ok | ok | error |
| `+other`, or only the description differs | ok | ok | ok | ok | error, ok |
| No final line ending, CRLF, repeated names | ok | ok | ok | ok | ok |
| Empty file | ok | ok | ok | 1 | ok |
| Empty read, then another | ok | ok | written as FASTA | ok | ok |
| Empty read, quality line missing at the end | ok | ok | written as FASTA | 1 | error |
| Sequence over several lines | ok | ok | ok | ok | error |
| Blank line between or after records | ok | ok | ok | 1 | error |
| Text before the first record | 0! | 255 | 0! skips it | 1 | error |
| Empty name | 0! counts 0 letters | 0! | ok | ok, name `*` | error |
| Space or control byte in sequence | ok | ok | ok | 1 | error |
| `.`, `*` or `-` in sequence | ok | ok | ok | 1 | error |
| Lone CR, `1`, `U` in sequence | ok | ok | ok | 0! becomes N, C, T | error |

| FASTA | SeqKit `stats` | seqtk `seq` | samtools `faidx` | Proposed |
| --- | --- | --- | --- | --- |
| No final line ending, CRLF, several lines | ok | ok | ok | ok |
| Empty file | ok | ok | 1 | ok |
| Empty sequence, then another | ok | ok | 0! not in the index | ok |
| Empty last sequence | ok | ok | 1 | ok |
| Blank line first, between or at the end | ok | ok | ok | ok |
| Blank line inside a sequence | ok | ok | 1 | ok |
| Only blank lines | 0! counts 1 record | ok | 1 | ok, 0 records |
| Text before the first record | 0! | 0! skips it | 1 | error |
| Empty name | 0! counts 0 letters | ok | ok | error |
| Space, control byte, lone CR, `>` or digit in a sequence | ok, counted | ok | ok | error |
| **File with CR-only line endings** | **0! one empty record** | **0! same** | 1 | error |

The last row is a gap in the plan. `>r1\rACGT\r>r2\rGG\r` is one long title, so all
sequence is lost without an error. Rejecting CR in a title finds it. Other control
bytes must stay: some protein databases separate joined titles with byte 1.

A UTF-8 byte order mark before the first record is an error; SeqKit and seqtk skip it.

## Prototypes and correctness

Both FASTQ prototypes check the same bytes and give the same record, line and
cause. One reads `bx_lines` and copies title and sequence once. The scanner
borrows a whole record from the chunk and copies only across chunks. FASTA uses
`bx_reader`, copies the title and borrows each piece.

A separate Python model gave the expected bytes, status, record, line and cause.

- macOS: 3,000 random and mutated files (seed 1), 22,340 runs with chunks of 1, 2,
  two random sizes and 65,536 bytes: no mismatch. 300 more (seed 2) under ASan and
  UBSan, and 600 more (seed 5) on Linux: none. Every cause occurred in each series.
- **FASTA chunks:** the same runs cover CRLF split between chunks, `>` as the first
  byte of a chunk, and lone CR. One rule is needed: return the good letters before
  a bad byte as a piece, and the error on the next call. Otherwise the letters a
  caller sees before an error depend on the buffer size.
- **Errors repeat:** the test program ignored the status of the piece call, as the
  plan's loop does in effect. The next record call always returned the error. 4,500 runs that
  left every second record unread found all 1,344 errors, including those in
  records they skipped.
- **Cuts:** valid FASTQ with empty and normal reads, LF and CRLF, cut at every
  byte: 2,016 runs, no mismatch.

## FASTQ on `bx_lines` or a scanner

CPU seconds, median [range], after checking that all fields hash equal. A/B and
B/A alternate; "repeated" is the `bx_lines` version again. 21 rounds on macOS for
short reads, 7 for long, 9 on Linux. "Counting" adds letter and score counts.

| | `bx_lines` | Repeated | Scanner | Change |
| --- | --- | --- | --- | --- |
| Short, file | .159 [.155, .190] | .157 | .129 [.128, .139] | −19% |
| Short, pipe | .161 [.160, .166] | .161 | .134 [.132, .139] | −17% |
| Short, file, counting | .516 [.509, .560] | .513 | .491 [.488, .506] | −5% |
| Long, file | .103 [.097, .161] | .101 | .108 [.099, .142] | +5% |
| Long, pipe | .096 [.095, .097] | .096 | .097 [.095, .098] | +1% |
| Long, file, counting | .332 [.311, .338] | .331 | .332 [.320, .405] | 0% |
| Linux, short, file | .301 [.260, 1.315] | .294 | .292 [.239, .641] | −3% |
| Linux, short, pipe | .278 [.255, .331] | .285 | .265 [.239, .319] | −5% |

- An earlier series of 7 rounds under higher load gave −9% and −16% for short reads.
  Short reads took 17% fewer cycles and 12% fewer instructions with the scanner.
- **Keep `bx_lines`.** The gain is real on macOS but below the rule, and about 5%
  once the reads are counted. It is close to 20%, so this rests on the threshold.
- Throughput on macOS: 1,976 MB/s read and 609 MB/s with counting, short reads.
- Peak RSS: 1.7 MiB for short reads and 2.7 MiB for long ones (scanner 2.3). One
  read of 32 MiB took 68 MiB with either.

## FASTA in pieces

CPU seconds with counting, and peak RSS of the whole process, 7 rounds.

| | File, CPU | Pipe, CPU | RSS, MiB |
| --- | --- | --- | --- |
| 1,000 letters | .003 | .002 | 1.6 |
| 250 million, one line | .345 [.322, .375] | .334 | 1.6–1.7 |
| 250 million, lines of 60 | .384 [.382, .432] | .384 | 1.7 |

Counts were equal for both layouts, for file and pipe, and for buffers of 4 KiB to 1 MiB.
For comparison only, one run each on the single line: seqtk `comp` used 242 MiB and
SeqKit `stats` 861 MiB. RSS includes the program, stdio and the 64 KiB buffer, but not
the file cache. The title is the one part that grows, so it needs a limit.

## Printed results

A standalone program builds 200,000 score tables with counts up to about 2^44. It
prints the mean error and its quality, as hexadecimal and as decimal text.

| | macOS and glibc 2.35, 2.36, 2.41, all ARM64 |
| --- | --- |
| Mean error, counts times a table of 94 literals, fixed order | same bits |
| Quality from our own logarithm of basic operations | same bits |
| Quality from `log10` | last bits differ between macOS and glibc |
| `log10` against our own, two decimals | equal for all tables; largest gap 1.4e-14 |

- `-O0`, the project's flags and `-O3 -ffp-contract=off` agree. **Contraction
  (`-std=gnu17 -ffp-contract=fast`) changed the mean error** on both systems. The project's flags
  prevent it, and [ADR 012](../decisions/012-floating-point-environment.md)
  already forbids unsafe optimizations.
- **Physical x86-64 agrees.** The coordinator ran the same program on an Intel Core
  i7-12700 with glibc 2.44, GCC 16.2.1 and Clang 23.1.5. All four builds with each
  compiler, contraction included, gave the same mean error bits, and `log10` agreed
  at two decimals for all tables. These builds did not target a CPU with fused
  multiply-add, so contraction had nothing to change.
- A difference at two decimals needs a value within about 1e-14 of a rounding
  boundary. That is a chance of about 1 in 10^12 per report, not a proof.
- The plan's example holds. For 50 bases at Q2 and 50 at Q40, `seqkit fx2tab -q`
  gives 5.01 and `samtools stats` 21.0.

**Definitions that differ from the tools.** For `GCNNSRYKAT` SeqKit prints GC 20%:
it divides by all letters. The plan divides by A, C, G, T and U, which gives 50%.
N50 of 4, 3, 1 is 4 in SeqKit, so reaching exactly half is enough. We adopt that.

## Answers to the gaps

| Gap | Recommendation and reason | Overturned by |
| --- | --- | --- |
| 1. `@r\n\n+\n` at the end | Error. It is what `bx_lines` gives with no special rule: the fourth line does not exist. samtools agrees; SeqKit and seqtk accept. Accepting would not give wrong data either, since a quality for no bases is known. This is strictness, not a correctness need. *Judgment.* | A real writer that omits that line ending |
| 2. Blank FASTA lines | Ignore everywhere, also before the first record. Only `faidx` objects, because its index needs equal lines. A line with a space is an error. | Evidence that blank lines mark damage |
| 3. Other letters | Reject. Then "valid" means something, and the report's "other letters" are exactly the ambiguity codes. samtools rejects `.`, `*` and `-`, and silently changes `1` to C. [SAM](https://github.com/samtools/hts-specs) itself allows `.`. How common `.` is in real files is **unknown**. | Maintainer files that contain `.` |
| 3b. FASTA without `--alphabet` | Letters, `*`, `-` and `.`. This still catches spaces, digits, `>` and CR. | Users of formats with digits |
| 4. Exit codes | Keep 1, 3 and 4 as in [the command line guide](../cli.md). A failed read is not invalid input. | – |
| 5. Lost errors | Every status but `BX_OK` repeats. Leaving a sequence early is allowed: the next call checks and skips the rest. | – |

**Other gaps in the plan**

- `bx_fastq_init(&lines)` takes no alphabet, so the library could not check letters.
- A FASTA cut inside a title is also undetectable, not only inside a sequence.
- "One entry per distinct length" has a bound: *k* lengths need at least
  k(k−1)/2 letters, so 10^12 letters allow at most 1.4 million entries (calculated).
- `BX_INVALID` cannot report a bad file: it already means a wrong argument, and a
  zlib mismatch when reading gzip.

## Limits

- **Unmeasured:** real reads; how common `.` or wrapped FASTQ is;
  gzip input; allocation failure; fuzzing; merging and N50 memory; cold files.
- The gain of the scanner was measured on a busy laptop and in a virtual machine.
  The last macOS series (short, pipe, counting) overlapped with another of our
  runs and is left out.
- Tool behaviour is from installed versions and single small files.
- PubMed Central showed a browser check, so the paper was read from Europe PMC. Its
  supplementary test files were not fetched; Biopython's files were used.
- Prototypes and raw samples are disposable and not committed.

**Next:** Q2 should turn the random model, the cut
test and the cause table into permanent tests.

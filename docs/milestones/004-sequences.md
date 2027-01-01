# FASTQ and FASTA

Read, check and summarize sequence files from the library and `bx`. This is the
first biological format, so it also fixes how biox represents a sequence. Use the
[workflow](../workflow.md) for individual assignments. **Plan approved
2027-01-01; Q1 is next.** ADR 018 still needs its own approval.

**Outcome.** A C program can iterate over FASTQ reads and FASTA sequences of any
length, and trust that a damaged file is an error. `bx fastq stats` and
`bx fasta stats` check a whole file and report on it, from a file or stdin, plain or
with `--gzip`.

**Excluded.** Trimming and filtering reads, read pairs, format conversion,
k-mers, alignment, translation, FASTA indexes and regions, intervals, BED, VCF, BAM,
multithreading, format detection, and multi-line FASTQ.

## Why strict reading matters

Small files tried on 2027-01-01 with SeqKit 2.4.0, seqtk 1.3 and samtools 1.25:

| Input | SeqKit `stats` | seqtk `seq` | samtools `import` |
| --- | --- | --- | --- |
| Last quality line cut short | error message, **exit 0** | drops the read, exit 0 | exit 1 |
| First quality one byte short, second read intact | error message, **exit 0** | **drops both reads**, exit 0 | exit 1 |
| Space inside a quality string | accepted | accepted | accepted |
| `+other` after a read named `r1` | accepted | accepted | accepted |

`seqkit seq` does exit with an error on the cut file. A script that checks only exit
codes can therefore miss lost reads, depending on the tool. These are single
observations of installed versions, not a survey.

## Proposed contract

Q1 tests these proposals. ADR 018 then settles them.

### How a sequence is represented

| Concept | Proposal |
| --- | --- |
| Record | `bx_seq`: name, description, sequence, quality, and whether quality is present. An empty quality differs from none. |
| Name | Text after `@` or `>` up to the first space or tab. The rest is the description. Both are bytes. |
| Sequence | The original bytes without line endings. Case, `N` and other ambiguity codes, gaps and `*` are kept. |
| Alphabet | DNA, RNA or protein, chosen by the caller and never guessed. Without one, only the characters are checked. |
| Quality | The original bytes, `!` to `~`, read as Phred+33. Conversion to a number is a separate call. |
| Ownership | A record is borrowed until the next read. A record spans several lines, so its parts may be copied once into storage that is reused. |

Phred+64, used by some Illumina files before 2011, looks like very high Phred+33 scores.
biox does not guess: it reports the lowest and highest score, so that it can be seen.

### What is accepted

| Case | FASTQ | FASTA |
| --- | --- | --- |
| No final line ending, CRLF, a file with no records | accept | accept |
| Empty sequence | accept: trimming tools write them | accept |
| Sequence over several lines | error that names the cause | accept |
| Blank line between or after records | error | accept |
| Text before the first record, or an empty name | error | error |
| Space or control byte in a sequence | error | error |
| Sequence and quality lengths differ, or the file ends inside a record | error | does not apply |
| Name after `+` differs from the name after `@` | error | does not apply |
| Repeated names | not checked: that would need memory for every name | same |

An error gives the record number, line number and reason. A FASTA file cut inside a
sequence is still valid FASTA, so that cut cannot be detected; a cut gzip file can.

### Library interface

Names are provisional.

```c
/* FASTQ: one whole read at a time. */
bx_fastq reads = bx_fastq_init(&lines);
while ((status = bx_fastq_next(&reads)) == BX_OK)
    use(reads.record.name, reads.record.sequence, reads.record.quality);
bx_fastq_free(&reads);

/* FASTA: a record may be a whole chromosome, so its sequence comes in pieces. */
bx_fasta fasta = bx_fasta_init(&reader, max_name_bytes);
while ((status = bx_fasta_next(&fasta)) == BX_OK)
    while ((status = bx_fasta_piece(&fasta, &piece)) == BX_OK && piece.len)
        use(fasta.name, piece);
bx_fasta_free(&fasta);
```

- `bx_fasta_read` collects a whole sequence, up to a limit that the caller sets.
- `bx_seq_write` writes a record as FASTQ or FASTA. Reading it back gives the same record.
- `bx_reverse_complement` works on DNA or RNA in memory, keeps case and handles all
  ambiguity codes. Reversing a read's quality is a separate, explicit step.
- `bx_seq_stats` adds records or pieces and can be merged, like `bx_moments`.

### Commands

```sh
bx fastq stats reads.fq.gz --gzip --json
bx fasta stats genome.fa --alphabet dna
```

Both read and check everything before printing, so **exit 0 means that the whole file is
valid**. Otherwise they print no report and exit 3. There is no separate check command.

| Report | FASTQ | FASTA |
| --- | --- | --- |
| Records, letters, shortest, longest and mean length, N50 | yes | yes |
| GC share of A, C, G, T and U, and the number of other letters | yes | with `--alphabet dna` or `rna` |
| Lowest and highest score, share of bases at Q20 and Q30, mean error | yes | no |

- FASTQ is DNA unless `--alphabet rna` is given.
- **Mean quality comes from the mean error probability.** For 50 bases at Q2 and 50 at
  Q40, averaging scores gives Q21. The mean error gives Q5, which is what the reads
  are worth.
- The command groups `fastq` and `fasta` leave room for later actions, such as
  fetching a region. Reverse complement stays in the library until then.

**Memory.** FASTQ: the longest read. FASTA `stats`: fixed, whatever the sequence length.
Both add one entry per distinct length for N50. Letters and scores are counted in fixed
tables of integers, so results do not depend on the order of the reads.

## Q1 — Research and decision

Follow the [research protocol](../research/README.md); report as
`docs/research/005-sequences.md`, then draft ADR 018. Scratch prototypes only. Limit:
45 minutes of worker time. The maintainer accepts the ADR before Q2 starts.

- Check the contract against the FASTQ paper by Cock et al. (2010), the published
  IUPAC codes, and what SeqKit, seqtk and samtools do.
- Build FASTQ on `bx_lines`, or on a scanner of its own? Measure both on short and
  long reads. Keep `bx_lines` unless the gain is clear.
- Test the FASTA interface on one 250-million-letter sequence, both on a single line
  and in lines of 60.
- Settle new status codes, how an error names its cause, and whether `bx_seq` suits
  both formats or FASTA needs its own record.
- Check that printed results are the same on every system. `log10` may differ in the
  last digit.

## Q2 — FASTQ

Library, tests, `bx fastq stats` and documentation.

## Q3 — FASTA

Library, tests, `bx fasta stats`, reverse complement and documentation.

For both, separate implementation from review. Keep help, `bx commands --json`, JSON
errors and both guides in sync.

## Acceptance checks for Q2 and Q3

- **Correct:** results equal an independent Python model on random files, and SeqKit
  and samtools on valid files where the definitions agree. Explain every difference.
- **Strict:** every row of the contract has a test with its exact record, line and reason.
- **Cut files (FASTQ):** cut a file at every byte. Each result is an error, or exactly
  the complete reads before the cut.
- **Chunks (G03):** results do not depend on buffer size, or on file, pipe or gzip input.
- **Round trip:** read, write and read again gives the same records. The reverse
  complement of a reverse complement is the original, except that DNA input with `U`
  is an error.
- **Memory (G04):** peak memory stays flat for FASTA as one sequence grows, and for
  FASTQ as the number of reads grows.
- **Failures (G08):** fail every new allocation, read and write.
- **Safety:** sanitizers and one fuzz target per format.
- **Unchanged:** existing commands give identical results.

## Q4 — Checkpoint

- All CI jobs pass, plus fuzzing and a run on physical x86-64.
- Compare time, CPU and peak memory with SeqKit and seqtk on equal work, per G09. Check
  results first. No speed target is set.
- Try both commands on the maintainer's own files, if available. They stay out of Git.
- Record worker time and maintainer interventions. The maintainer decides whether to
  close, and whether to release 0.2.0.

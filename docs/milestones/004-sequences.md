# FASTQ and FASTA

Read, check and summarize sequence files from the library and `bx`. This is the
first biological format, so it also fixes how biox represents a sequence. Use the
[workflow](../workflow.md) for individual assignments. **Plan approved
2027-01-01.** Q1 and Q2 are done and ADR 018 is accepted. Q3 is next and needs its own brief.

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

## Contract

[ADR 018](../decisions/018-sequences.md), accepted 2027-01-01, settles the contract,
library interface, statistics, commands and exit codes. It replaces the proposals that
[Q1](../research/005-sequences.md) tested.

## Q1 — Research and decision (done)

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

## Q2 — FASTQ (done)

Library, tests, `bx fastq stats` and documentation. Integrated 2027-01-02 at `348b6ca`.
The statistics functions for pieces and the FASTA output of `bx_seq_write` are ready for Q3.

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

/* FASTQ reading, sequence writing and sequence statistics (ADR 018).

   fastq             one case per row of the contract, and how calls fail
   fastq model FILE  compare with the cases from fastq_model.py

   tests/alloc.c fails allocations and writes, tests/fenv.c changes rounding and
   tests/cli_fastq.py runs bx. */
#include "biox.h"

#include <assert.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

/* A plain initializer, because a compound literal is not a constant expression:
   GCC reports one in a static table. */
#define BYTES(s) {(const uint8_t *)(s), sizeof(s) - 1}
#define S(s) ((bx_slice)BYTES(s))

/* ---- Input from memory in pieces of an exact size */

typedef struct {
    bx_slice left;
    size_t reads, last; /* reads so far, and how many succeed */
    bx_status end;      /* what follows them */
} memory;

static bx_status memory_read(void *context, void *scratch, size_t capacity, bx_slice *chunk)
{
    memory *m = context;
    *chunk = (bx_slice){0};
    ++m->reads;
    if (m->reads > m->last)
        return m->end;
    if (!m->left.len)
        return BX_EOF;
    size_t n = m->left.len < capacity ? m->left.len : capacity;
    memcpy(scratch, m->left.data, n);
    *chunk = (bx_slice){scratch, n};
    m->left.data += n;
    m->left.len -= n;
    return BX_OK;
}

typedef struct {
    memory source;
    bx_reader reader;
    bx_lines lines;
    bx_fastq reads;
} input;

static uint8_t scratch[65536];

static void open_memory(input *in, bx_slice data, bx_alphabet alphabet, size_t size, size_t max_line)
{
    in->source = (memory){.left = data, .last = SIZE_MAX};
    in->reader = (bx_reader){.scratch = scratch, .capacity = size, .source = memory_read,
                             .context = &in->source};
    in->lines = bx_lines_init(&in->reader, max_line);
    in->reads = bx_fastq_init(&in->lines, alphabet);
}

static void close_memory(input *in)
{
    bx_fastq_free(&in->reads);
    assert(bx_fastq_next(&in->reads) == BX_EOF && !in->reads.record.name.len);
    bx_lines_free(&in->lines);
}

static int is_empty(const bx_seq *record)
{
    return !record->name.len && !record->description.len && !record->sequence.len &&
           !record->quality.len && !record->has_quality;
}

/* A failure repeats, changes nothing and reads nothing. */
static void check_repeats(input *in, bx_status status)
{
    bx_fastq before = in->reads; /* compared, never used */
    size_t used = in->source.reads;
    for (int i = 0; i < 2; ++i) {
        assert(bx_fastq_next(&in->reads) == status && in->reads.status == status);
        assert(is_empty(&in->reads.record) && in->source.reads == used);
        assert(in->reads.number == before.number && in->reads.line == before.line);
        assert(in->reads.error == before.error && in->reads.byte == before.byte);
        assert((status == BX_MALFORMED) == (in->reads.error != BX_SEQ_NONE));
    }
}

/* ---- The contract */

typedef struct {
    const char *name;
    bx_slice data;
    bx_alphabet alphabet;
    bx_seq_error error;
    uint64_t record, line;
    uint8_t byte;
} contract;

#define DNA BX_ALPHABET_DNA
#define RNA BX_ALPHABET_RNA
#define OK_READ "@a\nA\n+\nI\n" /* so that record and line are not those of the start */

static const contract rows[] = {
    /* Accepted: record is the number of reads and line the number of lines. */
    {"no final line ending", BYTES("@r\nAC\n+\nII"), DNA, BX_SEQ_NONE, 1, 4, 0},
    {"CRLF", BYTES("@r d\r\nAC\r\n+\r\nII\r\n"), DNA, BX_SEQ_NONE, 1, 4, 0},
    {"LF and CRLF mixed", BYTES("@r\nAC\r\n+\nII\r\n@s\r\nA\n+s\r\nI\n"), DNA, BX_SEQ_NONE, 2, 8, 0},
    {"empty file", BYTES(""), DNA, BX_SEQ_NONE, 0, 0, 0},
    {"empty sequence", BYTES("@r\n\n+\n\n" OK_READ), DNA, BX_SEQ_NONE, 2, 8, 0},
    {"empty sequence last", BYTES(OK_READ "@r\n\n+\n\n"), DNA, BX_SEQ_NONE, 2, 8, 0},
    {"empty sequence, CRLF", BYTES("@r\r\n\r\n+\r\n\r\n"), DNA, BX_SEQ_NONE, 1, 4, 0},
    {"repeated names", BYTES(OK_READ OK_READ), DNA, BX_SEQ_NONE, 2, 8, 0},
    {"bare +", BYTES("@r d\nA\n+\nI\n"), DNA, BX_SEQ_NONE, 1, 4, 0},
    {"+ with the same title", BYTES("@r d\nA\n+r d\nI\n"), DNA, BX_SEQ_NONE, 1, 4, 0},
    {"+ with another description", BYTES("@r d\nA\n+r\te\nI\n"), DNA, BX_SEQ_NONE, 1, 4, 0},
    {"control bytes in a title", BYTES("@r\0\1\177 \2\0\nA\n+r\0\1\177\nI\n"), DNA, BX_SEQ_NONE, 1, 4, 0},
    {"quality from ! to ~", BYTES("@r\nAC\n+\n!~\n"), DNA, BX_SEQ_NONE, 1, 4, 0},
    {"quality starting with @ or +", BYTES("@r\nAC\n+\n@+\n@s\nAC\n+\n+@\n"), DNA, BX_SEQ_NONE, 2, 8, 0},
    {"all of DNA", BYTES("@r\nACGTRYSWKMBDHVNacgtryswkmbdhvn\n+\nIIIIIIIIIIIIIIIIIIIIIIIIIIIIII\n"),
     DNA, BX_SEQ_NONE, 1, 4, 0},
    {"all of RNA", BYTES("@r\nACGURYSWKMBDHVNacguryswkmbdhvn\n+\nIIIIIIIIIIIIIIIIIIIIIIIIIIIIII\n"),
     RNA, BX_SEQ_NONE, 1, 4, 0},

    /* Rejected. */
    {"sequence over several lines", BYTES(OK_READ "@r\nAC\nGT\n+\nIIII\n"), DNA, BX_SEQ_PLUS, 2, 7, 0},
    {"only the quality wrapped", BYTES(OK_READ "@r\nACGT\n+\nII\nII\n"), DNA, BX_SEQ_LENGTH, 2, 8, 0},
    {"blank line first", BYTES("\n" OK_READ), DNA, BX_SEQ_START, 1, 1, 0},
    {"blank line between", BYTES(OK_READ "\n" OK_READ), DNA, BX_SEQ_START, 2, 5, 0},
    {"blank line last", BYTES(OK_READ "\n"), DNA, BX_SEQ_START, 2, 5, 0},
    {"blank CRLF line last", BYTES(OK_READ "\r\n"), DNA, BX_SEQ_START, 2, 5, 0},
    {"blank line before the sequence", BYTES(OK_READ "@r\n\nAC\n+\nII\n"), DNA, BX_SEQ_PLUS, 2, 7, 0},
    {"blank line before +", BYTES(OK_READ "@r\nAC\n\n+\nII\n"), DNA, BX_SEQ_PLUS, 2, 7, 0},
    {"blank line before the quality", BYTES(OK_READ "@r\nAC\n+\n\nII\n"), DNA, BX_SEQ_LENGTH, 2, 8, 0},
    {"text before the first record", BYTES("text\n" OK_READ), DNA, BX_SEQ_START, 1, 1, 0},
    {"FASTA", BYTES(">r\nAC\n"), DNA, BX_SEQ_START, 1, 1, 0},
    {"byte order mark", BYTES("\xef\xbb\xbf" OK_READ), DNA, BX_SEQ_START, 1, 1, 0},
    {"empty name", BYTES(OK_READ "@\nA\n+\nI\n"), DNA, BX_SEQ_NAME, 2, 5, 0},
    {"empty name before a space", BYTES(OK_READ "@ r\nA\n+\nI\n"), DNA, BX_SEQ_NAME, 2, 5, 0},
    {"empty name before a tab", BYTES(OK_READ "@\tr\nA\n+\nI\n"), DNA, BX_SEQ_NAME, 2, 5, 0},
    {"CR in a name", BYTES(OK_READ "@r\rs\nA\n+\nI\n"), DNA, BX_SEQ_TITLE, 2, 5, 0},
    {"CR in a description", BYTES(OK_READ "@r \rs\nA\n+\nI\n"), DNA, BX_SEQ_TITLE, 2, 5, 0},
    {"CR before CRLF", BYTES(OK_READ "@r\r\r\nA\n+\nI\n"), DNA, BX_SEQ_TITLE, 2, 5, 0},
    {"empty name, CRLF", BYTES(OK_READ "@\r\nA\n+\nI\n"), DNA, BX_SEQ_NAME, 2, 5, 0},
    {"only a CR as the name", BYTES(OK_READ "@\r \nA\n+\nI\n"), DNA, BX_SEQ_TITLE, 2, 5, 0},
    {"CR and an empty name", BYTES(OK_READ "@ x\ry\nA\n+\nI\n"), DNA, BX_SEQ_TITLE, 2, 5, 0},
    {"CR-only line endings", BYTES("@r\rA\r+\rI\r"), DNA, BX_SEQ_TITLE, 1, 1, 0},
    {"CR in the + line", BYTES(OK_READ "@r\nA\n+r \r.\nI\n"), DNA, BX_SEQ_TITLE, 2, 7, 0},
    {"CR in the + line and another name", BYTES(OK_READ "@r\nA\n+s\r.\nI\n"), DNA, BX_SEQ_TITLE, 2, 7, 0},
    {"only CRs after +", BYTES(OK_READ "@r\nA\n+\r\r\nI\n"), DNA, BX_SEQ_TITLE, 2, 7, 0},
    {"U in DNA", BYTES(OK_READ "@r\nAUT\n+\nIII\n"), DNA, BX_SEQ_LETTER, 2, 6, 'U'},
    {"u in DNA", BYTES(OK_READ "@r\nAu1\n+\nIII\n"), DNA, BX_SEQ_LETTER, 2, 6, 'u'},
    {"T in RNA", BYTES("@r\nACT\n+\nIII\n"), RNA, BX_SEQ_LETTER, 1, 2, 'T'},
    {"gap", BYTES(OK_READ "@r\nA-\n+\nII\n"), DNA, BX_SEQ_LETTER, 2, 6, '-'},
    {"dot", BYTES(OK_READ "@r\nA.\n+\nII\n"), DNA, BX_SEQ_LETTER, 2, 6, '.'},
    {"star", BYTES(OK_READ "@r\nA*\n+\nII\n"), DNA, BX_SEQ_LETTER, 2, 6, '*'},
    {"space in a sequence", BYTES(OK_READ "@r\nA C\n+\nIII\n"), DNA, BX_SEQ_LETTER, 2, 6, ' '},
    {"lone CR in a sequence", BYTES(OK_READ "@r\nA\rC\n+\nIII\n"), DNA, BX_SEQ_LETTER, 2, 6, '\r'},
    {"cut inside the CRLF of a sequence", BYTES(OK_READ "@r\r\nA\r"), DNA, BX_SEQ_LETTER, 2, 6, '\r'},
    {"NUL in a sequence", BYTES(OK_READ "@r\nA\0\n+\nII\n"), DNA, BX_SEQ_LETTER, 2, 6, 0},
    {"high byte in a sequence", BYTES(OK_READ "@r\nA\xff\n+\nII\n"), DNA, BX_SEQ_LETTER, 2, 6, 0xff},
    {"other name after +", BYTES(OK_READ "@r d\nA\n+s d\nI\n"), DNA, BX_SEQ_PLUS_NAME, 2, 7, 0},
    {"longer name after +", BYTES(OK_READ "@r\nA\n+rr\nI\n"), DNA, BX_SEQ_PLUS_NAME, 2, 7, 0},
    {"shorter name after +", BYTES(OK_READ "@rr\nA\n+r\nI\n"), DNA, BX_SEQ_PLUS_NAME, 2, 7, 0},
    {"empty name after +", BYTES(OK_READ "@r d\nA\n+ d\nI\n"), DNA, BX_SEQ_PLUS_NAME, 2, 7, 0},
    {"only a tab after +", BYTES(OK_READ "@r\nA\n+\t\nI\n"), DNA, BX_SEQ_PLUS_NAME, 2, 7, 0},
    {"space in quality", BYTES(OK_READ "@r\nAC\n+\nI \n"), DNA, BX_SEQ_QUALITY, 2, 8, ' '},
    {"DEL in quality", BYTES(OK_READ "@r\nAC\n+\nI\177\n"), DNA, BX_SEQ_QUALITY, 2, 8, 0x7f},
    {"lone CR in quality", BYTES(OK_READ "@r\nAC\n+\n\rI\n"), DNA, BX_SEQ_QUALITY, 2, 8, '\r'},
    {"bad byte and bad length", BYTES(OK_READ "@r\nAC\n+\nIII \n"), DNA, BX_SEQ_QUALITY, 2, 8, ' '},
    {"quality too short", BYTES(OK_READ "@r\nAC\n+\nI\n" OK_READ), DNA, BX_SEQ_LENGTH, 2, 8, 0},
    {"quality too long", BYTES(OK_READ "@r\nAC\n+\nIII\n"), DNA, BX_SEQ_LENGTH, 2, 8, 0},
    {"ends after the title", BYTES(OK_READ "@r"), DNA, BX_SEQ_END, 2, 5, 0},
    {"ends after the sequence", BYTES(OK_READ "@r\nA\n"), DNA, BX_SEQ_END, 2, 6, 0},
    {"ends after +", BYTES(OK_READ "@r\nA\n+\n"), DNA, BX_SEQ_END, 2, 7, 0},
    {"empty read without its last line ending", BYTES(OK_READ "@r\n\n+\n"), DNA, BX_SEQ_END, 2, 7, 0},
};

static void check_contract(void)
{
    static const size_t sizes[] = {1, 2, 3, 7, sizeof scratch};
    for (size_t i = 0; i < sizeof rows / sizeof *rows; ++i) {
        const contract *row = &rows[i];
        for (size_t k = 0; k < sizeof sizes / sizeof *sizes; ++k) {
            input in;
            open_memory(&in, row->data, row->alphabet, sizes[k], SIZE_MAX);
            uint64_t whole = 0;
            bx_status status;
            while ((status = bx_fastq_next(&in.reads)) == BX_OK)
                ++whole;
            const bx_fastq *r = &in.reads;
            int valid = row->error == BX_SEQ_NONE;
            if (status != (valid ? BX_EOF : BX_MALFORMED) || r->error != row->error ||
                r->number != row->record || r->line != row->line || r->byte != row->byte ||
                whole != (valid ? row->record : row->record - 1)) {
                fprintf(stderr, "%s, %zu bytes at a time: %s, %s, record %" PRIu64 ", line %" PRIu64
                        ", byte %d\n", row->name, sizes[k], bx_status_string(status),
                        bx_seq_error_string(r->error), r->number, r->line, r->byte);
                abort();
            }
            check_repeats(&in, status);
            close_memory(&in);
        }
    }
    printf("fastq: %zu rows of the contract\n", sizeof rows / sizeof *rows);
}

static void check_strings(void)
{
    for (int a = BX_SEQ_NONE; a <= BX_SEQ_END; ++a)
        for (int b = BX_SEQ_NONE; b <= BX_SEQ_END; ++b)
            assert((a == b) == !strcmp(bx_seq_error_string((bx_seq_error)a),
                                       bx_seq_error_string((bx_seq_error)b)));
}

static void check_record(void)
{
    input in;
    open_memory(&in, S("@r1\t d \r\nAcgN\r\n+r1\r\n!I~@\r\n@r2 \n\n+\n\n"), DNA, 1, SIZE_MAX);
    const bx_seq *record = &in.reads.record;
    assert(bx_fastq_next(&in.reads) == BX_OK);
    assert(in.reads.number == 1 && in.reads.line == 4);
    assert(bx_slice_equal(record->name, S("r1")) && bx_slice_equal(record->description, S(" d ")));
    assert(bx_slice_equal(record->sequence, S("AcgN")) && bx_slice_equal(record->quality, S("!I~@")));
    assert(record->has_quality);
    assert(bx_fastq_next(&in.reads) == BX_OK);
    assert(bx_slice_equal(record->name, S("r2")) && !record->description.len);
    assert(!record->sequence.len && !record->quality.len && record->has_quality);
    assert(bx_fastq_next(&in.reads) == BX_EOF && is_empty(record));
    close_memory(&in);
}

/* ---- Failures that are not the file's fault */

static const char three[] = "@r1 x\nACGT\n+\nIIII\n@r2\nAC\n+r2\nII\n@r3\n\n+\n\n";

/* Fail every read in turn. The reads before it are whole. */
static void check_read_failures(void)
{
    static const bx_status ends[] = {BX_IO, BX_NOMEM, BX_TRUNCATED, BX_CORRUPT, BX_INVALID};
    for (size_t size = 1; size <= 50; size += 7) {
        size_t total = (sizeof three - 1 + size - 1) / size + 1; /* the last finds the end */
        for (size_t good = 0; good <= total; ++good) {
            bx_status end = ends[good % (sizeof ends / sizeof *ends)];
            input in;
            open_memory(&in, S(three), DNA, size, SIZE_MAX);
            in.source.last = good;
            in.source.end = end;
            bx_status status;
            uint64_t whole = 0;
            while ((status = bx_fastq_next(&in.reads)) == BX_OK)
                ++whole;
            assert(status == (good == total ? BX_EOF : end));
            size_t seen = good * size;
            assert(whole == (uint64_t)((seen >= 18) + (seen >= 32) + (seen >= 40)));
            assert(in.source.reads == (good == total ? total : good + 1));
            check_repeats(&in, status);
            close_memory(&in);
        }
    }
}

static void check_limits(void)
{
    /* The longest of these lines has six bytes, with its ending. */
    static const struct { size_t limit; bx_status status; uint64_t record, line; } cases[] = {
        {0, BX_LIMIT, 0, 0}, {5, BX_LIMIT, 0, 0}, {6, BX_EOF, 3, 12}
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; ++i) {
        input in;
        open_memory(&in, S(three), DNA, 9, cases[i].limit);
        bx_status status;
        while ((status = bx_fastq_next(&in.reads)) == BX_OK)
            ;
        assert(status == cases[i].status);
        assert(in.reads.number == cases[i].record && in.reads.line == cases[i].line);
        check_repeats(&in, status);
        close_memory(&in);
    }
    input in;
    open_memory(&in, S("@r\nA\n+\nI\n@s\nACGT\n+\nIIII\n"), DNA, 9, 4);
    assert(bx_fastq_next(&in.reads) == BX_OK && bx_fastq_next(&in.reads) == BX_LIMIT);
    assert(in.reads.number == 2 && in.reads.line == 5); /* line 6 is too long */
    check_repeats(&in, BX_LIMIT);
    close_memory(&in);

    /* An unknown alphabet reads nothing. */
    open_memory(&in, S(three), (bx_alphabet)(BX_ALPHABET_PROTEIN + 1), 9, SIZE_MAX);
    assert(bx_fastq_next(&in.reads) == BX_INVALID && !in.source.reads && !in.reads.line);
    check_repeats(&in, BX_INVALID);
    close_memory(&in);

    open_memory(&in, S(three), DNA, 9, SIZE_MAX);
    in.reads.line = UINT64_MAX - 1;
    assert(bx_fastq_next(&in.reads) == BX_OVERFLOW && in.reads.line == UINT64_MAX);
    check_repeats(&in, BX_OVERFLOW);
    close_memory(&in);
}

/* ---- Writing */

static bx_slice contents(FILE *f, uint8_t *data, size_t size)
{
    assert(!fflush(f) && !fseek(f, 0, SEEK_SET));
    size_t n = fread(data, 1, size, f);
    assert(feof(f) && !ferror(f));
    return (bx_slice){data, n};
}

static void writes(bx_seq record, size_t width, bx_status status, bx_slice expected)
{
    uint8_t data[256];
    FILE *out = tmpfile();
    assert(out && bx_seq_write(&record, width, out) == status);
    assert(bx_slice_equal(contents(out, data, sizeof data), expected));
    assert(!fclose(out));
}

static void check_write(void)
{
    const bx_seq fasta = {.name = S("r"), .sequence = S("ACGTN")};
    bx_seq fastq = fasta, r;
    fastq.description = S(" d\t");
    fastq.quality = S("!~I@+");
    fastq.has_quality = 1;
    writes(fastq, 0, BX_OK, S("@r  d\t\nACGTN\n+\n!~I@+\n"));
    writes(fasta, 0, BX_OK, S(">r\nACGTN\n"));
    writes(fasta, 1, BX_OK, S(">r\nA\nC\nG\nT\nN\n"));
    writes(fasta, 2, BX_OK, S(">r\nAC\nGT\nN\n"));
    writes(fasta, 5, BX_OK, S(">r\nACGTN\n"));
    writes(fasta, SIZE_MAX, BX_OK, S(">r\nACGTN\n"));
    writes((bx_seq){.name = S("r")}, 0, BX_OK, S(">r\n"));
    writes((bx_seq){.name = S("r")}, 3, BX_OK, S(">r\n"));
    writes((bx_seq){.name = S("r"), .has_quality = 1}, 0, BX_OK, S("@r\n\n+\n\n"));
    r = fasta;
    r.sequence = S("AZaz*-.");
    writes(r, 0, BX_OK, S(">r\nAZaz*-.\n"));
    r = fasta;
    r.name = S("r\0\1>@\xff");
    writes(r, 0, BX_OK, S(">r\0\1>@\xff\nACGTN\n"));

    const bx_slice none = {0}, missing = {NULL, 1};
    writes(fastq, 1, BX_INVALID, none);
    writes(fastq, SIZE_MAX, BX_INVALID, none);
    const bx_slice names[] = {none, S(""), S(" "), S("r s"), S("r\t"), S("r\r"), S("\nr"), missing};
    const bx_slice descriptions[] = {S("\r"), S("d\n"), missing};
    const bx_slice sequences[] = {S("ACGT "), S("ACG\nT"), S("ACGT\r"), S("ACGT1"), S("ACG\0T"),
                                  S(">ACGT"), S("ACGT\xff"), S("ACGT@"), S("ACGT["), missing};
    const bx_slice lengths[] = {S("ACGT"), S("ACGTNN"), none};
    const bx_slice qualities[] = {S("IIII "), S("III\nI"), S("IIII\177"), S("III\0I"), S("IIII\xff"),
                                  S("IIII"), S("IIIIII"), none, missing};
    for (int with = 0; with < 2; ++with) {
        const bx_seq valid = with ? fastq : fasta;
        for (size_t i = 0; i < sizeof names / sizeof *names; ++i) {
            r = valid;
            r.name = names[i];
            writes(r, 0, BX_INVALID, none);
        }
        for (size_t i = 0; i < sizeof descriptions / sizeof *descriptions; ++i) {
            r = valid;
            r.description = descriptions[i];
            writes(r, 0, BX_INVALID, none);
        }
        for (size_t i = 0; i < sizeof sequences / sizeof *sequences; ++i) {
            r = valid;
            r.sequence = sequences[i];
            writes(r, 0, BX_INVALID, none);
        }
    }
    for (size_t i = 0; i < sizeof lengths / sizeof *lengths; ++i) {
        r = fastq;
        r.sequence = lengths[i];
        writes(r, 0, BX_INVALID, none);
    }
    for (size_t i = 0; i < sizeof qualities / sizeof *qualities; ++i) {
        r = fastq;
        r.quality = qualities[i];
        writes(r, 0, BX_INVALID, none);
    }
    r = fastq;
    r.has_quality = 0; /* it would be lost */
    writes(r, 0, BX_INVALID, none);
    assert(bx_seq_write(&fasta, 0, NULL) == BX_INVALID);
}

/* ---- Statistics */

static size_t show(const bx_seq_stats *stats, char *text, size_t size)
{
    bx_seq_summary s;
    assert(bx_seq_stats_summary(stats, &s) == BX_OK);
    int n = snprintf(text, size, "%" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 " %.17g %" PRIu64
                     " %.17g %" PRIu64 " %d %d %.17g %.17g %.17g\n", s.records, s.letters, s.shortest,
                     s.longest, s.mean_length, s.n50, s.gc, s.other_letters, s.lowest_score,
                     s.highest_score, s.q20, s.q30, s.mean_error);
    assert(n > 0 && (size_t)n < size);
    return (size_t)n;
}

static int same(const bx_seq_stats *a, const bx_seq_stats *b)
{
    char x[512], y[512];
    size_t n = show(a, x, sizeof x), m = show(b, y, sizeof y);
    return n == m && !memcmp(x, y, n);
}

static void add(bx_seq_stats *stats, bx_slice sequence, bx_slice quality, int has_quality)
{
    bx_seq record = {.sequence = sequence, .quality = quality, .has_quality = has_quality};
    assert(bx_seq_stats_add(stats, &record) == BX_OK);
}

static void check_stats(void)
{
    bx_seq_stats stats = {0}, other = {0};
    bx_seq_summary s = {.records = 9, .scored = 9, .mean_error = 9};
    assert(bx_seq_stats_summary(&stats, &s) == BX_OK);
    assert(!s.records && !s.letters && !s.shortest && !s.longest && !s.n50 && !s.scored);
    assert(s.mean_length == 0 && s.gc == 0 && s.mean_error == 0);

    /* Records without letters, then one whose letters have no GC share. */
    add(&stats, S(""), S(""), 1);
    assert(bx_seq_stats_summary(&stats, &s) == BX_OK && s.records == 1 && !s.n50 && !s.longest);
    add(&stats, S("NN"), (bx_slice){0}, 0);
    assert(bx_seq_stats_summary(&stats, &s) == BX_OK);
    assert(s.records == 2 && s.letters == 2 && s.other_letters == 2 && s.gc == 0 && !s.scored);
    assert(s.shortest == 0 && s.longest == 2 && s.mean_length == 1 && s.n50 == 2);
    bx_seq_stats_free(&stats);

    /* The example of ADR 018: 50 bases at Q2 and 50 at Q40 have an error of Q5.
       Bases without a score do not count. */
    for (int i = 0; i < 50; ++i)
        add(&stats, S("CT"), S("#I"), 1);
    add(&stats, S("GGGG"), (bx_slice){0}, 0);
    assert(bx_seq_stats_summary(&stats, &s) == BX_OK);
    assert(s.scored == 100 && s.letters == 104 && s.q20 == 0.5 && s.q30 == 0.5);
    assert(s.lowest_score == 2 && s.highest_score == 40 && s.gc == 54.0 / 104);
    assert(s.mean_error == (50 * 0.0001 + 50 * 0.6309573444801932) / 100);
    bx_seq_stats_free(&stats);

    /* N50 of 4, 3, 1 is 4: exactly half is enough. Of 3, 3, 2 it is 3. */
    add(&stats, S("A"), S("I"), 1);
    add(&stats, S("GCNN"), S("IIII"), 1);
    add(&stats, S("SRY"), S("III"), 1);
    assert(bx_seq_stats_summary(&stats, &s) == BX_OK && s.n50 == 4);
    assert(s.gc == 2.0 / 3 && s.other_letters == 5 && s.shortest == 1);
    bx_seq_stats_free(&stats);
    add(&stats, S("AAA"), S("III"), 1);
    add(&stats, S("AA"), S("II"), 1);
    add(&stats, S("AAA"), S("III"), 1);
    assert(bx_seq_stats_summary(&stats, &s) == BX_OK && s.n50 == 3);

    /* Rejected records and pieces change nothing. */
    add(&other, S("AAA"), S("III"), 1);
    add(&other, S("AAA"), S("III"), 1);
    add(&other, S("AA"), S("II"), 1);
    const bx_seq bad[] = {
        {.sequence = S("AC1"), .quality = S("III"), .has_quality = 1},
        {.sequence = S("ACG"), .quality = S("II "), .has_quality = 1},
        {.sequence = S("ACG"), .quality = S("II\xff"), .has_quality = 1},
        {.sequence = S("ACG"), .quality = S("II"), .has_quality = 1},
        {.sequence = S("ACG"), .quality = S("III")}, {.sequence = S("ACG"), .has_quality = 1},
        {.sequence = {NULL, 1}}, {.quality = {NULL, 1}, .has_quality = 1}
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; ++i)
        assert(bx_seq_stats_add(&stats, &bad[i]) == BX_INVALID && same(&stats, &other));
    assert(bx_seq_stats_piece(&stats, S("A C")) == BX_INVALID && same(&stats, &other));
    assert(bx_seq_stats_piece(&stats, (bx_slice){NULL, 1}) == BX_INVALID && same(&stats, &other));
    assert(bx_seq_stats_piece(&stats, (bx_slice){0}) == BX_OK && same(&stats, &other));

    /* An open record is not counted, and only more pieces or its end may follow. */
    const bx_seq record = {.sequence = S("ACG")};
    assert(bx_seq_stats_piece(&stats, S("GC")) == BX_OK);
    assert(bx_seq_stats_piece(&stats, S("n")) == BX_OK);
    s.records = 42;
    assert(bx_seq_stats_summary(&stats, &s) == BX_INVALID && s.records == 42);
    assert(bx_seq_stats_add(&stats, &record) == BX_INVALID);
    assert(bx_seq_stats_merge(&stats, &other) == BX_INVALID);
    assert(bx_seq_stats_merge(&other, &stats) == BX_INVALID);
    assert(bx_seq_stats_piece(&stats, S("1")) == BX_INVALID);
    assert(bx_seq_stats_end(&stats) == BX_OK && bx_seq_stats_end(&stats) == BX_OK);
    add(&other, S("GCn"), (bx_slice){0}, 0);
    add(&other, S(""), (bx_slice){0}, 0);
    assert(same(&stats, &other));
    bx_seq_stats_free(&stats);
    bx_seq_stats_free(&other);
    assert(bx_seq_stats_piece(&stats, S("A")) == BX_OK);
    bx_seq_stats_free(&stats); /* drops an open record too */
    assert(bx_seq_stats_summary(&stats, &s) == BX_OK && !s.letters);
}

/* Copy the counts of from by merging them into an empty owner. */
static bx_seq_stats copy(const bx_seq_stats *from)
{
    bx_seq_stats to = {0};
    assert(bx_seq_stats_merge(&to, from) == BX_OK && same(&to, from));
    return to;
}

/* Double a count to 2^63, where all totals still fit, then exceed it. */
static void check_overflow(void)
{
    for (int letters = 0; letters < 3; ++letters) { /* 2: letters overflow first */
        bx_seq_stats stats = {0}, unchanged;
        bx_slice sequence = {(const uint8_t *)"GN", (size_t)letters};
        bx_slice quality = {(const uint8_t *)"!~", (size_t)letters};
        add(&stats, sequence, quality, 1);
        for (int i = 1; i < (letters == 2 ? 63 : 64); ++i) {
            bx_seq_stats half = copy(&stats);
            assert(bx_seq_stats_merge(&stats, &half) == BX_OK);
            bx_seq_stats_free(&half);
        }
        bx_seq_summary s;
        assert(bx_seq_stats_summary(&stats, &s) == BX_OK);
        assert(s.records == UINT64_C(1) << (letters == 2 ? 62 : 63));
        assert(s.letters == s.records * (uint64_t)letters && s.n50 == (uint64_t)letters);
        unchanged = copy(&stats);
        assert(bx_seq_stats_merge(&stats, &unchanged) == BX_OVERFLOW && same(&stats, &unchanged));

        /* Fill up to the last record, or letter, that fits. */
        uint64_t left = UINT64_MAX - (letters ? s.letters : s.records);
        for (int bit = 62; bit >= 0; --bit) {
            if (letters && !bit) {
                /* The last letter comes in a piece. Another no longer fits, because
                   the open record counts too, which can still end. */
                assert(bx_seq_stats_piece(&stats, S("A")) == BX_OK);
                assert(bx_seq_stats_piece(&stats, S("A")) == BX_OVERFLOW);
                assert(bx_seq_stats_end(&stats) == BX_OK);
                break;
            }
            bx_seq_stats part = {0};
            add(&part, (bx_slice){(const uint8_t *)"A", letters != 0}, (bx_slice){0}, 0);
            for (int i = 0; i < bit; ++i) {
                bx_seq_stats half = copy(&part);
                assert(bx_seq_stats_merge(&part, &half) == BX_OK);
                bx_seq_stats_free(&half);
            }
            assert(left >> bit & 1);
            assert(bx_seq_stats_merge(&stats, &part) == BX_OK);
            bx_seq_stats_free(&part);
        }
        assert(bx_seq_stats_summary(&stats, &s) == BX_OK);
        assert((letters ? s.letters : s.records) == UINT64_MAX);
        bx_seq_stats_free(&unchanged);
        unchanged = copy(&stats);
        const bx_seq one = {.sequence = S("A")}, empty = {0};
        assert(bx_seq_stats_add(&stats, &one) == BX_OVERFLOW && same(&stats, &unchanged));
        if (letters) {
            assert(bx_seq_stats_piece(&stats, S("A")) == BX_OVERFLOW && same(&stats, &unchanged));
            assert(bx_seq_stats_piece(&stats, (bx_slice){0}) == BX_OK);
        }
        if (letters < 2) { /* as many records as letters */
            assert(bx_seq_stats_add(&stats, &empty) == BX_OVERFLOW && same(&stats, &unchanged));
            assert(bx_seq_stats_end(&stats) == BX_OVERFLOW && same(&stats, &unchanged));
        }
        bx_seq_stats_free(&stats);
        bx_seq_stats_free(&unchanged);
    }
}

/* ---- The model */

static uint64_t number(FILE *f)
{
    uint64_t n;
    assert(fread(&n, sizeof n, 1, f) == 1);
    return n;
}

static bx_buf bytes(FILE *f)
{
    bx_buf buf = {0};
    size_t len = (size_t)number(f);
    assert(bx_buf_reserve(&buf, len + 1) == BX_OK && fread(buf.data, 1, len, f) == len);
    buf.len = len;
    return buf;
}

static void append(bx_buf *out, bx_slice s)
{
    assert(bx_buf_append(out, s) == BX_OK);
}

static void show_read(bx_buf *out, const bx_seq *r)
{
    char text[100];
    int n = snprintf(text, sizeof text, "%zu %zu %zu %zu\n", r->name.len, r->description.len,
                     r->sequence.len, r->quality.len);
    assert(n > 0 && r->has_quality);
    append(out, (bx_slice){(const uint8_t *)text, (size_t)n});
    append(out, r->name);
    append(out, r->description);
    append(out, r->sequence);
    append(out, r->quality);
    append(out, S("\n"));
}

static void expect(size_t number_of, size_t size, const char *what, bx_slice actual, const bx_buf *expected)
{
    if (bx_slice_equal(actual, bx_buf_view(expected)))
        return;
    fprintf(stderr, "case %zu, %zu bytes at a time: %s differ\n--- expected\n", number_of, size, what);
    fwrite(expected->data, 1, expected->len, stderr);
    fputs("--- actual\n", stderr);
    fwrite(actual.data, 1, actual.len, stderr);
    abort();
}

static void expect_stats(size_t number_of, size_t size, const char *what, const bx_seq_stats *stats,
                         const bx_buf *expected)
{
    char text[512];
    bx_slice actual = {(const uint8_t *)text, show(stats, text, sizeof text)};
    expect(number_of, size, what, actual, expected);
}

/* What f holds, leaving it empty for the next use. */
static void take(FILE *f, bx_buf *out)
{
    long size = ftell(f);
    assert(size >= 0 && bx_buf_reserve(out, (size_t)size + 1) == BX_OK);
    rewind(f);
    assert(fread(out->data, 1, (size_t)size, f) == (size_t)size);
    out->len = (size_t)size;
    rewind(f);
}

static void model(const char *path)
{
    FILE *f = fopen(path, "rb"), *fastq = tmpfile(), *fasta = tmpfile();
    assert(f && fastq && fasta);
    size_t cases = (size_t)number(f), runs = 0;
    bx_buf shown = {0}, again = {0}, written = {0};
    for (size_t i = 0; i < cases; ++i) {
        bx_buf data = bytes(f);
        bx_alphabet alphabet = (bx_alphabet)number(f);
        bx_seq_error error = (bx_seq_error)number(f);
        uint64_t record = number(f), line = number(f), byte = number(f);
        bx_buf reads = bytes(f), summary = bytes(f), as_fastq = bytes(f);
        size_t width = (size_t)number(f);
        bx_buf as_fasta = bytes(f), unscored = bytes(f);
        for (size_t sizes = (size_t)number(f); sizes; --sizes, ++runs) {
            size_t size = (size_t)number(f);
            /* Count the reads whole, split over three parts, and in pieces. */
            bx_seq_stats whole = {0}, parts[3] = {{0}}, pieces = {0};
            input in;
            open_memory(&in, bx_buf_view(&data), alphabet, size, SIZE_MAX);
            bx_buf_clear(&shown);
            rewind(fastq);
            rewind(fasta);
            bx_status status;
            while ((status = bx_fastq_next(&in.reads)) == BX_OK) {
                bx_seq r = in.reads.record;
                show_read(&shown, &r);
                assert(bx_seq_stats_add(&whole, &r) == BX_OK);
                assert(bx_seq_stats_add(&parts[in.reads.number * size % 3], &r) == BX_OK);
                assert(bx_seq_write(&r, 0, fastq) == BX_OK);
                for (size_t at = 0, n; at < r.sequence.len; at += n) {
                    n = 1 + (at * 7 + i) % 40;
                    if (n > r.sequence.len - at)
                        n = r.sequence.len - at;
                    assert(bx_seq_stats_piece(&pieces, (bx_slice){r.sequence.data + at, n}) == BX_OK);
                }
                assert(bx_seq_stats_end(&pieces) == BX_OK);
                r.quality = (bx_slice){0};
                r.has_quality = 0;
                assert(bx_seq_write(&r, width, fasta) == BX_OK);
            }
            expect(i, size, "reads", bx_buf_view(&shown), &reads);
            const bx_fastq *r = &in.reads;
            if (status != (error ? BX_MALFORMED : BX_EOF) || r->error != error ||
                r->number != record || r->line != line || r->byte != byte) {
                fprintf(stderr, "case %zu, %zu bytes at a time: %s, %s, record %" PRIu64 ", line %" PRIu64
                        ", byte %d\nexpected %s, record %" PRIu64 ", line %" PRIu64 ", byte %" PRIu64
                        "\n", i, size, bx_status_string(status), bx_seq_error_string(r->error), r->number,
                        r->line, r->byte, bx_seq_error_string(error), record, line, byte);
                abort();
            }
            check_repeats(&in, status);
            close_memory(&in);

            expect_stats(i, size, "statistics", &whole, &summary);
            expect_stats(i, size, "statistics in pieces", &pieces, &unscored);
            assert(bx_seq_stats_merge(&parts[0], &parts[1]) == BX_OK);
            assert(bx_seq_stats_merge(&parts[2], &parts[0]) == BX_OK);
            expect_stats(i, size, "merged statistics", &parts[2], &summary);
            take(fasta, &written);
            expect(i, size, "FASTA", bx_buf_view(&written), &as_fasta);
            take(fastq, &written);
            expect(i, size, "FASTQ", bx_buf_view(&written), &as_fastq);

            /* What was written reads back as the same records. */
            bx_buf_clear(&again);
            open_memory(&in, bx_buf_view(&written), alphabet, size, SIZE_MAX);
            while ((status = bx_fastq_next(&in.reads)) == BX_OK)
                show_read(&again, &in.reads.record);
            assert(status == BX_EOF);
            close_memory(&in);
            expect(i, size, "reads after writing", bx_buf_view(&again), &reads);
            bx_seq_stats_free(&whole);
            bx_seq_stats_free(&pieces);
            for (size_t k = 0; k < 3; ++k)
                bx_seq_stats_free(&parts[k]);
        }
        bx_buf *owned[] = {&data, &reads, &summary, &as_fastq, &as_fasta, &unscored};
        for (size_t k = 0; k < sizeof owned / sizeof *owned; ++k)
            bx_buf_free(owned[k]);
    }
    bx_buf_free(&shown);
    bx_buf_free(&again);
    bx_buf_free(&written);
    assert(fgetc(f) == EOF && !fclose(f) && !fclose(fastq) && !fclose(fasta));
    printf("fastq model: %zu files, %zu runs\n", cases, runs);
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "model")) {
        model(argv[2]);
        return 0;
    }
    assert(argc == 1);
    check_contract();
    check_strings();
    check_record();
    check_read_failures();
    check_limits();
    check_write();
    check_stats();
    check_overflow();
    puts("fastq tests passed");
    return 0;
}

/* Read arbitrary bytes as FASTQ. Records, errors and statistics must not depend
   on how the input is divided, must agree with a reader of whole files, and must
   survive writing, reading back and merging. */
#include "biox.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    bx_slice data;
    size_t size;
} memory;

static bx_status memory_read(void *context, void *scratch, size_t capacity, bx_slice *chunk)
{
    memory *m = context;
    size_t n = m->size < capacity ? m->size : capacity;
    if (n > m->data.len)
        n = m->data.len;
    *chunk = (bx_slice){scratch, n};
    if (!n)
        return BX_EOF;
    memcpy(scratch, m->data.data, n);
    m->data.data += n;
    m->data.len -= n;
    return BX_OK;
}

static void append(bx_buf *out, bx_slice s)
{
    assert(bx_buf_append(out, (bx_slice){(const uint8_t *)&s.len, sizeof s.len}) == BX_OK);
    assert(bx_buf_append(out, s) == BX_OK);
}

static void show(bx_buf *out, const bx_seq *r)
{
    append(out, r->name);
    append(out, r->description);
    append(out, r->sequence);
    append(out, r->quality);
}

typedef struct {
    bx_buf shown;
    bx_seq_error error;
    uint64_t number, line;
    uint8_t byte;
} result;

static void clear(result *r)
{
    bx_buf_free(&r->shown);
    *r = (result){0};
}

/* Write each record to out, if given, and count it in one of two parts. */
static void read_all(bx_slice data, bx_alphabet alphabet, size_t size, FILE *out,
                     bx_seq_stats parts[2], result *r)
{
    static uint8_t scratch[4096];
    memory source = {data, size};
    bx_reader reader = {.scratch = scratch, .capacity = sizeof scratch, .source = memory_read,
                        .context = &source};
    bx_lines lines = bx_lines_init(&reader, SIZE_MAX);
    bx_fastq reads = bx_fastq_init(&lines, alphabet);
    bx_status status;
    while ((status = bx_fastq_next(&reads)) == BX_OK) {
        assert(reads.line == 4 * reads.number);
        show(&r->shown, &reads.record);
        assert(bx_seq_stats_add(&parts[reads.number * size % 2], &reads.record) == BX_OK);
        if (out)
            assert(bx_seq_write(&reads.record, 0, out) == BX_OK);
    }
    assert(status == BX_EOF || status == BX_MALFORMED);
    assert((status == BX_EOF) == (reads.error == BX_SEQ_NONE));
    r->error = reads.error;
    r->number = reads.number;
    r->line = reads.line;
    r->byte = reads.byte;
    bx_fastq_free(&reads);
    bx_lines_free(&lines);
}

/* The next line of a whole file, without its ending. Returns 0 at the end. */
static int next_line(bx_slice *left, bx_slice *line)
{
    if (!left->len)
        return 0;
    const uint8_t *lf = memchr(left->data, '\n', left->len);
    size_t n = lf ? (size_t)(lf - left->data) : left->len;
    *line = (bx_slice){left->data, n};
    if (lf && n && left->data[n - 1] == '\r')
        --line->len;
    n += lf != NULL;
    left->data += n;
    left->len -= n;
    return 1;
}

static int contains(const char *accepted, uint8_t byte)
{
    return byte && strchr(accepted, byte);
}

static bx_slice name_of(bx_slice title)
{
    size_t n = 1;
    while (n < title.len && title.data[n] != ' ' && title.data[n] != '\t')
        ++n;
    return (bx_slice){title.data + 1, n - 1};
}

/* Byte by byte, with the rules of ADR 018 in their order. */
static bx_seq_error reference_read(bx_slice *left, const char *letters, result *r)
{
    bx_slice line[4];
    if (!next_line(left, &line[0]))
        return BX_SEQ_NONE;
    ++r->number;
    for (int i = 0; i < 4; ++i) {
        if (i && !next_line(left, &line[i]))
            return BX_SEQ_END;
        ++r->line;
        if (i % 2 == 0 && (!line[i].len || line[i].data[0] != "@ +"[i]))
            return i ? BX_SEQ_PLUS : BX_SEQ_START;
        for (size_t k = 0; k < line[i].len; ++k) {
            uint8_t c = line[i].data[k];
            if (i % 2 == 0 && c == '\r')
                return BX_SEQ_TITLE;
            if (i == 1 ? !contains(letters, c) : i == 3 && (c < 33 || c > 126)) {
                r->byte = c;
                return i == 1 ? BX_SEQ_LETTER : BX_SEQ_QUALITY;
            }
        }
        if (i == 0 && !name_of(line[0]).len)
            return BX_SEQ_NAME;
        if (i == 2 && line[2].len > 1 && !bx_slice_equal(name_of(line[0]), name_of(line[2])))
            return BX_SEQ_PLUS_NAME;
    }
    if (line[1].len != line[3].len)
        return BX_SEQ_LENGTH;
    bx_seq record = {.name = name_of(line[0]), .sequence = line[1], .quality = line[3]};
    size_t used = 1 + record.name.len + 1;
    if (used < line[0].len)
        record.description = (bx_slice){line[0].data + used, line[0].len - used};
    show(&r->shown, &record);
    return BX_SEQ_NONE;
}

static void same(const result *a, const result *b)
{
    assert(bx_slice_equal(bx_buf_view(&a->shown), bx_buf_view(&b->shown)));
    assert(a->error == b->error && a->number == b->number && a->line == b->line && a->byte == b->byte);
}

static bx_seq_summary merge(bx_seq_stats parts[2])
{
    bx_seq_summary s;
    assert(bx_seq_stats_merge(&parts[0], &parts[1]) == BX_OK);
    assert(bx_seq_stats_summary(&parts[0], &s) == BX_OK);
    bx_seq_stats_free(&parts[0]);
    bx_seq_stats_free(&parts[1]);
    return s;
}

static void same_summary(const bx_seq_summary *a, const bx_seq_summary *b)
{
    assert(a->records == b->records && a->letters == b->letters && a->shortest == b->shortest);
    assert(a->longest == b->longest && a->n50 == b->n50 && a->other_letters == b->other_letters);
    assert(a->scored == b->scored && a->lowest_score == b->lowest_score);
    assert(a->highest_score == b->highest_score && a->mean_length == b->mean_length);
    assert(a->gc == b->gc && a->q20 == b->q20 && a->q30 == b->q30 && a->mean_error == b->mean_error);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    static const char *const letters[] = {
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz*-.",
        "ACGTRYSWKMBDHVNacgtryswkmbdhvn", "ACGURYSWKMBDHVNacguryswkmbdhvn",
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz*"
    };
    static uint8_t written[1 << 16];
    static FILE *file;
    if (!file)
        assert((file = tmpfile()));
    if (size > 1 << 14)
        return 0;
    bx_slice input = {data, size};
    bx_alphabet alphabet = (bx_alphabet)(size % 4);
    bx_seq_stats parts[2] = {{0}};
    result whole = {0}, other = {0};

    rewind(file);
    read_all(input, alphabet, SIZE_MAX, file, parts, &whole);
    long length = ftell(file);
    assert(length >= 0 && (size_t)length <= sizeof written);
    bx_seq_summary summary = merge(parts), again;

    bx_slice left = input;
    while (left.len && other.error == BX_SEQ_NONE)
        other.error = reference_read(&left, letters[alphabet], &other);
    same(&whole, &other);
    clear(&other);

    read_all(input, alphabet, 1 + size % 13, NULL, parts, &other);
    same(&whole, &other);
    again = merge(parts);
    same_summary(&summary, &again);
    clear(&other);

    /* Only whole records were written, so reading them back ends well. */
    rewind(file);
    assert(fread(written, 1, (size_t)length, file) == (size_t)length);
    read_all((bx_slice){written, (size_t)length}, alphabet, 1 + size % 99, NULL, parts, &other);
    assert(other.error == BX_SEQ_NONE && other.number == summary.records);
    assert(bx_slice_equal(bx_buf_view(&whole.shown), bx_buf_view(&other.shown)));
    again = merge(parts);
    same_summary(&summary, &again);
    clear(&other);
    clear(&whole);
    return 0;
}

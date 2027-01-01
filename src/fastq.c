#include "seq.h"

bx_fastq bx_fastq_init(bx_lines *lines, bx_alphabet alphabet)
{
    return (bx_fastq){.lines = lines, .alphabet = alphabet};
}

static bx_status next_line(bx_fastq *reads, bx_slice *content)
{
    bx_slice raw;
    bx_status status = bx_lines_next(reads->lines, &raw);
    if (status != BX_OK)
        return status;
    if (reads->line == UINT64_MAX)
        return BX_OVERFLOW;
    ++reads->line;
    *content = bx_line_content(raw);
    return BX_OK;
}

static bx_status malformed(bx_fastq *reads, bx_seq_error error)
{
    reads->error = error;
    return BX_MALFORMED;
}

static bx_status malformed_byte(bx_fastq *reads, bx_seq_error error, uint8_t byte)
{
    reads->byte = byte;
    return malformed(reads, error);
}

/* The second to fourth lines must exist. */
static bx_status inner_line(bx_fastq *reads, bx_slice *content)
{
    bx_status status = next_line(reads, content);
    return status == BX_EOF ? malformed(reads, BX_SEQ_END) : status;
}

static bx_status read_record(bx_fastq *reads, bx_seq *record)
{
    bx_buf *storage = &reads->storage;
    bx_slice line, name, description;
    if ((unsigned)reads->alphabet > BX_ALPHABET_PROTEIN)
        return BX_INVALID;

    bx_status status = next_line(reads, &line);
    if (status != BX_OK)
        return status;
    ++reads->number; /* at most line, so it cannot wrap */
    if (!line.len || line.data[0] != '@')
        return malformed(reads, BX_SEQ_START);
    bx_slice title = {line.data + 1, line.len - 1};
    if (bx_slice_find(title, '\r') < title.len)
        return malformed(reads, BX_SEQ_TITLE);
    bx_split_title(title, &name, &description);
    if (!name.len)
        return malformed(reads, BX_SEQ_NAME);
    /* The next line replaces this one. Only the quality can stay in place. */
    bx_buf_clear(storage);
    if ((status = bx_buf_append(storage, title)) != BX_OK)
        return status;

    if ((status = inner_line(reads, &line)) != BX_OK)
        return status;
    size_t bad = bx_find_nonletter(line, reads->alphabet);
    if (bad < line.len)
        return malformed_byte(reads, BX_SEQ_LETTER, line.data[bad]);
    if ((status = bx_buf_append(storage, line)) != BX_OK)
        return status;
    /* Storage no longer moves. */
    bx_split_title((bx_slice){storage->data, title.len}, &record->name, &record->description);
    record->sequence = (bx_slice){storage->data + title.len, line.len};

    if ((status = inner_line(reads, &line)) != BX_OK)
        return status;
    if (!line.len || line.data[0] != '+')
        return malformed(reads, BX_SEQ_PLUS);
    bx_slice repeated = {line.data + 1, line.len - 1};
    if (bx_slice_find(repeated, '\r') < repeated.len)
        return malformed(reads, BX_SEQ_TITLE);
    bx_split_title(repeated, &name, &description);
    if (repeated.len && !bx_slice_equal(name, record->name))
        return malformed(reads, BX_SEQ_PLUS_NAME);

    if ((status = inner_line(reads, &line)) != BX_OK)
        return status;
    bad = bx_find_nonquality(line);
    if (bad < line.len)
        return malformed_byte(reads, BX_SEQ_QUALITY, line.data[bad]);
    if (line.len != record->sequence.len)
        return malformed(reads, BX_SEQ_LENGTH);
    record->quality = line;
    record->has_quality = 1;
    return BX_OK;
}

bx_status bx_fastq_next(bx_fastq *reads)
{
    if (reads->status != BX_OK)
        return reads->status;
    bx_seq record = {0};
    reads->status = read_record(reads, &record);
    reads->record = reads->status == BX_OK ? record : (bx_seq){0};
    return reads->status;
}

void bx_fastq_free(bx_fastq *reads)
{
    bx_buf_free(&reads->storage);
    *reads = (bx_fastq){.status = BX_EOF};
}

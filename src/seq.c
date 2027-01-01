#include "seq.h"

#define ANY (1 << BX_ALPHABET_ANY)
#define DNA (1 << BX_ALPHABET_DNA)
#define RNA (1 << BX_ALPHABET_RNA)
#define PROTEIN (1 << BX_ALPHABET_PROTEIN)
#define BOTH(upper, bits) [upper] = (bits), [(upper) + 'a' - 'A'] = (bits)
#define BASE(upper, bits) BOTH(upper, ANY | PROTEIN | (bits))
#define CODE(upper) BASE(upper, DNA | RNA | BX_LETTER_OTHER) /* ambiguity codes */
#define REST(upper) BASE(upper, BX_LETTER_OTHER)

const uint8_t bx_letters[256] = {
    BASE('A', DNA | RNA), BASE('C', DNA | RNA | BX_LETTER_GC),
    BASE('G', DNA | RNA | BX_LETTER_GC), BASE('T', DNA), BASE('U', RNA),
    CODE('R'), CODE('Y'), CODE('S'), CODE('W'), CODE('K'), CODE('M'),
    CODE('B'), CODE('D'), CODE('H'), CODE('V'), CODE('N'),
    REST('E'), REST('F'), REST('I'), REST('J'), REST('L'), REST('O'),
    REST('P'), REST('Q'), REST('X'), REST('Z'),
    ['*'] = ANY | PROTEIN | BX_LETTER_OTHER,
    ['-'] = ANY | BX_LETTER_OTHER, ['.'] = ANY | BX_LETTER_OTHER
};

const char *bx_seq_error_string(bx_seq_error error)
{
    switch (error) {
    case BX_SEQ_NONE: return "no error";
    case BX_SEQ_START: return "expected a record starting with @ (FASTQ) or > (FASTA)";
    case BX_SEQ_NAME: return "empty sequence name";
    case BX_SEQ_TITLE: return "carriage return in a title or + line";
    case BX_SEQ_LETTER: return "byte outside the sequence alphabet";
    case BX_SEQ_PLUS: return "expected a line starting with +";
    case BX_SEQ_PLUS_NAME: return "name after + differs from the title";
    case BX_SEQ_QUALITY: return "quality byte outside ! to ~";
    case BX_SEQ_LENGTH: return "sequence and quality lengths differ";
    case BX_SEQ_END: return "file ends inside a record";
    }
    return "unknown error";
}

/* Both searches first test all bytes without a branch on each. */
size_t bx_find_nonletter(bx_slice sequence, bx_alphabet alphabet)
{
    unsigned accepted = 1u << alphabet, all = accepted;
    for (size_t i = 0; i < sequence.len; ++i)
        all &= bx_letters[sequence.data[i]];
    if (all)
        return sequence.len;
    size_t bad = 0;
    while (bx_letters[sequence.data[bad]] & accepted)
        ++bad;
    return bad;
}

static int is_quality(uint8_t byte)
{
    return byte >= '!' && byte <= '~';
}

size_t bx_find_nonquality(bx_slice quality)
{
    int all = 1;
    for (size_t i = 0; i < quality.len; ++i)
        all &= is_quality(quality.data[i]);
    if (all)
        return quality.len;
    size_t bad = 0;
    while (is_quality(quality.data[bad]))
        ++bad;
    return bad;
}

void bx_split_title(bx_slice title, bx_slice *name, bx_slice *description)
{
    size_t n = 0;
    while (n < title.len && title.data[n] != ' ' && title.data[n] != '\t')
        ++n;
    *name = (bx_slice){title.data, n};
    *description = n < title.len ? (bx_slice){title.data + n + 1, title.len - n - 1}
                                 : (bx_slice){0};
}

static int is_slice(bx_slice s)
{
    return s.data || !s.len;
}

int bx_seq_lengths_valid(const bx_seq *record)
{
    return is_slice(record->sequence) && is_slice(record->quality) &&
           record->quality.len == (record->has_quality ? record->sequence.len : 0);
}

static int has(bx_slice s, uint8_t byte)
{
    return bx_slice_find(s, byte) < s.len;
}

static int title_valid(bx_slice name, bx_slice description)
{
    return is_slice(name) && is_slice(description) && name.len &&
           !has(name, ' ') && !has(name, '\t') && !has(name, '\r') && !has(name, '\n') &&
           !has(description, '\r') && !has(description, '\n');
}

static bx_status write_text(FILE *out, const char *text, size_t len)
{
    return bx_write(out, (bx_slice){(const uint8_t *)text, len});
}

bx_status bx_seq_write(const bx_seq *record, size_t width, FILE *out)
{
    bx_slice rest = record->sequence;
    int fastq = record->has_quality;
    if (!out || (fastq && width) || !title_valid(record->name, record->description) ||
        !bx_seq_lengths_valid(record) || bx_find_nonletter(rest, BX_ALPHABET_ANY) < rest.len ||
        bx_find_nonquality(record->quality) < record->quality.len)
        return BX_INVALID;

    bx_status status = write_text(out, fastq ? "@" : ">", 1);
    if (status == BX_OK)
        status = bx_write(out, record->name);
    if (status == BX_OK && record->description.len) {
        status = write_text(out, " ", 1);
        if (status == BX_OK)
            status = bx_write(out, record->description);
    }
    if (status == BX_OK)
        status = write_text(out, "\n", 1);
    if (fastq) {
        if (status == BX_OK)
            status = bx_write(out, rest);
        if (status == BX_OK)
            status = write_text(out, "\n+\n", 3);
        if (status == BX_OK)
            status = bx_write(out, record->quality);
        return status == BX_OK ? write_text(out, "\n", 1) : status;
    }
    while (status == BX_OK && rest.len) {
        bx_slice line = {rest.data, width && width < rest.len ? width : rest.len};
        rest.data += line.len;
        rest.len -= line.len;
        status = bx_write(out, line);
        if (status == BX_OK)
            status = write_text(out, "\n", 1);
    }
    return status;
}

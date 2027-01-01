#include "seq.h"

#include <fenv.h>
#include <stdlib.h>
#include <string.h>

/* 10^(-score/10), rounded to the nearest binary64. Literals, because pow may
   differ in the last digit between systems. */
static const double weights[BX_SCORES] = {
    1.0, 0.7943282347242815, 0.6309573444801932, 0.5011872336272722, 0.39810717055349726,
    0.31622776601683794, 0.251188643150958, 0.19952623149688797, 0.15848931924611134,
    0.12589254117941673, 0.1, 0.07943282347242815, 0.06309573444801933, 0.05011872336272723,
    0.03981071705534973, 0.03162277660168379, 0.0251188643150958, 0.019952623149688795,
    0.015848931924611134, 0.012589254117941671, 0.01, 0.007943282347242816,
    0.006309573444801933, 0.005011872336272723, 0.0039810717055349725, 0.0031622776601683794,
    0.0025118864315095803, 0.00199526231496888, 0.0015848931924611134, 0.0012589254117941673,
    0.001, 0.0007943282347242815, 0.0006309573444801932, 0.0005011872336272723,
    0.00039810717055349724, 0.00031622776601683794, 0.000251188643150958,
    0.00019952623149688796, 0.00015848931924611134, 0.00012589254117941672, 0.0001,
    7.943282347242815e-05, 6.309573444801932e-05, 5.011872336272723e-05, 3.981071705534973e-05,
    3.1622776601683795e-05, 2.51188643150958e-05, 1.9952623149688796e-05,
    1.5848931924611134e-05, 1.2589254117941671e-05, 1e-05, 7.943282347242815e-06,
    6.309573444801932e-06, 5.0118723362727224e-06, 3.9810717055349725e-06,
    3.162277660168379e-06, 2.51188643150958e-06, 1.9952623149688796e-06, 1.5848931924611134e-06,
    1.2589254117941672e-06, 1e-06, 7.943282347242815e-07, 6.309573444801933e-07,
    5.011872336272723e-07, 3.9810717055349724e-07, 3.162277660168379e-07, 2.51188643150958e-07,
    1.9952623149688795e-07, 1.5848931924611136e-07, 1.2589254117941672e-07, 1e-07,
    7.943282347242815e-08, 6.309573444801932e-08, 5.011872336272723e-08, 3.981071705534972e-08,
    3.162277660168379e-08, 2.51188643150958e-08, 1.9952623149688796e-08, 1.5848931924611136e-08,
    1.2589254117941673e-08, 1e-08, 7.943282347242815e-09, 6.309573444801932e-09,
    5.011872336272723e-09, 3.981071705534972e-09, 3.1622776601683795e-09, 2.51188643150958e-09,
    1.9952623149688795e-09, 1.5848931924611134e-09, 1.2589254117941673e-09, 1e-09,
    7.943282347242815e-10, 6.309573444801932e-10, 5.011872336272723e-10
};

/* Check and count in one pass. Returns whether all letters are valid. */
static int count_letters(bx_slice sequence, uint64_t *gc, uint64_t *other)
{
    unsigned all = 1u << BX_ALPHABET_ANY;
    uint64_t g = 0, o = 0;
    for (size_t i = 0; i < sequence.len; ++i) {
        unsigned letter = bx_letters[sequence.data[i]];
        all &= letter;
        g += (letter & BX_LETTER_GC) != 0;
        o += (letter & BX_LETTER_OTHER) != 0;
    }
    *gc = g;
    *other = o;
    return all != 0;
}

/* Count a record. No other count can exceed the two that are checked here. */
static bx_status add_record(bx_seq_stats *stats, uint64_t letters)
{
    if (stats->records == UINT64_MAX || letters > UINT64_MAX - stats->letters)
        return BX_OVERFLOW;
    bx_status status = bx_map_add(&stats->lengths,
                                  (bx_slice){(const uint8_t *)&letters, sizeof letters}, 1);
    if (status != BX_OK)
        return status;
    ++stats->records;
    stats->letters += letters;
    return BX_OK;
}

bx_status bx_seq_stats_add(bx_seq_stats *stats, const bx_seq *record)
{
    uint64_t gc, other;
    if (stats->open.letters || !bx_seq_lengths_valid(record) ||
        bx_find_nonquality(record->quality) < record->quality.len ||
        !count_letters(record->sequence, &gc, &other))
        return BX_INVALID;
    bx_status status = add_record(stats, record->sequence.len);
    if (status != BX_OK)
        return status;
    stats->gc += gc;
    stats->other += other;
    for (size_t i = 0; i < record->quality.len; ++i)
        ++stats->scores[record->quality.data[i] - '!'];
    return BX_OK;
}

bx_status bx_seq_stats_piece(bx_seq_stats *stats, bx_slice piece)
{
    uint64_t gc, other;
    if ((!piece.data && piece.len) || !count_letters(piece, &gc, &other))
        return BX_INVALID;
    if (piece.len > UINT64_MAX - stats->letters - stats->open.letters)
        return BX_OVERFLOW;
    stats->open.letters += piece.len;
    stats->open.gc += gc;
    stats->open.other += other;
    return BX_OK;
}

bx_status bx_seq_stats_end(bx_seq_stats *stats)
{
    bx_status status = add_record(stats, stats->open.letters);
    if (status != BX_OK)
        return status;
    stats->gc += stats->open.gc;
    stats->other += stats->open.other;
    stats->open.letters = stats->open.gc = stats->open.other = 0;
    return BX_OK;
}

/* Make room for all lengths of from, so that adding them cannot fail. */
static bx_status reserve_lengths(bx_map *into, const bx_map *from)
{
    size_t cursor = 0, added = 0;
    bx_slice length;
    uint64_t count;
    while (bx_map_next(from, &cursor, &length, &count) == BX_OK)
        added += bx_map_get(into, length, &count) == BX_NOT_FOUND;
    /* Both maps are in memory, so neither sum can wrap. */
    bx_status status = bx_map_reserve(into, into->len + added);
    return status == BX_OK ? bx_buf_reserve(&into->keys, into->keys.len + added * sizeof(uint64_t))
                           : status;
}

bx_status bx_seq_stats_merge(bx_seq_stats *into, const bx_seq_stats *from)
{
    if (into->open.letters || from->open.letters)
        return BX_INVALID;
    if (from->records > UINT64_MAX - into->records || from->letters > UINT64_MAX - into->letters)
        return BX_OVERFLOW;
    bx_status status = reserve_lengths(&into->lengths, &from->lengths);
    if (status != BX_OK)
        return status;
    size_t cursor = 0;
    bx_slice length;
    uint64_t count;
    while (bx_map_next(&from->lengths, &cursor, &length, &count) == BX_OK)
        (void)bx_map_add(&into->lengths, length, count);
    into->records += from->records;
    into->letters += from->letters;
    into->gc += from->gc;
    into->other += from->other;
    for (size_t i = 0; i < BX_SCORES; ++i)
        into->scores[i] += from->scores[i];
    return BX_OK;
}

typedef struct {
    uint64_t length, count;
} length_count;

static int longest_first(const void *left, const void *right)
{
    const length_count *a = left, *b = right;
    return (a->length < b->length) - (a->length > b->length);
}

static bx_status summarize_lengths(const bx_seq_stats *stats, bx_seq_summary *s)
{
    size_t n = stats->lengths.len, cursor = 0;
    if (!n)
        return BX_OK;
    if (n > SIZE_MAX / sizeof(length_count))
        return BX_OVERFLOW;
    length_count *lengths = malloc(n * sizeof *lengths);
    if (!lengths)
        return BX_NOMEM;
    bx_slice key;
    for (size_t i = 0; i < n; ++i) {
        (void)bx_map_next(&stats->lengths, &cursor, &key, &lengths[i].count);
        memcpy(&lengths[i].length, key.data, sizeof lengths[i].length);
    }
    qsort(lengths, n, sizeof *lengths, longest_first);
    s->longest = lengths[0].length;
    s->shortest = lengths[n - 1].length;
    s->mean_length = (double)s->letters / (double)s->records;
    uint64_t held = 0;
    for (size_t i = 0; i < n; ++i) {
        held += lengths[i].length * lengths[i].count; /* at most letters */
        if (held >= s->letters - held) {
            s->n50 = lengths[i].length;
            break;
        }
    }
    free(lengths);
    return BX_OK;
}

static void summarize_scores(const bx_seq_stats *stats, bx_seq_summary *s)
{
    uint64_t q20 = 0, q30 = 0;
    double errors = 0;
    /* A fixed order, and no fused operations, give the same bits everywhere. */
    for (int score = BX_SCORES - 1; score >= 0; --score) {
        uint64_t count = stats->scores[score];
        if (!count)
            continue;
        if (!s->scored)
            s->highest_score = score;
        s->lowest_score = score;
        s->scored += count;
        q20 += score >= 20 ? count : 0;
        q30 += score >= 30 ? count : 0;
        errors += (double)count * weights[score];
    }
    if (s->scored) {
        s->q20 = (double)q20 / (double)s->scored;
        s->q30 = (double)q30 / (double)s->scored;
        s->mean_error = errors / (double)s->scored;
    }
}

bx_status bx_seq_stats_summary(const bx_seq_stats *stats, bx_seq_summary *out)
{
    if (fegetround() != FE_TONEAREST)
        return BX_FENV;
    if (stats->open.letters)
        return BX_INVALID;
    bx_seq_summary s = {.records = stats->records, .letters = stats->letters,
                        .other_letters = stats->other};
    bx_status status = summarize_lengths(stats, &s);
    if (status != BX_OK)
        return status;
    if (s.letters > s.other_letters)
        s.gc = (double)stats->gc / (double)(s.letters - s.other_letters);
    summarize_scores(stats, &s);
    *out = s;
    return BX_OK;
}

void bx_seq_stats_free(bx_seq_stats *stats)
{
    bx_map_free(&stats->lengths);
    *stats = (bx_seq_stats){0};
}

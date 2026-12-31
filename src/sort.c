#include "sort.h"

#include <errno.h>
#include <string.h>

typedef struct {
    bx_table *table;
    sort_order order;
    sort_rows rows;
    sort_runs runs;
    bx_slice header; /* in the block until the first run is stored */
} sorter;

static bx_status check(const bx_table *table, const bx_sort_key *keys, size_t count,
                       const bx_sort_options *options, const FILE *out, int *numeric)
{
    if (!out || !keys || !count || table->line || table->status != BX_OK ||
        options->memory < SORT_MEMORY_MIN || (options->temp_dir && !*options->temp_dir) ||
        (options->missing_token.len && !options->missing_token.data))
        return BX_INVALID;
    int named = 0;
    *numeric = 0;
    for (size_t i = 0; i < count; ++i) {
        bx_column_ref column = keys[i].column;
        if (column.name.len ? !column.name.data : column.index == SIZE_MAX)
            return BX_INVALID;
        named |= column.name.len != 0;
        *numeric |= keys[i].numeric != 0;
    }
    if (named && !table->header)
        return BX_NO_HEADER;
    return *numeric && fegetround() != FE_TONEAREST ? BX_FENV : BX_OK;
}

/* Two rows of this length must fit in the block in each of two states: while
   reading, one of them being the header, and while merging two runs. The list
   of runs and the write buffer are always there. Besides its bytes and keys,
   each row costs at most 128 bytes, and alignment less than 64. */
static size_t longest_row(size_t memory, size_t count)
{
    _Static_assert(sizeof(sort_run) == 32 && sizeof(sort_value) == 16, "see biox.h");
    _Static_assert(sizeof(size_t) == 8, "a key takes 2 * 16 + 8 bytes for two rows");
    size_t fixed = (SORT_RUNS_MAX * sizeof(sort_run) + SORT_BUFFER_MAX) / 2 + 1024;
    size_t room = memory / 2 - fixed;
    return count <= room / 20 ? room - 20 * count : 0;
}

/* The block holds the key columns, the list of runs, the write buffer, and then
   either the rows or the state of a merge. */
static void lay_out(sorter *s, void *block, size_t memory, size_t longest)
{
    bx_arena arena = bx_arena_init(block, memory);
    sort_runs *runs = &s->runs;
    /* With too many keys the columns may not fit, but then no line is accepted. */
    s->order.columns = bx_arena_alloc(&arena, longest ? s->order.count * sizeof(size_t) : 0, 8);
    runs->runs = bx_arena_alloc(&arena, SORT_RUNS_MAX * sizeof *runs->runs, 8);
    runs->buffer_cap = memory / 64 < SORT_BUFFER_MAX ? memory / 64 : SORT_BUFFER_MAX;
    runs->buffer = bx_arena_alloc(&arena, runs->buffer_cap, 1);
    size_t used = (arena.used + 7) & ~(size_t)7;
    size_t left = (memory - used) & ~(size_t)7;
    uint8_t *start = arena.data + used;
    runs->scratch = bx_arena_init(start, left);
    runs->read_cap = runs->buffer_cap;
    if (longest) {
        /* Many keys can leave less than a full buffer for each of two runs. */
        size_t most = left / 2 - bx_sort_run_memory(&s->order, 0, 0);
        if (runs->read_cap > most)
            runs->read_cap = most;
    }
    s->rows = (sort_rows){.order = &s->order, .start = start, .next = start, .end = start + left};
}

/* Keep the header in front of the rows. */
static void keep_header(sorter *s)
{
    bx_slice raw = s->table->raw;
    memcpy(s->rows.start, raw.data, raw.len);
    s->header = (bx_slice){s->rows.start, raw.len};
    s->rows.start += (raw.len + 7) & ~(size_t)7;
    s->rows.next = s->rows.start;
}

/* Store all rows as a run and use their memory again. */
static bx_status spill(sorter *s)
{
    sort_runs *runs = &s->runs;
    if (!runs->dir)
        return BX_LIMIT;
    bx_status status = BX_OK;
    if (s->header.len) {
        status = bx_sort_runs_header(runs, s->header);
        s->header = (bx_slice){0};
    }
    if (status == BX_OK)
        status = bx_sort_runs_add(runs, &s->rows);
    s->rows.start = s->rows.next = runs->scratch.data;
    s->rows.count = 0;
    /* Free half the list at a time, so that each merge has many runs. */
    if (runs->count == SORT_RUNS_MAX)
        while (status == BX_OK && runs->count > SORT_RUNS_MAX / 2)
            status = bx_sort_runs_reduce(runs);
    return status;
}

/* Returns BX_EOF once all input is read, checked and held. */
static bx_status read_table(sorter *s)
{
    bx_table *table = s->table;
    bx_status status;
    while ((status = bx_table_next(table)) == BX_OK) {
        if (table->line == 1) {
            for (size_t i = 0; status == BX_OK && i < s->order.count; ++i)
                status = bx_table_resolve(table, s->order.keys[i].column, &s->order.columns[i]);
            if (status != BX_OK)
                break;
            if (table->header) {
                keep_header(s);
                continue;
            }
        }
        if (!bx_sort_rows_fit(&s->rows, table->raw.len))
            status = spill(s);
        if (status == BX_OK)
            status = bx_sort_rows_add(&s->rows, table);
        if (status != BX_OK)
            break;
    }
    return status;
}

/* ending is what the previous row still needs if this one follows it. */
static bx_status write_row(FILE *out, bx_slice row, bx_slice *ending)
{
    static const uint8_t crlf[] = {'\r', '\n'};
    if (ending->len) {
        bx_status status = bx_write(out, *ending);
        if (status != BX_OK)
            return status;
    }
    uint8_t last = row.data[row.len - 1];
    *ending = last == '\n' ? (bx_slice){0} : last == '\r' ? (bx_slice){crlf, 2}
                                                          : (bx_slice){crlf + 1, 1};
    return bx_write(out, row);
}

static bx_status write_rows(sorter *s, FILE *out)
{
    bx_slice ending = {0};
    bx_status status = s->header.len ? write_row(out, s->header, &ending) : BX_OK;
    const sort_entry *entries = bx_sort_rows_sort(&s->rows);
    for (size_t i = 0; status == BX_OK && i < s->rows.count; ++i) {
        const sort_record *record = entries[i].record;
        bx_slice row = {bx_sort_record_text(&s->order, record), record->len};
        status = write_row(out, row, &ending);
    }
    return status;
}

static bx_status write_runs(sorter *s, FILE *out)
{
    sort_runs *runs = &s->runs;
    sort_merge merge;
    bx_status status = spill(s);
    while (status == BX_OK && !bx_sort_runs_fit(runs))
        status = bx_sort_runs_reduce(runs);
    if (status == BX_OK)
        status = bx_sort_merge_open(&merge, runs, runs->runs, runs->count);
    if (status == BX_OK)
        status = bx_sort_runs_copy_header(runs, out);
    bx_slice row, ending = {0};
    while (status == BX_OK && (status = bx_sort_merge_next(&merge, &row)) == BX_OK)
        status = write_row(out, row, &ending);
    return status == BX_EOF ? BX_OK : status;
}

bx_status bx_sort(bx_table *table, const bx_sort_key *keys, size_t count,
                  const bx_sort_options *options, FILE *out)
{
    int numeric;
    bx_status status = check(table, keys, count, options, out, &numeric);
    if (status != BX_OK)
        return status;
    sorter s = {.table = table, .runs = {.dir = options->temp_dir, .files = {-1, -1}}};
    s.order = (sort_order){.keys = keys, .count = count, .delimiter = table->delimiter,
                           .missing_token = options->missing_token};
    s.runs.order = &s.order;
    if (numeric && !(s.order.locale = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0)))
        return BX_NOMEM;
    void *block = malloc(options->memory);
    status = block ? BX_OK : BX_NOMEM;
    if (block) {
        size_t longest = longest_row(options->memory, count);
        lay_out(&s, block, options->memory, longest);
        size_t cap = table->lines->max_bytes;
        if (longest < cap)
            table->lines->max_bytes = longest;
        status = read_table(&s);
        table->lines->max_bytes = cap;
        if (status == BX_EOF)
            status = s.runs.count ? write_runs(&s, out) : write_rows(&s, out);
    }

    int saved = errno;
    if (bx_sort_runs_close(&s.runs) != BX_OK && status == BX_OK) {
        status = BX_TEMP;
        saved = errno;
    }
    free(block);
    if (s.order.locale)
        freelocale(s.order.locale);
    errno = saved;
    return status;
}

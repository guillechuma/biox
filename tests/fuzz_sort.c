/* Sort arbitrary bytes under several limits. Limits that accept every line must
   agree on the output, status and diagnostics. The result must also be in
   order according to bx_compare. Built with the small constants of
   tests/sort_small.c, so that a few KiB of input need several merge passes. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L /* fmemopen, open_memstream */
#endif
#include "biox.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    bx_status status, table;
    uint64_t line;
    size_t column;
    char *data;
    size_t len;
} result;

static const bx_slice missing = {(const uint8_t *)"NA", 2};

static bx_table open_table(FILE *f, bx_reader *reader, bx_lines *lines, uint8_t delimiter,
                           int header)
{
    static uint8_t scratch[512];
    rewind(f);
    *reader = bx_reader_init(f, scratch, sizeof scratch);
    *lines = bx_lines_init(reader, SIZE_MAX);
    return bx_table_init(lines, delimiter, header);
}

static result sort(FILE *in, uint8_t delimiter, int header, const bx_sort_key *keys, size_t count,
                   size_t memory, const char *dir)
{
    bx_reader reader;
    bx_lines lines;
    bx_table table = open_table(in, &reader, &lines, delimiter, header);
    bx_sort_options options = {.memory = memory, .temp_dir = dir, .missing_token = missing};
    result r = {0};
    FILE *out = open_memstream(&r.data, &r.len);
    assert(out);
    r.status = bx_sort(&table, keys, count, &options, out);
    assert(!fclose(out) && lines.max_bytes == SIZE_MAX);
    r.table = table.status;
    r.line = table.line;
    r.column = table.error_column;
    assert(r.table == BX_EOF || (r.status != BX_OK && !r.len));
    bx_table_free(&table);
    bx_lines_free(&lines);
    return r;
}

/* Parse as documented: exact integers first, then binary64. */
static bx_value parse(bx_slice field, int numeric)
{
    bx_value v = {0};
    if (!field.len || bx_slice_equal(field, missing))
        return v;
    if (!numeric)
        assert(bx_value_parse(field, BX_TYPE_TEXT, &v) == BX_OK);
    else if (bx_value_parse(field, BX_TYPE_I64, &v) != BX_OK) {
        bx_slice digits = field.data[0] == '+' ? (bx_slice){field.data + 1, field.len - 1} : field;
        if (bx_value_parse(digits, BX_TYPE_U64, &v) != BX_OK)
            assert(bx_value_parse(field, BX_TYPE_F64, &v) == BX_OK);
    }
    return v;
}

static int compare(bx_value a, bx_value b, int descending)
{
    if (a.type == BX_TYPE_UNKNOWN || b.type == BX_TYPE_UNKNOWN)
        return (a.type == BX_TYPE_UNKNOWN) - (b.type == BX_TYPE_UNKNOWN);
    int order;
    assert(bx_compare(a, b, &order) == BX_OK);
    return descending ? -order : order;
}

static void check_order(const result *r, uint8_t delimiter, int header, const bx_sort_key *keys,
                        size_t count)
{
    FILE *f = fmemopen(r->data, r->len, "rb");
    assert(f);
    bx_reader reader;
    bx_lines lines;
    bx_table table = open_table(f, &reader, &lines, delimiter, header);
    bx_buf previous = {0};
    bx_status status;
    uint64_t rows = 0;
    while ((status = bx_table_next(&table)) == BX_OK) {
        if (header && table.line == 1)
            continue;
        int order = 0;
        for (size_t i = 0; rows && !order && i < count; ++i) {
            size_t column = keys[i].column.index;
            bx_slice before;
            assert(bx_field(bx_line_content(bx_buf_view(&previous)), delimiter, column,
                            &before) == BX_OK);
            order = compare(parse(before, keys[i].numeric),
                            parse(table.row.data[column], keys[i].numeric), keys[i].descending);
        }
        assert(order <= 0);
        bx_buf_clear(&previous);
        assert(bx_buf_append(&previous, table.raw) == BX_OK);
        ++rows;
    }
    assert(status == BX_EOF && table.line == r->line);
    bx_buf_free(&previous);
    bx_table_free(&table);
    bx_lines_free(&lines);
    assert(!fclose(f));
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 4)
        return 0;
    /* Three bytes choose the task, the rest is the table. */
    int header = data[0] & 1;
    size_t count = 1 + (data[0] >> 1) % 3;
    static const uint8_t delimiters[] = {'\t', ',', '\r', '\n'};
    uint8_t delimiter = delimiters[data[0] >> 6];
    bx_sort_key keys[3];
    for (size_t i = 0; i < 3; ++i)
        keys[i] = (bx_sort_key){.column = {.index = (data[1] >> (2 * i)) % 4 % 3},
                                .numeric = data[2] >> i & 1, .descending = data[2] >> (3 + i) & 1};
    size_t extra = data[1];
    data += 3;
    size -= 3;

    FILE *in = fmemopen((void *)(uintptr_t)data, size, "rb");
    assert(in);
    result whole = sort(in, delimiter, header, keys, count, 1 << 20, NULL);
    assert(whole.status != BX_LIMIT && whole.status != BX_TEMP && whole.status != BX_IO);
    if (whole.status == BX_OK) {
        assert(whole.len >= size && whole.len <= size + 2);
        if (whole.len)
            check_order(&whole, delimiter, header, keys, count);
    }
    const size_t limits[] = {4096 + extra, 9000 + 7 * extra};
    for (size_t i = 0; i < 4; ++i) {
        result r = sort(in, delimiter, header, keys, count, limits[i / 2], i % 2 ? "/tmp" : NULL);
        /* A long line, or without files too many rows, can end it early. */
        int limited = r.status == BX_LIMIT && (r.table == BX_LIMIT || !(i % 2));
        if (!limited) {
            assert(r.status == whole.status && r.table == whole.table);
            assert(r.line == whole.line && r.column == whole.column);
            assert(r.len == whole.len && !memcmp(r.data, whole.data, r.len));
        }
        free(r.data);
    }
    free(whole.data);
    assert(!fclose(in));
    return 0;
}

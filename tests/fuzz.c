#include "biox.h"
#include <assert.h>
#include <math.h>

static void fuzz_projection(const bx_table *table, bx_slice input)
{
    size_t indices[4];
    size_t count = 1 + input.data[0] % 4;
    for (size_t i = 0; i < count; ++i)
        indices[i] = input.data[i % input.len] % table->width;

    FILE *out = tmpfile();
    assert(out && bx_table_write(table, indices, count, out) == BX_OK);
    rewind(out);
    uint8_t scratch[8];
    bx_reader reader = bx_reader_init(out, scratch, sizeof scratch);
    bx_lines lines = bx_lines_init(&reader, SIZE_MAX);
    bx_table result = bx_table_init(&lines, table->delimiter, 0);
    assert(bx_table_next(&result) == BX_OK && result.width == count);
    for (size_t i = 0; i < count; ++i)
        assert(bx_slice_equal(result.row.data[i], table->row.data[indices[i]]));
    assert(bx_table_next(&result) == BX_EOF);
    bx_table_free(&result);
    bx_lines_free(&lines);
    assert(!fclose(out));
}

/* Reread a table whose headerless scan ended with status at line. Only the
   header row can be judged differently; later rows must agree. */
static void fuzz_header(bx_reader *reader, uint8_t delim, bx_status status, uint64_t line)
{
    bx_lines lines = bx_lines_init(reader, SIZE_MAX);
    bx_table table = bx_table_init(&lines, delim, 1);
    bx_status first = bx_table_next(&table);
    if (first == BX_OK) {
        for (size_t i = 0; i < table.width; ++i) {
            size_t index;
            assert(table.row.data[i].len);
            assert(bx_table_column(&table, table.row.data[i], &index) == BX_OK && index == i);
        }
        bx_status end;
        while ((end = bx_table_next(&table)) == BX_OK)
            assert(table.row.len == table.width);
        assert(end == status && table.line == line);
    } else if (first == BX_NO_HEADER) {
        assert(status == BX_EOF && !line);
    } else {
        assert(table.error_column && table.error_column <= table.width);
        bx_slice name = table.row.data[table.error_column - 1];
        size_t i = 0;
        while (i + 1 < table.error_column && !bx_slice_equal(table.row.data[i], name))
            ++i;
        assert(name.len ? first == BX_DUPLICATE_NAME && i + 1 < table.error_column
                        : first == BX_EMPTY_NAME);
    }
    bx_table_free(&table);
    bx_lines_free(&lines);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    uint8_t delim = size ? data[size / 2] : 0;
    bx_slice input = {data, size};
    bx_predicate p;
    if (bx_predicate_parse(input, &p) == BX_OK) {
        int matches;
        assert(bx_predicate_test(&p, p.rhs, &matches) == BX_OK);
        assert(matches == (p.op == BX_EQ || p.op == BX_LE || p.op == BX_GE));
    }
    bx_type type;
    assert(bx_type_infer(input, &type) == BX_OK);
    assert(type >= BX_TYPE_UNKNOWN && type <= BX_TYPE_TEXT);
    assert((type == BX_TYPE_UNKNOWN) == (size == 0));
    if (type == BX_TYPE_I64) {
        int64_t parsed;
        assert(bx_parse_i64(input, &parsed) == BX_OK);
    } else if (type == BX_TYPE_U64) {
        uint64_t parsed;
        assert(bx_parse_u64(input, &parsed) == BX_OK && parsed > INT64_MAX);
    } else if (type == BX_TYPE_F64) {
        double parsed;
        assert(bx_parse_f64(input, &parsed) == BX_OK);
    }
    double x = 42;
    int64_t i64 = 42;
    if (bx_parse_f64(input, &x) == BX_OK)
        assert(isfinite(x));
    else
        assert(x == 42);
    if (bx_parse_i64(input, &i64) != BX_OK)
        assert(i64 == 42);

    bx_moments full = {0}, left = {0}, right = {0};
    for (size_t j = 0; j < size; ++j) {
        double value = (double)data[j] - 128;
        assert(bx_moments_add(&full, value) == BX_OK);
        assert(bx_moments_add(j < size / 2 ? &left : &right, value) == BX_OK);
    }
    assert(bx_moments_merge(&left, &right) == BX_OK);
    bx_summary a, b;
    assert(bx_moments_summary(&full, 0, &a) == BX_OK);
    assert(bx_moments_summary(&left, 0, &b) == BX_OK);
    assert(a.count == b.count && a.sum == b.sum);
    assert(fabs(a.variance - b.variance) <= 1e-9 * (1 + a.variance));
    bx_slices fields = {0};
    assert(bx_split(input, delim, SIZE_MAX, &fields) == BX_OK);
    bx_map map = {0};
    size_t start_field = 0, count = 0;
    for (size_t i = 0; i <= size; ++i) {
        if (i < size && data[i] != delim)
            continue;
        assert(count < fields.len);
        bx_slice part = fields.data[count++];
        if (count <= 128) {
            bx_slice selected;
            assert(bx_field(input, delim, count - 1, &selected) == BX_OK);
            assert(bx_slice_equal(part, selected));
        }
        assert(part.len == i - start_field);
        assert(!size || part.data == data + start_field);
        assert(bx_map_add(&map, part, 1) == BX_OK);
        start_field = i + 1;
    }
    assert(count == fields.len);
    bx_slice missing = input;
    assert(bx_field(input, delim, count, &missing) == BX_NOT_FOUND);
    assert(bx_slice_equal(input, missing));
    size_t cursor = 0, distinct = 0;
    uint64_t frequency, total = 0;
    bx_slice key;
    while (bx_map_next(&map, &cursor, &key, &frequency) == BX_OK) {
        uint64_t found;
        assert(bx_map_get(&map, key, &found) == BX_OK && found == frequency);
        if (count <= 128) {
            uint64_t expected = 0;
            for (size_t j = 0; j < count; ++j)
                expected += (uint64_t)bx_slice_equal(key, fields.data[j]);
            assert(frequency == expected);
        }
        total += frequency;
        ++distinct;
    }
    assert(distinct == map.len && total == count);
    bx_map_free(&map);
    assert(bx_split(input, delim, count - 1, &fields) == BX_LIMIT);
    assert(!fields.len);
    bx_slices_free(&fields);

    FILE *f = tmpfile();
    assert(f);
    assert(bx_write(f, (bx_slice){data, size}) == BX_OK);
    rewind(f);
    uint8_t scratch[64];
    size_t cap = size ? 1 + data[0] % sizeof scratch : 1;
    bx_reader reader = bx_reader_init(f, scratch, cap);
    bx_lines it = bx_lines_init(&reader, SIZE_MAX);
    size_t pos = 0;
    bx_slice line;
    while (pos < size) {
        size_t start = pos;
        while (pos < size && data[pos++] != '\n')
            continue;
        assert(bx_lines_next(&it, &line) == BX_OK);
        assert(bx_slice_equal(line, (bx_slice){data + start, pos - start}));
    }
    assert(bx_lines_next(&it, &line) == BX_EOF);
    bx_lines_free(&it);
    rewind(f);
    it = bx_lines_init(&reader, SIZE_MAX);
    bx_table table = bx_table_init(&it, delim, 0);
    pos = 0;
    bx_status status;
    while ((status = bx_table_next(&table)) == BX_OK) {
        assert(table.row.len == table.width && table.width > 0);
        /* Limit temporary file I/O to one projection per input. */
        if (table.line == 1 && delim != '\n')
            fuzz_projection(&table, input);
        for (size_t j = 0; j < table.width; ++j) {
            if (j)
                assert(pos < size && data[pos++] == delim);
            bx_slice field = table.row.data[j];
            assert(field.len <= size - pos);
            assert(bx_slice_equal(field, (bx_slice){data + pos, field.len}));
            pos += field.len;
        }
        assert(table.ending.len <= size - pos);
        assert(bx_slice_equal(table.ending, (bx_slice){data + pos, table.ending.len}));
        pos += table.ending.len;
    }
    assert((status == BX_EOF && pos == size) ||
           (status == BX_WIDTH && table.width != table.row.len));
    uint64_t last = table.line;
    bx_table_free(&table);
    bx_lines_free(&it);
    rewind(f);
    fuzz_header(&reader, delim, status, last);
    rewind(f);
    it = bx_lines_init(&reader, SIZE_MAX);
    table = bx_table_init(&it, delim, 0);
    bx_groups groups = {0};
    bx_column_ref first = {0};
    if (bx_groups_read(&table, first, first, (bx_slice){0}, &groups) == BX_OK) {
        uint64_t rows = 0;
        for (size_t j = 0; j < groups.index.len; ++j) {
            uint64_t id;
            assert(bx_map_get(&groups.index, groups.entries[j].key, &id) == BX_OK && id == j);
            rows += groups.entries[j].moments.count + groups.entries[j].moments.missing;
        }
        assert(rows == groups.rows && rows == table.line);
    }
    bx_groups_free(&groups);
    bx_table_free(&table);
    bx_lines_free(&it);
    assert(!fclose(f));
    if (!size)
        return 0;
    size_t split = data[0] % size;
    bx_stats stats = {0};
    assert(bx_stats_update(&stats, (bx_slice){data, split}) == BX_OK);
    assert(bx_stats_update(&stats, (bx_slice){data + split, size - split}) == BX_OK);
    size_t lines = 1;
    for (size_t i = 1; i < size; ++i)
        if (data[i-1] == '\n')
            ++lines;
    assert(stats.bytes == size && bx_stats_lines(&stats) == lines);
    return 0;
}

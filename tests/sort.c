/* bx_sort as built for users, with limits of 1 MiB and more. sort_small.c
   compares it with a model and fails its calls. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "biox.h"

#include <assert.h>
#include <errno.h>
#include <fenv.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { MIB = 1 << 20 };

/* The formula in biox.h. */
static size_t longest(size_t memory, size_t count)
{
    return memory / 2 - 50176 - 20 * count;
}

static bx_slice text(const char *s)
{
    return (bx_slice){(const uint8_t *)s, strlen(s)};
}

static const bx_sort_key by_number = {.column = {.index = 0}, .numeric = 1};
static const bx_sort_key by_text = {.column = {.index = 0}};

/* Input that is generated, not stored: rows of the given lengths, each a digit
   that falls from 9, a tab, filler and LF. */
typedef struct {
    const size_t *rows;
    size_t count, row, position;
    int unterminated;   /* no LF after the last row */
    bx_status end;      /* after the last row; BX_EOF if zero */
    uint64_t given;
} rows_source;

static uint8_t row_byte(const rows_source *s, size_t row, size_t position)
{
    if (position + 1 == s->rows[row] && !(s->unterminated && row + 1 == s->count))
        return '\n';
    return position == 0 ? (uint8_t)('9' - row % 10) : position == 1 ? '\t' : 'x';
}

static bx_status next_rows(void *context, void *scratch, size_t capacity, bx_slice *chunk)
{
    rows_source *s = context;
    uint8_t *out = scratch;
    size_t n = 0;
    while (n < capacity && s->row < s->count) {
        out[n++] = row_byte(s, s->row, s->position++);
        if (s->position == s->rows[s->row]) {
            ++s->row;
            s->position = 0;
        }
    }
    s->given += n;
    if (!n)
        return s->end ? s->end : BX_EOF;
    *chunk = (bx_slice){out, n};
    return BX_OK;
}

typedef struct {
    bx_status status, table;
    int error;
    uint64_t line;
    size_t column, spill;
    bx_slice name;
    char *data;
    size_t len;
} outcome;

/* Checks that the line cap is restored. The caller frees data. */
static outcome run(bx_reader reader, int header, size_t cap, const bx_sort_key *keys,
                   size_t count, size_t memory, const char *dir)
{
    bx_lines lines = bx_lines_init(&reader, cap);
    bx_table table = bx_table_init(&lines, '\t', header);
    bx_sort_options options = {.memory = memory, .temp_dir = dir, .missing_token = text("NA")};
    outcome r = {0};
    FILE *out = open_memstream(&r.data, &r.len);
    assert(out);
    errno = 0;
    r.status = bx_sort(&table, keys, count, &options, out);
    r.error = errno;
    r.table = table.status;
    r.line = table.line;
    r.column = table.error_column;
    r.name = table.error_name;
    r.spill = lines.spill.cap;
    assert(lines.max_bytes == cap);
    assert(!fclose(out));
    assert(r.table == BX_EOF || (r.status != BX_OK && !r.len));
    bx_table_free(&table);
    bx_lines_free(&lines);
    return r;
}

static uint8_t scratch[65536];

static outcome run_rows(rows_source *source, int header, const bx_sort_key *key, size_t memory,
                        const char *dir)
{
    source->row = source->position = 0;
    source->given = 0;
    bx_reader reader = {.scratch = scratch, .capacity = sizeof scratch,
                        .source = next_rows, .context = source};
    return run(reader, header, SIZE_MAX, key, 1, memory, dir);
}

static outcome run_file(FILE *in, int header, const bx_sort_key *keys, size_t count,
                        size_t memory, const char *dir)
{
    rewind(in);
    bx_reader reader = bx_reader_init(in, scratch, sizeof scratch);
    return run(reader, header, SIZE_MAX, keys, count, memory, dir);
}

/* A caller mistake must leave the table and the output untouched. */
static void arguments(void)
{
    FILE *in = tmpfile(), *out = tmpfile();
    assert(in && out && fputs("b\n1\n", in) >= 0);
    rewind(in);
    bx_reader reader = bx_reader_init(in, scratch, 1);
    bx_lines lines = bx_lines_init(&reader, 100);
    bx_table table = bx_table_init(&lines, '\t', 0);
    const bx_sort_options good = {.memory = MIB};
    bx_sort_options bad[] = {{.memory = MIB - 1}, {.memory = MIB, .temp_dir = ""},
                             {.memory = MIB, .missing_token = {NULL, 1}}};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; ++i)
        assert(bx_sort(&table, &by_text, 1, &bad[i], out) == BX_INVALID);
    assert(bx_sort(&table, &by_text, 0, &good, out) == BX_INVALID);
    assert(bx_sort(&table, NULL, 1, &good, out) == BX_INVALID);
    assert(bx_sort(&table, &by_text, 1, &good, NULL) == BX_INVALID);
    const bx_sort_key none = {.column = {.index = SIZE_MAX}};
    const bx_sort_key broken = {.column = {.name = {NULL, 1}}};
    const bx_sort_key named[] = {by_number, {.column = {.name = text("b")}}};
    assert(bx_sort(&table, &none, 1, &good, out) == BX_INVALID);
    assert(bx_sort(&table, &broken, 1, &good, out) == BX_INVALID);
    assert(bx_sort(&table, named, 2, &good, out) == BX_NO_HEADER);

    /* Only numeric keys need nearest rounding. */
    assert(!fesetround(FE_DOWNWARD));
    bx_status numeric = bx_sort(&table, &by_number, 1, &good, out);
    assert(!table.line && table.status == BX_OK && lines.max_bytes == 100 && !ftell(in));
    bx_status plain = bx_sort(&table, &by_text, 1, &good, out);
    assert(!fesetround(FE_TONEAREST));
    assert(numeric == BX_FENV && plain == BX_OK && ftell(out) == 4);
    /* The table is used up now. */
    assert(bx_sort(&table, &by_text, 1, &good, out) == BX_INVALID && ftell(out) == 4);
    bx_table_free(&table);
    bx_lines_free(&lines);
    assert(!fclose(in) && !fclose(out));
}

/* A table that a caller has begun to read is refused, although its status is
   still BX_OK: the rows already read would be missing. */
static void partly_read(void)
{
    FILE *in = tmpfile(), *out = tmpfile();
    assert(in && out && fputs("b\na\n", in) >= 0);
    rewind(in);
    bx_reader reader = bx_reader_init(in, scratch, sizeof scratch);
    bx_lines lines = bx_lines_init(&reader, 100);
    bx_table table = bx_table_init(&lines, '\t', 0);
    const bx_sort_options options = {.memory = MIB};
    assert(bx_table_next(&table) == BX_OK && table.status == BX_OK);
    assert(bx_sort(&table, &by_text, 1, &options, out) == BX_INVALID && !ftell(out));
    assert(table.line == 1 && table.status == BX_OK && lines.max_bytes == 100);
    assert(bx_table_next(&table) == BX_OK && bx_slice_equal(table.raw, text("a\n")));
    bx_table_free(&table);
    bx_lines_free(&lines);
    assert(!fclose(in) && !fclose(out));
}

static void diagnostics(void)
{
    const bx_sort_key second = {.column = {.index = 1}, .numeric = 1};
    const bx_sort_key named = {.column = {.name = text("n")}, .numeric = 1};
    const bx_sort_key absent = {.column = {.name = text("q")}};
    const struct {
        const char *input;
        int header;
        const bx_sort_key *key;
        bx_status status, table;
        uint64_t line;
        size_t column;
    } cases[] = {
        {"", 0, &by_text, BX_OK, BX_EOF, 0, 0},
        {"", 1, &by_text, BX_NO_HEADER, BX_NO_HEADER, 0, 0},
        {"k\tn\n", 1, &named, BX_OK, BX_EOF, 1, 0},
        {"k\tn", 1, &named, BX_OK, BX_EOF, 1, 0},
        {"k\tn\na\t1\nb\tx\n", 1, &named, BX_INVALID, BX_OK, 3, 2},
        {"k\tn\na\t1\nb\tx", 1, &named, BX_INVALID, BX_OK, 3, 2},
        {"a\t18446744073709551616\n", 0, &second, BX_OVERFLOW, BX_OK, 1, 2},
        {"a\t1\na\t1e999\n", 0, &second, BX_RANGE, BX_OK, 2, 2},
        {"a\t1\na\n", 0, &second, BX_WIDTH, BX_WIDTH, 2, 0},
        {"a\n", 0, &second, BX_NOT_FOUND, BX_OK, 1, 2},
        {"k\tn\n", 1, &absent, BX_NOT_FOUND, BX_OK, 1, 0},
        {"k\t\n", 1, &by_text, BX_EMPTY_NAME, BX_EMPTY_NAME, 1, 2},
        {"k\tk\n", 1, &by_text, BX_DUPLICATE_NAME, BX_DUPLICATE_NAME, 1, 2},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; ++i) {
        FILE *in = tmpfile();
        assert(in && fputs(cases[i].input, in) >= 0);
        outcome r = run_file(in, cases[i].header, cases[i].key, 1, MIB, NULL);
        assert(r.status == cases[i].status && r.table == cases[i].table);
        assert(r.line == cases[i].line && r.column == cases[i].column);
        assert((r.name.len == 1) == (cases[i].key == &absent));
        assert(r.len == (r.status == BX_OK ? strlen(cases[i].input) : 0));
        free(r.data);
        assert(!fclose(in));
    }
    assert(!strcmp(bx_status_string(BX_TEMP), "temporary storage error"));
}

/* The formula is exact: that length is accepted in every position, also as the
   header and with several merge passes, and one more byte never is. */
static void longest_rows(const char *dir)
{
    const size_t limits[] = {MIB, MIB + 7, 3 * MIB + 1001};
    for (size_t i = 0; i < sizeof limits / sizeof *limits; ++i) {
        const size_t memory = limits[i], most = longest(memory, 1);
        size_t rows[] = {most, most, 3, most, most, 9};
        rows_source source = {.rows = rows, .count = 6, .unterminated = 1};
        for (int header = 0; header < 2; ++header) {
            outcome r = run_rows(&source, header, &by_number, memory, dir);
            assert(r.status == BX_OK && r.line == 6);
            /* Rows were in descending order. The last one gains an LF. */
            assert(r.len == 4 * most + 3 + 9 + 1);
            const char *p = r.data;
            for (size_t j = 0; j < 6; ++j) {
                size_t row = header ? (j ? 6 - j : 0) : 5 - j;
                size_t len = rows[row] + (row == 5);
                assert(p[0] == (char)('9' - row) && p[len - 1] == '\n');
                assert(!memchr(p, '\n', len - 1));
                p += len;
            }
            free(r.data);
            r = run_rows(&source, header, &by_number, memory, NULL);
            assert(r.status == BX_LIMIT && r.table == BX_OK && r.line > 1);
            free(r.data);
        }
        for (size_t j = 0; j < 6; ++j) {
            size_t saved = rows[j];
            rows[j] = most + 1;
            outcome r = run_rows(&source, 1, &by_number, memory, dir);
            assert(r.status == BX_LIMIT && r.table == BX_LIMIT && r.line == j);
            free(r.data);
            rows[j] = saved;
        }
        /* It is refused even where everything would fit. */
        size_t alone = most + 1;
        source = (rows_source){.rows = &alone, .count = 1};
        outcome r = run_rows(&source, 0, &by_number, memory, dir);
        assert(r.status == BX_LIMIT && r.table == BX_LIMIT && !r.line);
        free(r.data);
    }
}

/* A long line is refused while it is read, not after. */
static void early_refusal(const char *dir)
{
    const size_t rows[] = {4, (size_t)1 << 40};
    rows_source source = {.rows = rows, .count = 2};
    outcome r = run_rows(&source, 0, &by_text, MIB, dir);
    assert(r.status == BX_LIMIT && r.table == BX_LIMIT && r.line == 1);
    assert(source.given <= longest(MIB, 1) + 2 * sizeof scratch);
    assert(r.spill <= 2 * longest(MIB, 1));
    free(r.data);
}

/* A smaller cap of the caller still applies, and run() checks that every
   outcome restores it. */
static void smaller_cap(const char *dir)
{
    const size_t rows[] = {50, 100, 20};
    for (size_t cap = 99; cap <= 100; ++cap) {
        rows_source source = {.rows = rows, .count = 3};
        bx_reader reader = {.scratch = scratch, .capacity = sizeof scratch,
                            .source = next_rows, .context = &source};
        outcome r = run(reader, 0, cap, &by_text, 1, MIB, dir);
        assert(r.status == (cap == 99 ? BX_LIMIT : BX_OK));
        assert(r.table == (cap == 99 ? BX_LIMIT : BX_EOF) && r.line == (cap == 99 ? 1 : 3));
        free(r.data);
    }
}

/* So many keys that rows are mostly keys, that two runs do not get a full
   buffer each, and finally that no line at all is accepted. */
static void many_keys(const char *dir)
{
    const size_t memory = 4 * MIB, counts[] = {2000, 60000, 102300, 102349, 5000000};
    FILE *in = tmpfile();
    assert(in);
    for (int i = 0; i < 8; ++i)
        fprintf(in, "%d\t%d\n", i % 2, i);
    for (size_t i = 0; i < sizeof counts / sizeof *counts; ++i) {
        size_t count = counts[i];
        bx_sort_key *keys = malloc(count * sizeof *keys);
        assert(keys);
        for (size_t k = 0; k < count; ++k)
            keys[k] = by_number;
        keys[count - 1] = (bx_sort_key){.column = {.index = 1}, .descending = 1};
        outcome r = run_file(in, 0, keys, count, memory, dir);
        if (count * 20 < memory / 2 - 50176 - 4) {
            assert(r.status == BX_OK && r.len == 32);
            assert(!memcmp(r.data, "0\t6\n0\t4\n0\t2\n0\t0\n1\t7\n1\t5\n1\t3\n1\t1\n", 32));
        } else {
            assert(r.status == BX_LIMIT && r.table == BX_LIMIT && !r.line);
        }
        free(r.data);
        free(keys);
    }
    assert(!fclose(in));
}

/* The formula also holds where it leaves only a few bytes, or none. There the
   keys fill the block, so that a few such rows already need merging. */
static void most_keys(const char *dir)
{
    const struct { size_t memory, count, most; } edges[] = {
        {MIB, 23705, 12}, {MIB, 23706, 0}, {MIB + 16, 23705, 20}, {MIB + 16, 23706, 0},
        {MIB + 18, 23706, 1}, {MIB + 18, 23707, 0}
    };
    for (size_t i = 0; i < sizeof edges / sizeof *edges; ++i) {
        const size_t count = edges[i].count, most = edges[i].most;
        assert(!most || longest(edges[i].memory, count) == most);
        bx_sort_key *keys = malloc(count * sizeof *keys);
        assert(keys);
        for (size_t k = 0; k < count; ++k)
            keys[k] = by_text;
        for (size_t over = 0; over < 2; ++over) {
            size_t len = most + over;
            if (!len)
                continue;
            const size_t rows[] = {len, len, len, len, len};
            rows_source source = {.rows = rows, .count = 5};
            bx_reader reader = {.scratch = scratch, .capacity = sizeof scratch,
                                .source = next_rows, .context = &source};
            outcome r = run(reader, 0, SIZE_MAX, keys, count, edges[i].memory, dir);
            if (over) {
                assert(r.status == BX_LIMIT && r.table == BX_LIMIT && !r.line);
            } else {
                assert(r.status == BX_OK && r.len == 5 * len);
                for (size_t j = 0; j < 5; ++j) /* rows were in descending order */
                    assert(r.data[j * len] == (len == 1 ? '\n' : (char)('5' + j)));
            }
            free(r.data);
        }
        free(keys);
    }
}

enum { ROWS = 60000 };

/* Row i holds the number at(i). Check that output is the numbers in order, and
   rows with the same number in input order. */
static void check_order(size_t (*at)(size_t), size_t distinct, const char *dir)
{
    FILE *in = tmpfile();
    assert(in);
    for (size_t i = 0; i < ROWS; ++i)
        fprintf(in, "%zu\t%zu\n", at(i), i);
    outcome whole = run_file(in, 0, &by_number, 1, 64 * MIB, NULL);
    outcome split = run_file(in, 0, &by_number, 1, MIB, dir);
    outcome refused = run_file(in, 0, &by_number, 1, MIB, NULL);
    assert(whole.status == BX_OK && split.status == BX_OK && split.line == ROWS);
    assert(whole.len == split.len && !memcmp(whole.data, split.data, whole.len));
    assert(refused.status == BX_LIMIT && refused.table == BX_OK && refused.line < ROWS);
    size_t last = 0, last_row = 0, seen = 0;
    char *p = split.data;
    for (size_t i = 0; i < ROWS; ++i) {
        size_t value = strtoull(p, &p, 10), row = strtoull(p, &p, 10);
        assert(*p++ == '\n' && at(row) == value);
        assert(!i || value > last || (value == last && row > last_row));
        seen += !i || value > last;
        last = value;
        last_row = row;
    }
    assert(p == split.data + split.len && seen == distinct);
    free(whole.data);
    free(split.data);
    free(refused.data);
    assert(!fclose(in));
}

static size_t ascending(size_t i) { return i; }
static size_t descending(size_t i) { return ROWS - i; }
static size_t shuffled(size_t i) { return i * 7919 % ROWS; }
static size_t equal(size_t i) { (void)i; return 5; }
static size_t few(size_t i) { return i * 7919 % 10; }

static void failures(const char *dir)
{
    size_t rows[200];
    for (size_t i = 0; i < 200; ++i)
        rows[i] = 20000;
    /* The input fails at its very end, after runs were stored. */
    const bx_status ends[] = {BX_IO, BX_CORRUPT, BX_TRUNCATED};
    for (size_t i = 0; i < 3; ++i) {
        rows_source source = {.rows = rows, .count = 200, .end = ends[i]};
        outcome r = run_rows(&source, 0, &by_text, MIB, dir);
        assert(r.status == ends[i] && r.table == ends[i] && r.line == 200);
        free(r.data);
    }
    /* So does the output. The table's status tells the two apart. */
    for (int spilled = 0; spilled < 2; ++spilled) {
        rows_source source = {.rows = rows, .count = spilled ? 200 : 20};
        bx_reader reader = {.scratch = scratch, .capacity = sizeof scratch,
                            .source = next_rows, .context = &source};
        bx_lines lines = bx_lines_init(&reader, 30000);
        bx_table table = bx_table_init(&lines, '\t', spilled);
        bx_sort_options options = {.memory = MIB, .temp_dir = dir};
        FILE *out = fopen("/dev/null", "r");
        assert(out);
        assert(bx_sort(&table, &by_text, 1, &options, out) == BX_IO);
        assert(table.status == BX_EOF && lines.max_bytes == 30000);
        assert(!fclose(out));
        bx_table_free(&table);
        bx_lines_free(&lines);
    }
    /* A bad directory matters only once rows do not fit. */
    for (size_t count = 20; count <= 200; count += 180) {
        rows_source source = {.rows = rows, .count = count};
        outcome r = run_rows(&source, 0, &by_text, MIB, "/nonexistent/biox");
        assert(r.status == (count == 20 ? BX_OK : BX_TEMP));
        assert(count == 20 || (r.error == ENOENT && r.table == BX_OK && !r.len));
        free(r.data);
    }
    /* Longer than the whole block, so that sanitizers see an unchecked copy. */
    static char deep[2 * MIB];
    memset(deep, 'd', sizeof deep - 1);
    rows_source source = {.rows = rows, .count = 200};
    outcome r = run_rows(&source, 0, &by_text, MIB, deep);
    assert(r.status == BX_TEMP && r.error == ENAMETOOLONG && r.table == BX_OK && !r.len);
    free(r.data);
}

static void pipes(void)
{
    static const char input[] = "k\tn\nb\t2\na\t10\nc\t\nd\t1";
    int fds[2];
    assert(!pipe(fds) && write(fds[1], input, sizeof input - 1) == sizeof input - 1);
    assert(!close(fds[1]));
    FILE *in = fdopen(fds[0], "rb");
    assert(in);
    const bx_sort_key key = {.column = {.name = text("n")}, .numeric = 1, .descending = 1};
    outcome r = run(bx_reader_init(in, scratch, 5), 1, SIZE_MAX, &key, 1, MIB, NULL);
    assert(r.status == BX_OK && bx_slice_equal((bx_slice){(uint8_t *)r.data, r.len},
                                               text("k\tn\na\t10\nb\t2\nd\t1\nc\t\n")));
    free(r.data);
    assert(!fclose(in));
}

int main(void)
{
    char dir[] = "/tmp/biox-sort-XXXXXX";
    assert(mkdtemp(dir));
    arguments();
    partly_read();
    diagnostics();
    longest_rows(dir);
    early_refusal(dir);
    smaller_cap(dir);
    many_keys(dir);
    most_keys(dir);
    check_order(ascending, ROWS, dir);
    check_order(descending, ROWS, dir);
    check_order(shuffled, ROWS, dir);
    check_order(equal, 1, dir);
    check_order(few, 10, dir);
    failures(dir);
    pipes();
    assert(!rmdir(dir)); /* fails if any temporary file is left */
    puts("sort tests passed");
    return 0;
}

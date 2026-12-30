/* Fail every allocation of each scan, standalone decimal conversion and CLI
   column list in turn (G08). The Makefile compiles their sources for this
   test with the allocator and locale calls renamed to the wrappers below.
   Allocations inside libc are not counted. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "../src/cli_table.h"

#include <assert.h>
#include <errno.h>
#include <locale.h>
#include <stdlib.h>
#include <string.h>
#ifdef __APPLE__
#include <xlocale.h>
#endif

static size_t calls, fail_at, live; /* fail_at zero never fails */

static int refuse(void)
{
    if (++calls != fail_at)
        return 0;
    errno = ENOMEM;
    return 1;
}

void *test_malloc(size_t size);
void *test_calloc(size_t count, size_t size);
void *test_realloc(void *old, size_t size);
void test_free(void *p);
locale_t test_newlocale(int mask, const char *name, locale_t base);
void test_freelocale(locale_t locale);

void *test_malloc(size_t size)
{
    void *p = refuse() ? NULL : malloc(size);
    live += p != NULL;
    return p;
}

void *test_calloc(size_t count, size_t size)
{
    void *p = refuse() ? NULL : calloc(count, size);
    live += p != NULL;
    return p;
}

void *test_realloc(void *old, size_t size)
{
    int fresh = !old;
    void *p = refuse() ? NULL : realloc(old, size);
    live += fresh && p;
    return p;
}

void test_free(void *p)
{
    live -= p != NULL;
    free(p);
}

locale_t test_newlocale(int mask, const char *name, locale_t base)
{
    assert(!base); /* otherwise ownership of base would need tracking */
    locale_t locale = refuse() ? (locale_t)0 : newlocale(mask, name, base);
    live += locale != (locale_t)0;
    return locale;
}

void test_freelocale(locale_t locale)
{
    --live;
    freelocale(locale);
}

/* A flat copy of everything a result promises, not of its pointers. */
typedef struct {
    uint8_t data[1 << 15];
    size_t len;
} snapshot;

static void add(snapshot *s, const void *data, size_t len)
{
    assert(len <= sizeof s->data - s->len);
    if (len)
        memcpy(s->data + s->len, data, len);
    s->len += len;
}

static void add_slice(snapshot *s, bx_slice slice)
{
    add(s, &slice.len, sizeof slice.len);
    add(s, slice.data, slice.len);
}

static int same(const snapshot *a, const snapshot *b)
{
    return a->len == b->len && !memcmp(a->data, b->data, a->len);
}

/* Each operation uses one member. Filter has no retained result, so keep the
   output of its last successful scan instead. */
typedef struct {
    bx_groups groups;
    bx_freq freq;
    bx_schema schema;
    bx_moments moments;
    snapshot filtered;
} results;

static void describe(const results *r, snapshot *s)
{
    uint64_t found;
    s->len = 0;
    add(s, &r->groups.rows, sizeof r->groups.rows);
    for (size_t i = 0; i < r->groups.index.len; ++i) {
        const bx_group *group = &r->groups.entries[i];
        assert(bx_map_get(&r->groups.index, group->key, &found) == BX_OK && found == i);
        add_slice(s, group->key);
        add(s, &group->moments, sizeof group->moments);
    }
    add(s, &r->freq.total, sizeof r->freq.total);
    for (size_t i = 0; i < r->freq.counts.len; ++i) {
        const bx_freq_entry *entry = &r->freq.entries[i];
        assert(bx_map_get(&r->freq.counts, entry->value, &found) == BX_OK);
        assert(found == entry->count);
        add_slice(s, entry->value);
        add(s, &entry->count, sizeof entry->count);
    }
    add(s, &r->schema.rows, sizeof r->schema.rows);
    for (size_t i = 0; i < r->schema.width; ++i) {
        const bx_column *column = &r->schema.columns[i];
        add_slice(s, column->name);
        add(s, &column->type, sizeof column->type);
        add(s, &column->missing, sizeof column->missing);
    }
    add(s, &r->moments, sizeof r->moments);
    add(s, r->filtered.data, r->filtered.len);
}

static const bx_selection value_column = {.column = 1, .delimiter = '\t', .header = 1};

static bx_status groups(bx_table *table, results *r)
{
    bx_column_ref key = {.index = 0}, value = {.index = 1};
    return bx_groups_read(table, key, value, (bx_slice){0}, &r->groups);
}

static bx_status frequency(bx_table *table, results *r)
{
    uint64_t line;
    return bx_freq_read(table->lines, value_column, &r->freq, &line);
}

static bx_status schema(bx_table *table, results *r)
{
    return bx_schema_read(table, (bx_slice){0}, &r->schema);
}

static bx_status numeric(bx_table *table, results *r)
{
    uint64_t line;
    return bx_numeric_read(table->lines, value_column, (bx_slice){0}, &r->moments, &line);
}

static bx_status filter(bx_table *table, results *r)
{
    bx_predicate p = {.column = 1, .op = BX_GE, .rhs = {.type = BX_TYPE_I64, .as.i64 = 1}};
    FILE *out = tmpfile();
    assert(out);
    bx_status status = bx_filter(table, &p, (bx_slice){0}, out);
    if (status == BX_OK) { /* partial output is allowed on failure */
        rewind(out);
        r->filtered.len = fread(r->filtered.data, 1, sizeof r->filtered.data, out);
        assert(feof(out) && !ferror(out));
    }
    assert(!fclose(out));
    return status;
}

typedef bx_status operation(bx_table *table, results *r);

/* Free the iterators too: only r may keep allocations. */
static bx_status scan(operation *run, FILE *in, results *r)
{
    uint8_t scratch[5];
    rewind(in);
    bx_reader reader = bx_reader_init(in, scratch, sizeof scratch);
    bx_lines lines = bx_lines_init(&reader, 512);
    bx_table table = bx_table_init(&lines, '\t', 1);
    calls = 0;
    bx_status status = run(&table, r);
    bx_table_free(&table);
    bx_lines_free(&lines);
    return status;
}

static void release(results *r)
{
    bx_groups_free(&r->groups);
    bx_freq_free(&r->freq);
    bx_schema_free(&r->schema);
    assert(!live);
}

static void inject(const char *name, operation *run, FILE *old, FILE *new)
{
    static snapshot before, expected, actual;
    results r = {0};
    assert(scan(run, new, &r) == BX_OK);
    describe(&r, &expected);
    size_t points = calls;
    assert(points);
    release(&r);

    for (size_t n = 1; n <= points; ++n) {
        r = (results){0};
        assert(scan(run, old, &r) == BX_OK);
        describe(&r, &before);
        assert(!same(&before, &expected));
        size_t retained = live;

        fail_at = n;
        bx_status status = scan(run, new, &r);
        fail_at = 0;
        assert(status == BX_NOMEM && calls == n);
        assert(live == retained);
        describe(&r, &actual);
        assert(same(&actual, &before));

        assert(scan(run, new, &r) == BX_OK && calls == points);
        describe(&r, &actual);
        assert(same(&actual, &expected));
        release(&r);
    }
    printf("%s: %zu allocation failures\n", name, points);
}

static void inject_decimal(void)
{
    char text[140];
    int len = snprintf(text, sizeof text, "%0130d.5", 7);
    assert(len == 132); /* long enough for a heap copy */
    bx_slice token = {(const uint8_t *)text, (size_t)len};
    double value = 0;
    calls = 0;
    assert(bx_parse_f64(token, &value) == BX_OK && value == 7.5 && !live);
    size_t points = calls;
    assert(points == 2); /* the locale and the copy */
    for (size_t n = 1; n <= points; ++n) {
        value = 42;
        calls = 0;
        fail_at = n;
        bx_status status = bx_parse_f64(token, &value);
        fail_at = 0;
        assert(status == BX_NOMEM && calls == n);
        assert(value == 42 && !live);
        assert(bx_parse_f64(token, &value) == BX_OK && value == 7.5 && !live);
    }
    printf("decimal: %zu allocation failures\n", points);
}

static void check_columns(const cli_columns *columns)
{
    assert(columns->parts.len == 40 && columns->named);
    for (size_t i = 0; i < 40; ++i)
        assert(columns->indices[i] == (i % 2 ? SIZE_MAX : 0));
}

static void inject_columns(void)
{
    char list[81] = "", rejected[84];
    for (size_t i = 0; i < 20; ++i)
        strcat(list, i ? ",1,a" : "1,a");
    snprintf(rejected, sizeof rejected, "%s,-b", list);
    cli_columns columns;
    calls = 0;
    assert(cli_columns_parse(list, &columns) == BX_OK);
    size_t points = calls;
    assert(points > 2); /* the split grows, then the indices */
    check_columns(&columns);
    cli_columns_free(&columns);
    assert(!live);
    for (size_t n = 1; n <= points; ++n) {
        calls = 0;
        fail_at = n;
        bx_status status = cli_columns_parse(list, &columns);
        fail_at = 0;
        assert(status == BX_NOMEM && calls == n);
        /* A failure owns nothing, so there is nothing for the caller to free. */
        assert(!columns.parts.data && !columns.indices && !live);
        assert(cli_columns_parse(list, &columns) == BX_OK);
        check_columns(&columns);
        cli_columns_free(&columns);
        assert(!live);
    }
    assert(cli_columns_parse(rejected, &columns) == BX_INVALID && !live);
    printf("columns: %zu allocation failures\n", points);
}

int main(void)
{
    FILE *old = tmpfile(), *integers = tmpfile(), *decimals = tmpfile();
    assert(old && integers && decimals);
    assert(fputs("id\tq\nold\t7.5\nkept\t\n", old) >= 0);
    /* The audit's G08 input. Values of 128 bytes or more need a heap copy. */
    assert(fputs("key\tv\n", integers) >= 0 && fputs("key\tv\n", decimals) >= 0);
    for (int i = 0; i < 32; ++i) {
        assert(fprintf(integers, "k%03d\t%0130d\n", i, i) > 0);
        /* Schema and filter convert only decimal syntax. */
        assert(fprintf(decimals, "k%03d\t%0130d.5\n", i, i) > 0);
    }
    inject("groups", groups, old, integers);
    inject("frequency", frequency, old, integers);
    inject("schema", schema, old, decimals);
    inject("numeric", numeric, old, integers);
    inject("filter", filter, old, decimals);
    inject_decimal();
    inject_columns();
    assert(!fclose(old) && !fclose(integers) && !fclose(decimals));
    puts("allocation failure tests passed");
    return 0;
}

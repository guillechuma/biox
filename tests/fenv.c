/* Standalone consumer: only the public header and the library archive. */
#include "biox.h"

#include <assert.h>
#include <fenv.h>
#include <float.h>
#include <string.h>

#define S(s) ((bx_slice){(const uint8_t *)(s), sizeof(s) - 1})

static void scalar(int mode)
{
    assert(fesetround(FE_TONEAREST) == 0);
    bx_moments acc = {0}, other = {0};
    assert(bx_moments_add(&acc, DBL_MAX) == BX_OK);
    assert(bx_moments_add(&other, DBL_MAX) == BX_OK);
    bx_moments saved = acc;
    assert(fesetround(mode) == 0);
    int nearest = mode == FE_TONEAREST;
    bx_status expected = nearest ? BX_OK : BX_FENV;
    double x = 7;
    assert(bx_parse_f64(S("1e400"), &x) == (nearest ? BX_RANGE : BX_FENV));
    assert(bx_parse_f64(S("-1e400"), &x) == (nearest ? BX_RANGE : BX_FENV));
    assert(bx_parse_f64(S("1e-400"), &x) == (nearest ? BX_RANGE : BX_FENV));
    assert(x == 7 && fegetround() == mode);
    assert(bx_parse_f64(S("5e-324"), &x) == expected);
    assert(x == (nearest ? DBL_TRUE_MIN : 7));
    assert(bx_moments_add(&acc, DBL_MAX) == (nearest ? BX_OVERFLOW : BX_FENV));
    assert(!memcmp(&saved, &acc, sizeof acc));
    assert(bx_moments_merge(&acc, &other) == (nearest ? BX_OVERFLOW : BX_FENV));
    assert(!memcmp(&saved, &acc, sizeof acc));
    bx_summary summary = {.mean = 7};
    assert(bx_moments_summary(&acc, 0, &summary) == expected);
    assert(summary.mean == (nearest ? DBL_MAX : 7));

    /* Counting reads needs no rounding. Their summary does, even without reads. */
    bx_seq_stats reads = {0}, merged = {0};
    const bx_seq read = {.sequence = S("ACG"), .quality = S("I5!"), .has_quality = 1};
    bx_seq_summary seq = {.mean_length = 7};
    assert(bx_seq_stats_summary(&reads, &seq) == expected && seq.mean_length == (nearest ? 0 : 7));
    assert(bx_seq_stats_add(&reads, &read) == BX_OK && bx_seq_stats_end(&reads) == BX_OK);
    assert(bx_seq_stats_merge(&merged, &reads) == BX_OK);
    seq.mean_length = 7;
    assert(bx_seq_stats_summary(&merged, &seq) == expected && seq.mean_length == (nearest ? 1.5 : 7));
    bx_seq_stats_free(&reads);
    bx_seq_stats_free(&merged);

    bx_type type = BX_TYPE_BOOL;
    assert(bx_type_infer(S("1e400"), &type) == expected);
    assert(type == (nearest ? BX_TYPE_TEXT : BX_TYPE_BOOL));
    assert(bx_type_infer(S("1.5"), &type) == expected);
    assert(type == (nearest ? BX_TYPE_F64 : BX_TYPE_BOOL));
    assert(bx_type_infer(S("42"), &type) == BX_OK && type == BX_TYPE_I64);
    assert(bx_type_infer(S("example"), &type) == BX_OK && type == BX_TYPE_TEXT);
    assert(bx_type_infer(S(".name"), &type) == BX_OK && type == BX_TYPE_TEXT);
    assert(bx_type_infer(S("-.5"), &type) == expected);
    assert(type == (nearest ? BX_TYPE_F64 : BX_TYPE_TEXT));
    assert(bx_type_infer(S("1e+"), &type) == expected);
    assert(type == BX_TYPE_TEXT);
    bx_value v;
    assert(bx_value_parse(S("1"), BX_TYPE_I64, &v) == BX_OK);
    bx_predicate p;
    assert(bx_predicate_parse(S("1 == 1"), &p) == BX_OK);
    bx_value decimal = {.type = BX_TYPE_F64, .as.f64 = 1.5};
    int order, matches;
    assert(bx_compare(v, decimal, &order) == BX_OK && order < 0);
    assert(bx_predicate_test(&p, decimal, &matches) == BX_OK && !matches);
    assert(bx_value_parse(S("1.5"), BX_TYPE_F64, &v) == expected);
    assert(bx_predicate_parse(S("2 == 1.5"), &p) == expected);
    if (nearest) {
        assert(v.type == BX_TYPE_F64 && v.as.f64 == 1.5);
        assert(p.column == 1 && p.rhs.type == BX_TYPE_F64 && p.rhs.as.f64 == 1.5);
    } else {
        assert(v.type == BX_TYPE_I64 && v.as.i64 == 1);
        assert(p.column == 0 && p.rhs.type == BX_TYPE_I64 && p.rhs.as.i64 == 1);
    }
    assert(fegetround() == mode);
}

static void untouched(FILE *in, FILE *out, const bx_table *table)
{
    assert(ftell(in) == 0 && !feof(in) && ftell(out) == 0);
    assert(table->status == BX_OK && !table->line && !table->width && !table->error_column);
    assert(table->lines->status == BX_OK && !table->lines->pending.len);
}

static void reset(bx_table *table, bx_lines *lines, bx_reader *reader)
{
    bx_table_free(table);
    bx_lines_free(lines);
    rewind(reader->stream);
    *lines = bx_lines_init(reader, SIZE_MAX);
    *table = bx_table_init(lines, '\t', 1);
}

static void scans(int mode, int empty, bx_groups *groups, bx_schema *schema)
{
    FILE *in = tmpfile(), *out = tmpfile();
    assert(in && out);
    if (!empty)
        assert(fputs("key\tx\na\t1.0000000000000001\n", in) >= 0);
    rewind(in);
    uint8_t scratch[32];
    bx_reader reader = bx_reader_init(in, scratch, sizeof scratch);
    bx_lines lines = bx_lines_init(&reader, SIZE_MAX);
    bx_table table = bx_table_init(&lines, '\t', 1);
    bx_selection selection = {.column = 1, .delimiter = '\t', .header = 1};
    bx_column_ref key = {0}, value = {.index = 1};
    bx_slice none = {0};
    bx_moments acc = {.missing = 7};
    uint64_t line = 9;
    assert(fesetround(mode) == 0);
    if (mode != FE_TONEAREST) {
        assert(bx_numeric_read(&lines, selection, none, &acc, &line) == BX_FENV);
        assert(!line && acc.missing == 7 && !acc.count);
        untouched(in, out, &table);
        bx_group *entries = groups->entries;
        assert(bx_groups_read(&table, key, value, none, groups) == BX_FENV);
        assert(groups->entries == entries && groups->rows == 1 && entries[0].moments.sum == 1);
        untouched(in, out, &table);
        bx_column *columns = schema->columns;
        assert(bx_schema_read(&table, none, schema) == BX_FENV);
        assert(schema->columns == columns && schema->rows == 1 && columns[1].type == BX_TYPE_F64);
        untouched(in, out, &table);
        bx_predicate p;
        assert(bx_predicate_parse(S("2 == 1"), &p) == BX_OK);
        assert(bx_filter(&table, &p, none, out) == BX_FENV);
        untouched(in, out, &table);
        p.rhs = (bx_value){.type = BX_TYPE_F64, .as.f64 = 1};
        assert(bx_filter(&table, &p, none, out) == BX_FENV);
        untouched(in, out, &table);
        assert(fegetround() == mode);
        /* Retry on the same table without changing rounding. */
        assert(bx_predicate_parse(S("1 == 'a'"), &p) == BX_OK);
        assert(bx_filter(&table, &p, none, out) == (empty ? BX_NO_HEADER : BX_OK));
        assert(ftell(out) == ftell(in));
    } else {
        assert(bx_numeric_read(&lines, selection, none, &acc, &line) == BX_OK);
        assert(acc.count == 1 && acc.sum == 1 && !line);
        reset(&table, &lines, &reader);
        assert(bx_groups_read(&table, key, value, none, groups) == BX_OK);
        assert(groups->rows == 1 && groups->entries[0].moments.sum == 1);
        reset(&table, &lines, &reader);
        assert(bx_schema_read(&table, none, schema) == BX_OK);
        assert(schema->rows == 1 && schema->columns[1].type == BX_TYPE_F64);
        reset(&table, &lines, &reader);
        bx_predicate p;
        assert(bx_predicate_parse(S("2 == 1"), &p) == BX_OK);
        assert(bx_filter(&table, &p, none, out) == BX_OK);
        assert(ftell(out) == ftell(in));
    }
    assert(fegetround() == mode);
    bx_table_free(&table);
    bx_lines_free(&lines);
    assert(fclose(in) == 0 && fclose(out) == 0);
}

int main(void)
{
    fenv_t original;
    assert(fegetenv(&original) == 0);
    /* Ordinary arithmetic must observe dynamic rounding in this build. */
    assert(fesetround(FE_UPWARD) == 0);
    double one = 1.0, step = 0x1p-54;
    assert(one + step > one);
    bx_groups groups = {0};
    bx_schema schema = {0};
    const int modes[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};
    for (size_t i = 0; i < sizeof modes / sizeof modes[0]; ++i) {
        scalar(modes[i]);
        scans(modes[i], 0, &groups, &schema);
        if (modes[i] != FE_TONEAREST)
            scans(modes[i], 1, &groups, &schema);
    }
    bx_groups_free(&groups);
    bx_schema_free(&schema);
    assert(fesetenv(&original) == 0);
    return 0;
}

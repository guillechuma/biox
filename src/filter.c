#include "decimal.h"

#include <errno.h>
#include <string.h>

static bx_slice trim(bx_slice s)
{
    while (s.len && (s.data[0] == ' ' || s.data[0] == '\t')) {
        ++s.data;
        --s.len;
    }
    while (s.len && (s.data[s.len - 1] == ' ' || s.data[s.len - 1] == '\t'))
        --s.len;
    return s;
}

/* A numeric predicate allows any numeric field. Integer tokens stay exact,
   including when the other operand is a decimal. Reuse one locale per scan. */
static bx_status number(bx_slice field, locale_t *locale, bx_value *out)
{
    if (!field.len)
        return BX_INVALID;
    bx_status status = bx_value_parse(field, BX_TYPE_I64, out);
    if (status == BX_OK)
        return status;
    if (!memchr(field.data, '.', field.len) && !memchr(field.data, 'e', field.len) &&
        !memchr(field.data, 'E', field.len)) {
        if (status != BX_OVERFLOW || field.data[0] == '-')
            return status;
        if (field.data[0] == '+') {
            ++field.data;
            --field.len;
        }
        return bx_value_parse(field, BX_TYPE_U64, out);
    }
    if (!*locale) {
        *locale = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0);
        if (!*locale)
            return BX_NOMEM;
    }
    double value;
    status = bx_decimal_parse(field, *locale, &value);
    if (status == BX_OK)
        *out = (bx_value){.type = BX_TYPE_F64, .as.f64 = value};
    return status;
}

static bx_status literal(bx_slice token, bx_value *out)
{
    if (!token.len)
        return BX_INVALID;
    uint8_t first = token.data[0];
    if (first == '"' || first == '\'') {
        if (token.len < 2 || token.data[token.len - 1] != first ||
            memchr(token.data + 1, first, token.len - 2))
            return BX_INVALID;
        bx_slice text = {token.data + 1, token.len - 2};
        return bx_value_parse(text, BX_TYPE_TEXT, out);
    }
    if (token.len == 4 && !memcmp(token.data, "null", 4)) {
        *out = (bx_value){0};
        return BX_OK;
    }
    if (bx_value_parse(token, BX_TYPE_BOOL, out) == BX_OK)
        return BX_OK;
    locale_t locale = (locale_t)0;
    bx_status status = number(token, &locale, out);
    if (locale)
        freelocale(locale);
    return status;
}

bx_status bx_predicate_parse(bx_slice expression, bx_predicate *out)
{
    if (!expression.data || !expression.len)
        return BX_INVALID;
    size_t i = 0;
    while (i < expression.len && !memchr("=!<>", expression.data[i], 4))
        ++i;
    if (i == expression.len)
        return BX_INVALID;
    bx_slice column = trim((bx_slice){expression.data, i});
    if (!column.len || column.data[0] == '-')
        return BX_INVALID;
    bx_predicate p = {0};
    uint64_t position;
    bx_status status = bx_parse_u64(column, &position);
    if (status == BX_INVALID)
        p.name = column;
    else if (status != BX_OK || !position || position > SIZE_MAX)
        return BX_INVALID;
    else
        p.column = (size_t)position - 1;

    uint8_t op = expression.data[i++];
    int equal = i < expression.len && expression.data[i] == '=';
    if (equal)
        ++i;
    if (op == '<') p.op = equal ? BX_LE : BX_LT;
    else if (op == '>') p.op = equal ? BX_GE : BX_GT;
    else if (!equal) return BX_INVALID;
    else p.op = op == '=' ? BX_EQ : BX_NE;

    bx_slice token = trim((bx_slice){expression.data + i, expression.len - i});
    status = literal(token, &p.rhs);
    if (status != BX_OK)
        return status;
    if (p.rhs.type == BX_TYPE_UNKNOWN && p.op != BX_EQ && p.op != BX_NE)
        return BX_INVALID;
    *out = p;
    return BX_OK;
}

bx_status bx_predicate_test(const bx_predicate *predicate, bx_value value, int *matches)
{
    if ((unsigned)predicate->op > BX_GE)
        return BX_INVALID;
    if (predicate->rhs.type == BX_TYPE_UNKNOWN) {
        if (predicate->op != BX_EQ && predicate->op != BX_NE)
            return BX_INVALID;
        *matches = (value.type == BX_TYPE_UNKNOWN) == (predicate->op == BX_EQ);
        return BX_OK;
    }
    if (value.type == BX_TYPE_UNKNOWN) {
        *matches = 0;
        return BX_OK;
    }
    int cmp;
    bx_status status = bx_compare(value, predicate->rhs, &cmp);
    if (status != BX_OK)
        return status;
    switch (predicate->op) {
    case BX_EQ: *matches = cmp == 0; break;
    case BX_NE: *matches = cmp != 0; break;
    case BX_LT: *matches = cmp < 0; break;
    case BX_LE: *matches = cmp <= 0; break;
    case BX_GT: *matches = cmp > 0; break;
    case BX_GE: *matches = cmp >= 0; break;
    default: return BX_INVALID;
    }
    return BX_OK;
}

bx_status bx_filter(bx_table *table, const bx_predicate *predicate,
                    bx_slice missing_token, FILE *out)
{
    if (!out || table->line || table->status != BX_OK ||
        (missing_token.len && !missing_token.data))
        return BX_INVALID;
    /* Reject invalid manually constructed predicates before emitting a header. */
    int check;
    if ((!predicate->name.len && predicate->column == SIZE_MAX) ||
        (predicate->name.len && !predicate->name.data) ||
        bx_predicate_test(predicate, predicate->rhs, &check) != BX_OK)
        return BX_INVALID;
    if (predicate->name.len && !table->header)
        return BX_NO_HEADER;
    size_t index = predicate->column;
    locale_t locale = (locale_t)0;
    bx_status status;
    while ((status = bx_table_next(table)) == BX_OK) {
        if (table->line == 1) {
            bx_column_ref ref = {predicate->column, predicate->name};
            status = bx_table_resolve(table, ref, &index);
            if (status != BX_OK)
                break;
            if (table->header) {
                status = bx_write(out, table->raw);
                if (status != BX_OK)
                    break;
                continue;
            }
        }
        bx_slice field = table->row.data[index];
        bx_value value = {0};
        if (field.len && !bx_slice_equal(field, missing_token)) {
            bx_type type = predicate->rhs.type;
            if (type == BX_TYPE_TEXT || type == BX_TYPE_UNKNOWN)
                value = (bx_value){.type = BX_TYPE_TEXT, .as.text = field};
            else if (type == BX_TYPE_BOOL)
                status = bx_value_parse(field, type, &value);
            else
                status = number(field, &locale, &value);
        }
        int matches;
        if (status == BX_OK)
            status = bx_predicate_test(predicate, value, &matches);
        if (status != BX_OK) {
            table->error_column = index + 1;
            break;
        }
        if (matches) {
            status = bx_write(out, table->raw);
            if (status != BX_OK)
                break;
        }
    }
    int saved = errno;
    if (locale)
        freelocale(locale);
    errno = saved;
    return status == BX_EOF ? BX_OK : status;
}

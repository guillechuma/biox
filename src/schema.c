#include "decimal.h"

#include <errno.h>
#include <string.h>

const char *bx_type_name(bx_type type)
{
    switch (type) {
    case BX_TYPE_UNKNOWN: return "unknown";
    case BX_TYPE_BOOL: return "bool";
    case BX_TYPE_I64: return "i64";
    case BX_TYPE_U64: return "u64";
    case BX_TYPE_F64: return "f64";
    case BX_TYPE_TEXT: return "text";
    }
    return "invalid";
}

/* Intersect the types that can hold every nonmissing field. ALL is the
   identity (no observations), zero is absorbing (text is the only choice). */
enum { BOOL = 1, I64 = 2, U64 = 4, F64 = 8, ALL = BOOL | I64 | U64 | F64 };

static bx_type preferred(unsigned mask)
{
    if (mask == ALL) return BX_TYPE_UNKNOWN;
    if (mask & BOOL) return BX_TYPE_BOOL;
    if (mask & I64) return BX_TYPE_I64;
    if (mask & U64) return BX_TYPE_U64;
    if (mask & F64) return BX_TYPE_F64;
    return BX_TYPE_TEXT;
}

/* Nonempty field. Allocate a locale only if we actually see decimals. */
static bx_status candidates(bx_slice s, locale_t *locale, unsigned *out)
{
    *out = 0;
    int boolean;
    if (bx_parse_bool(s, &boolean) == BX_OK) {
        *out = BOOL;
        return BX_OK;
    }
    size_t start = (s.data[0] == '+' || s.data[0] == '-') ? 1 : 0;
    size_t pos = start;
    while (pos < s.len && s.data[pos] >= '0' && s.data[pos] <= '9')
        ++pos;
    if (pos == s.len) {
        if (pos == start || (s.len - start > 1 && s.data[start] == '0'))
            return BX_OK; /* preserve padded identifiers */
        uint64_t magnitude;
        bx_slice digits = {s.data + start, s.len - start};
        if (bx_parse_u64(digits, &magnitude) != BX_OK)
            return BX_OK;
        int negative = s.data[0] == '-';
        if (magnitude <= (uint64_t)INT64_MAX + (uint64_t)negative)
            *out |= I64;
        if (!start)
            *out |= U64;
        if (magnitude <= (UINT64_C(1) << 53))
            *out |= F64;
        return BX_OK;
    }
    if (s.data[pos] != '.' && s.data[pos] != 'e' && s.data[pos] != 'E')
        return BX_OK;
    /* Without leading digits only .DIGIT can start a decimal. */
    if (pos == start && (s.data[pos] != '.' || pos + 1 == s.len ||
                         s.data[pos + 1] < '0' || s.data[pos + 1] > '9'))
        return BX_OK;
    double value;
    bx_status status = bx_decimal_field(s, locale, &value);
    if (status == BX_OK)
        *out = F64;
    else if (status != BX_INVALID && status != BX_RANGE)
        return status;
    return BX_OK;
}

bx_status bx_type_infer(bx_slice field, bx_type *out)
{
    if (!field.data && field.len)
        return BX_INVALID;
    unsigned mask = ALL;
    bx_status status = field.len ? candidates(field, NULL, &mask) : BX_OK;
    if (status == BX_OK)
        *out = preferred(mask);
    return status;
}

static bx_status init_columns(bx_schema *schema, const bx_table *table)
{
    if (table->width > SIZE_MAX / sizeof *schema->columns)
        return BX_OVERFLOW;
    schema->width = table->width;
    schema->columns = calloc(schema->width, sizeof *schema->columns);
    if (!schema->columns)
        return BX_NOMEM;
    if (!table->header)
        return BX_OK;
    for (size_t i = 0; i < schema->width; ++i) {
        bx_status status = bx_buf_append(&schema->names, table->row.data[i]);
        if (status != BX_OK)
            return status;
    }
    /* Set views only after the backing buffer has stopped growing. */
    size_t offset = 0;
    for (size_t i = 0; i < schema->width; ++i) {
        size_t len = table->row.data[i].len;
        schema->columns[i].name = (bx_slice){schema->names.data + offset, len};
        offset += len;
    }
    return BX_OK;
}

bx_status bx_schema_read(bx_table *table, bx_slice missing_token, bx_schema *result)
{
    if (table->line || table->status != BX_OK || (!missing_token.data && missing_token.len))
        return BX_INVALID;
    if (fegetround() != FE_TONEAREST)
        return BX_FENV;
    bx_schema schema = {0};
    locale_t locale = (locale_t)0;
    unsigned char *masks = NULL;
    bx_status status;
    while ((status = bx_table_next(table)) == BX_OK) {
        if (table->line == 1) {
            status = init_columns(&schema, table);
            if (status != BX_OK)
                break;
            masks = malloc(schema.width);
            if (!masks) {
                status = BX_NOMEM;
                break;
            }
            memset(masks, ALL, schema.width);
            if (table->header)
                continue;
        }
        ++schema.rows;
        for (size_t i = 0; i < schema.width; ++i) {
            bx_slice field = table->row.data[i];
            if (!field.len || bx_slice_equal(field, missing_token)) {
                ++schema.columns[i].missing;
            } else if (masks[i]) {
                unsigned mask;
                status = candidates(field, &locale, &mask);
                if (status != BX_OK)
                    break;
                masks[i] &= (unsigned char)mask;
            }
        }
        if (status != BX_OK)
            break;
    }
    int saved = errno;
    if (locale)
        freelocale(locale);
    if (status == BX_EOF) {
        for (size_t i = 0; i < schema.width; ++i)
            schema.columns[i].type = preferred(masks[i]);
        bx_schema_free(result);
        *result = schema;
        status = BX_OK;
    } else {
        bx_schema_free(&schema);
    }
    free(masks);
    errno = saved;
    return status;
}

void bx_schema_free(bx_schema *schema)
{
    free(schema->columns);
    bx_buf_free(&schema->names);
    *schema = (bx_schema){0};
}

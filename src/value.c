#include "biox.h"

#include <math.h>
#include <string.h>

bx_status bx_parse_bool(bx_slice field, int *out)
{
    if (!field.data || (field.len != 4 && field.len != 5))
        return BX_INVALID;
    const char *word = field.len == 4 ? "true" : "false";
    for (size_t i = 0; i < field.len; ++i) {
        uint8_t c = field.data[i];
        if (c >= 'A' && c <= 'Z')
            c = (uint8_t)(c + ('a' - 'A'));
        if (c != (uint8_t)word[i])
            return BX_INVALID;
    }
    *out = field.len == 4;
    return BX_OK;
}

bx_status bx_value_parse(bx_slice field, bx_type type, bx_value *out)
{
    if (!field.data && field.len)
        return BX_INVALID;
    bx_value v = {.type = type};
    bx_status status;
    switch (type) {
    case BX_TYPE_BOOL: status = bx_parse_bool(field, &v.as.boolean); break;
    case BX_TYPE_I64: status = bx_parse_i64(field, &v.as.i64); break;
    case BX_TYPE_U64: status = bx_parse_u64(field, &v.as.u64); break;
    case BX_TYPE_F64: status = bx_parse_f64(field, &v.as.f64); break;
    case BX_TYPE_TEXT:
        v.as.text = field;
        status = BX_OK;
        break;
    default: return BX_INVALID;
    }
    if (status == BX_OK)
        *out = v;
    return status;
}

static int compare_u64(uint64_t a, uint64_t b)
{
    return (a > b) - (a < b);
}

/* Compare the integer against the truncated double, not the other way
   around: converting the integer first could round two distinct IDs equal. */
static int integer_vs_double(bx_value x, double y)
{
    if (x.type == BX_TYPE_U64) {
        if (y < 0) return 1;
        if (y >= 0x1p64) return -1;
        int order = compare_u64(x.as.u64, (uint64_t)y);
        if (order) return order;
    } else {
        if (y < -0x1p63) return 1;
        if (y >= 0x1p63) return -1;
        int64_t integer = (int64_t)y;
        if (x.as.i64 != integer)
            return x.as.i64 > integer ? 1 : -1;
    }
    double whole = trunc(y);
    return (whole > y) - (whole < y);
}

static int numeric_order(bx_value a, bx_value b)
{
    if (a.type == BX_TYPE_F64 && b.type == BX_TYPE_F64)
        return (a.as.f64 > b.as.f64) - (a.as.f64 < b.as.f64);
    if (b.type == BX_TYPE_F64)
        return integer_vs_double(a, b.as.f64);
    if (a.type == BX_TYPE_F64)
        return -integer_vs_double(b, a.as.f64);
    if (a.type == BX_TYPE_I64 && b.type == BX_TYPE_I64)
        return (a.as.i64 > b.as.i64) - (a.as.i64 < b.as.i64);
    if (a.type == BX_TYPE_I64 && a.as.i64 < 0) return -1;
    if (b.type == BX_TYPE_I64 && b.as.i64 < 0) return 1;
    return compare_u64(a.type == BX_TYPE_I64 ? (uint64_t)a.as.i64 : a.as.u64,
                       b.type == BX_TYPE_I64 ? (uint64_t)b.as.i64 : b.as.u64);
}

static int numeric(bx_value v)
{
    return v.type == BX_TYPE_I64 || v.type == BX_TYPE_U64 ||
           (v.type == BX_TYPE_F64 && isfinite(v.as.f64));
}

bx_status bx_compare(bx_value left, bx_value right, int *order)
{
    if (numeric(left) && numeric(right)) {
        *order = numeric_order(left, right);
    } else if (left.type == BX_TYPE_TEXT && right.type == BX_TYPE_TEXT) {
        bx_slice a = left.as.text, b = right.as.text;
        if ((!a.data && a.len) || (!b.data && b.len))
            return BX_INVALID;
        size_t n = a.len < b.len ? a.len : b.len;
        int cmp = n ? memcmp(a.data, b.data, n) : 0;
        *order = cmp ? (cmp > 0 ? 1 : -1) : (a.len > b.len) - (a.len < b.len);
    } else if (left.type == BX_TYPE_BOOL && right.type == BX_TYPE_BOOL) {
        *order = !!left.as.boolean - !!right.as.boolean;
    } else {
        return BX_INVALID;
    }
    return BX_OK;
}

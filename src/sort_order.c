#include "sort.h"

#include <string.h>

/* Rounding to nearest never reverses an order. So the nearest double decides
   unless two are equal, and then the integer's distance from it does. */
static sort_value number_value(bx_value number)
{
    double nearest;
    int64_t rest = 0;
    if (number.type == BX_TYPE_F64) {
        nearest = number.as.f64;
    } else if (number.type == BX_TYPE_U64) {
        nearest = (double)number.as.u64;
        /* 2^64 itself does not fit, but the difference wraps to the right one. */
        uint64_t rounded = nearest >= 0x1p64 ? 0 : (uint64_t)nearest;
        rest = (int64_t)(number.as.u64 - rounded);
    } else {
        nearest = (double)number.as.i64;
        uint64_t rounded = nearest < 0 ? (uint64_t)(int64_t)nearest : (uint64_t)nearest;
        rest = (int64_t)((uint64_t)number.as.i64 - rounded);
    }
    if (nearest == 0)
        nearest = 0; /* -0 equals 0 */
    uint64_t bits;
    _Static_assert(sizeof bits == sizeof nearest, "binary64 is required");
    memcpy(&bits, &nearest, sizeof bits);
    bits = bits >> 63 ? ~bits : bits | UINT64_C(1) << 63;
    /* Doubles below 2^64 are at most 2048 apart, so rest is within 1024. */
    return (sort_value){bits, (uint64_t)(rest + 1024)};
}

bx_status bx_sort_value(const sort_order *order, size_t key, uint8_t *text,
                        size_t offset, size_t len, sort_value *out)
{
    bx_slice field = {text + offset, len};
    if (!len || bx_slice_equal(field, order->missing_token)) {
        *out = (sort_value){0, SORT_MISSING};
        return BX_OK;
    }
    if (!order->keys[key].numeric) {
        *out = (sort_value){offset, len};
        return BX_OK;
    }
    locale_t locale = order->locale;
    bx_value number;
    bx_status status = bx_number_field(field, text + offset + len, &locale, &number);
    if (status == BX_OK)
        *out = number_value(number);
    return status;
}

bx_status bx_sort_values(const sort_order *order, uint8_t *text, size_t len, sort_value *out)
{
    bx_slice content = bx_line_content((bx_slice){text, len});
    size_t column = 0, offset = 0;
    for (size_t i = 0; i < order->count; ++i) {
        /* Go on from the previous key's field unless this one is before it. */
        if (order->columns[i] < column)
            column = offset = 0;
        bx_slice field;
        bx_status status = bx_field((bx_slice){text + offset, content.len - offset},
                                    order->delimiter, order->columns[i] - column, &field);
        if (status != BX_OK)
            return status;
        column = order->columns[i];
        offset = (size_t)(field.data - text);
        status = bx_sort_value(order, i, text, offset, field.len, &out[i]);
        if (status != BX_OK)
            return status;
    }
    return BX_OK;
}

uint64_t bx_sort_prefix(const sort_order *order, const sort_value *values, const uint8_t *text)
{
    sort_value first = values[0];
    if (first.low == SORT_MISSING)
        return UINT64_MAX; /* last; a present value can only equal it */
    uint64_t prefix = 0;
    if (order->keys[0].numeric) {
        prefix = first.high;
    } else {
        for (size_t i = 0; i < 8; ++i)
            prefix = prefix << 8 | (i < first.low ? text[first.high + i] : 0);
    }
    return order->keys[0].descending ? ~prefix : prefix;
}

static int compare_u64(uint64_t a, uint64_t b)
{
    return (a > b) - (a < b);
}

int bx_sort_compare(const sort_order *order, const sort_value *a, const uint8_t *a_text,
                    const sort_value *b, const uint8_t *b_text)
{
    for (size_t i = 0; i < order->count; ++i) {
        int a_missing = a[i].low == SORT_MISSING, b_missing = b[i].low == SORT_MISSING;
        if (a_missing != b_missing)
            return a_missing - b_missing; /* last in both directions */
        if (a_missing)
            continue;
        int cmp;
        if (order->keys[i].numeric) {
            cmp = compare_u64(a[i].high, b[i].high);
        } else {
            size_t shared = (size_t)(a[i].low < b[i].low ? a[i].low : b[i].low);
            cmp = memcmp(a_text + a[i].high, b_text + b[i].high, shared);
        }
        if (!cmp)
            cmp = compare_u64(a[i].low, b[i].low);
        if (cmp)
            return order->keys[i].descending ? (cmp < 0) - (cmp > 0) : (cmp > 0) - (cmp < 0);
    }
    return 0;
}

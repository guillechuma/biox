#include "biox.h"

#include <string.h>

int bx_slice_equal(bx_slice a, bx_slice b)
{
    return a.len == b.len && (!a.len || !memcmp(a.data, b.data, a.len));
}

size_t bx_slice_find(bx_slice s, uint8_t byte)
{
    if (!s.len)
        return 0;
    const uint8_t *p = memchr(s.data, byte, s.len);
    return p ? (size_t)(p - s.data) : s.len;
}

bx_status bx_field(bx_slice input, uint8_t delimiter, size_t index, bx_slice *out)
{
    if (!input.data && input.len)
        return BX_INVALID;
    for (;;) {
        size_t n = bx_slice_find(input, delimiter);
        if (!index) {
            *out = (bx_slice){input.data, n};
            return BX_OK;
        }
        if (n == input.len)
            return BX_NOT_FOUND;
        input.data += n + 1;
        input.len -= n + 1;
        --index;
    }
}

bx_status bx_split(bx_slice input, uint8_t delimiter, size_t max_fields, bx_slices *out)
{
    bx_slices_clear(out);
    if (!input.data && input.len)
        return BX_INVALID;

    while (out->len < max_fields) {
        size_t n = bx_slice_find(input, delimiter);
        bx_status status = bx_slices_push(out, (bx_slice){input.data, n});
        if (status != BX_OK) {
            bx_slices_clear(out);
            return status;
        }
        if (n == input.len)
            return BX_OK;
        input.data += n + 1;
        input.len -= n + 1;
    }
    bx_slices_clear(out);
    return BX_LIMIT;
}

bx_status bx_parse_u64(bx_slice s, uint64_t *result)
{
    if (!s.len || !s.data)
        return BX_INVALID;
    uint64_t value = 0;
    for (size_t i = 0; i < s.len; ++i) {
        uint8_t c = s.data[i];
        if (c < '0' || c > '9')
            return BX_INVALID;
        uint64_t digit = (uint64_t)(c - '0');
        if (value > (UINT64_MAX - digit) / 10)
            return BX_OVERFLOW;
        value = value * 10 + digit;
    }
    *result = value;
    return BX_OK;
}

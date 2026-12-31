#include "decimal.h"
#include "selection.h"

#include <errno.h>
#include <math.h>
#include <string.h>

bx_status bx_parse_i64(bx_slice s, int64_t *result)
{
    if (!s.data || !s.len)
        return BX_INVALID;
    int negative = s.data[0] == '-';
    if (negative || s.data[0] == '+') {
        ++s.data;
        --s.len;
    }
    uint64_t magnitude;
    bx_status status = bx_parse_u64(s, &magnitude);
    if (status != BX_OK)
        return status;
    if (magnitude > (uint64_t)INT64_MAX + (uint64_t)negative)
        return BX_OVERFLOW;
    if (magnitude > INT64_MAX)
        *result = INT64_MIN;
    else
        *result = negative ? -(int64_t)magnitude : (int64_t)magnitude;
    return BX_OK;
}

/* Use libc's decimal rounding without changing the caller's locale. Restrict
   the alphabet first: strtod alone also accepts whitespace, hex, NaN and Inf.
   strtod needs a final NUL. If after is set it points past s and gets that NUL
   until the call returns; otherwise s is copied. */
static bx_status decimal_parse(bx_slice s, uint8_t *after, locale_t locale, double *result)
{
    if (!s.data || !s.len)
        return BX_INVALID;
    if (s.len == SIZE_MAX)
        return BX_OVERFLOW;
    int exponent = 0, nonzero = 0;
    for (size_t i = 0; i < s.len; ++i) {
        uint8_t c = s.data[i];
        if (c >= '0' && c <= '9') {
            if (!exponent && c != '0')
                nonzero = 1;
        } else if (c == 'e' || c == 'E') {
            exponent = 1;
        } else if (c != '.' && c != '+' && c != '-') {
            return BX_INVALID;
        }
    }
    char local[128];
    char *text = after ? (char *)after - s.len : s.len < sizeof local ? local : malloc(s.len + 1);
    if (!text)
        return BX_NOMEM;
    char replaced = after ? text[s.len] : '\0';
    if (!after)
        memcpy(text, s.data, s.len);
    text[s.len] = '\0';
    char *end;
    double value = strtod_l(text, &end, locale);
    int complete = end == text + s.len;
    if (after)
        text[s.len] = replaced;
    else if (text != local)
        free(text);
    if (!complete)
        return BX_INVALID;
    if (!isfinite(value) || (value == 0 && nonzero))
        return BX_RANGE;
    *result = value;
    return BX_OK;
}

bx_status bx_parse_f64(bx_slice s, double *result)
{
    if (fegetround() != FE_TONEAREST)
        return BX_FENV;
    locale_t locale = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0);
    if (!locale)
        return BX_NOMEM;
    bx_status status = decimal_parse(s, NULL, locale, result);
    freelocale(locale);
    return status;
}

static bx_status decimal_field(bx_slice s, uint8_t *after, locale_t *locale, double *result)
{
    if (!locale)
        return bx_parse_f64(s, result);
    if (!*locale) {
        *locale = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0);
        if (!*locale)
            return BX_NOMEM;
    }
    return decimal_parse(s, after, *locale, result);
}

bx_status bx_decimal_field(bx_slice s, locale_t *locale, double *result)
{
    return decimal_field(s, NULL, locale, result);
}

bx_status bx_number_field(bx_slice field, uint8_t *after, locale_t *locale, bx_value *out)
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
    double value;
    status = decimal_field(field, after, locale, &value);
    if (status == BX_OK)
        *out = (bx_value){.type = BX_TYPE_F64, .as.f64 = value};
    return status;
}

bx_status bx_add_numeric_field(bx_moments *acc, bx_slice field, bx_slice missing_token,
                               locale_t locale)
{
    if (!field.len || bx_slice_equal(field, missing_token)) {
        if (acc->missing == UINT64_MAX - acc->count)
            return BX_OVERFLOW;
        ++acc->missing;
        return BX_OK;
    }
    double value;
    bx_status status = decimal_parse(field, NULL, locale, &value);
    return status == BX_OK ? bx_add_finite(acc, value) : status;
}

bx_status bx_numeric_read(bx_lines *lines, bx_selection selection, bx_slice missing_token,
                          bx_moments *result, uint64_t *error_line)
{
    *error_line = 0;
    if (!missing_token.data && missing_token.len)
        return BX_INVALID;
    if (fegetround() != FE_TONEAREST)
        return BX_FENV;
    locale_t locale = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0);
    if (!locale)
        return BX_NOMEM;
    bx_moments acc = {0};
    uint64_t number = 0;
    bx_slice field;
    bx_status status;
    while ((status = bx_selected_next(lines, selection, &number, &field)) == BX_OK) {
        status = bx_add_numeric_field(&acc, field, missing_token, locale);
        if (status != BX_OK)
            break;
    }
    int saved = errno;
    freelocale(locale);
    if (status != BX_EOF) {
        *error_line = bx_selected_error_line(lines, status, number);
        errno = saved;
        return status;
    }
    *result = acc;
    return BX_OK;
}

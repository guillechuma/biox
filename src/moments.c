#include "decimal.h"

#include <math.h>

/* Neumaier summation keeps low bits even when the new term is larger. */
static void accumulate(bx_moments *a, double x)
{
    double sum = a->sum + x;
    if (fabs(a->sum) >= fabs(x))
        a->correction += (a->sum - sum) + x;
    else
        a->correction += (x - sum) + a->sum;
    a->sum = sum;
}

/* Represent M2 as scale^2 * squares, but never form scale^2. The sum of
   squared deviations can exceed DBL_MAX while its average still fits. */
static void add_squares(bx_moments *a, double scale, double squares)
{
    if (scale == 0)
        return;
    if (scale > a->scale) {
        double ratio = a->scale / scale;
        a->squares = squares + a->squares * ratio * ratio;
        a->scale = scale;
    } else {
        double ratio = scale / a->scale;
        a->squares += squares * ratio * ratio;
    }
}

static bx_status merge(bx_moments *acc, const bx_moments *other)
{
    if (other->count > UINT64_MAX - acc->count ||
        other->missing > UINT64_MAX - acc->missing)
        return BX_OVERFLOW;
    uint64_t count = acc->count + other->count;
    uint64_t missing = acc->missing + other->missing;
    if (missing > UINT64_MAX - count)
        return BX_OVERFLOW;

    bx_moments merged = acc->count ? *acc : *other;
    if (acc->count && other->count) {
        accumulate(&merged, other->sum);
        accumulate(&merged, other->correction);
        if (!isfinite(merged.sum + merged.correction))
            return BX_OVERFLOW;

        /* Chan's parallel variance formula. Keep the mean relative to the
           first observation so small changes survive a large common offset. */
        double delta = (other->origin - acc->origin) + (other->offset - acc->offset);
        if (!isfinite(delta))
            return BX_OVERFLOW;
        double fraction = (double)other->count / (double)count;
        merged.offset += delta * fraction;
        add_squares(&merged, other->scale, other->squares);
        add_squares(&merged, fabs(delta), (double)acc->count * fraction);
        if (other->min < merged.min)
            merged.min = other->min;
        if (other->max > merged.max)
            merged.max = other->max;
    }
    merged.count = count;
    merged.missing = missing;
    *acc = merged;
    return BX_OK;
}

bx_status bx_add_finite(bx_moments *acc, double value)
{
    bx_moments one = {.count = 1, .sum = value, .min = value, .max = value, .origin = value};
    return merge(acc, &one);
}

bx_status bx_moments_merge(bx_moments *acc, const bx_moments *other)
{
    if (fegetround() != FE_TONEAREST)
        return BX_FENV;
    return merge(acc, other);
}

bx_status bx_moments_add(bx_moments *acc, double value)
{
    if (!isfinite(value))
        return BX_INVALID;
    if (fegetround() != FE_TONEAREST)
        return BX_FENV;
    return bx_add_finite(acc, value);
}

bx_status bx_moments_summary(const bx_moments *acc, int sample, bx_summary *out)
{
    if (fegetround() != FE_TONEAREST)
        return BX_FENV;
    bx_summary s = {.count = acc->count, .missing = acc->missing};
    if (s.count) {
        s.min = acc->min;
        s.max = acc->max;
        s.sum = acc->sum + acc->correction;
        s.mean = s.sum / (double)s.count;
    }
    uint64_t adjustment = sample ? 1 : 0;
    if (s.count > adjustment && acc->scale != 0) {
        double factor = acc->squares / (double)(s.count - adjustment);
        s.variance = (acc->scale * factor) * acc->scale;
        if (!isfinite(s.variance) || s.variance == 0)
            return BX_RANGE;
        s.stddev = acc->scale * sqrt(factor);
    }
    *out = s;
    return BX_OK;
}

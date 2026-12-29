#include <assert.h>
#include <stdio.h>

#include "biox.h"

/* Read binary64 values from stdin. For every two-way split, including empty
   sides, add each side in order, merge right into left and print the split,
   count, min, max, sum and mean. Hex floats keep every bit in both
   directions. accuracy.py owns the fixtures and the exact references. */
int main(void)
{
    static double values[4096];
    size_t n = 0;
    double x;
    while (scanf("%la", &x) == 1) {
        assert(n < sizeof values / sizeof values[0]);
        values[n++] = x;
    }
    assert(feof(stdin) && !ferror(stdin));
    for (size_t split = 0; split <= n; ++split) {
        bx_moments left = {0}, right = {0};
        bx_summary s;
        for (size_t i = 0; i < n; ++i)
            assert(bx_moments_add(i < split ? &left : &right, values[i]) == BX_OK);
        assert(bx_moments_merge(&left, &right) == BX_OK);
        assert(bx_moments_summary(&left, 0, &s) == BX_OK);
        printf("%zu %llu %a %a %a %a\n", split, (unsigned long long)s.count,
               s.min, s.max, s.sum, s.mean);
    }
    return fflush(stdout) != 0;
}

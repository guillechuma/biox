# H02a — When to check floating-point rounding

At clean revision `1b08c19`, [audit F02](../audit/001-foundation.md)
identified an embedding risk. Can a different rounding mode silently
change results, and can we detect it outside the row loop? P01, P02, P09;
G02, G05, G07, G09. This study predates the fix.

## Correctness

Built the unmodified archive with `make build/libbiox.a` (C17, `-O2 -g`).
Linked standalone probes with `cc -std=c17 -O2 -Iinclude consumer.c
build/libbiox.a -lm -o consumer`. On Apple M1, macOS 27.0.1, Apple Clang 21
and Linux ARM64, Debian GCC 12.2, glibc 2.36 (local Bookworm container),
set each of the four standard modes with `fesetround`, check it after calls
and restore the saved environment. A minimal probe body, with biox.h,
fenv.h, assert.h and stdio.h:

```c
fenv_t saved;
assert(fegetenv(&saved) == 0);
assert(fesetround(FE_DOWNWARD) == 0);
double x = 42;
bx_slice token = {(const uint8_t *)"1e400", 5};
bx_status rc = bx_parse_f64(token, &x);
assert(fegetround() == FE_DOWNWARD);
assert(fesetenv(&saved) == 0);
printf("%s %a\n", bx_status_string(rc), x);
```

- Nearest rejected ±1e400 and ±1e-400. It correctly accepted 5e-324 as
  the least positive subnormal despite libc setting `ERANGE`.
- Downward and toward zero accepted 1e400 as DBL_MAX in scalar and both
  scan paths. Adding or merging two positive DBL_MAX observations then
  succeeded with a mean of DBL_MAX/2 instead of reporting overflow. Negative
  overflow saturated under upward and toward zero.
- For 1e400, schema inference changed from text to f64 under downward.
  Filtering the row `1.0000000000000001` with `1 == 1` retained it under
  nearest but dropped it under upward. Range checks alone cannot fix this.
- Both platforms agreed on those outcomes, also in a focused replay with
  `-frounding-math`. Actual failures preserved seeded results. Rounding
  was unchanged; accumulated exception flags were not identical across builds.

## Cost experiment (macOS only)

Disposable probes compared the baseline to (a) a read-only `fegetround()`
test per decimal conversion and merge, and (b) one test just before the scan
call. These were cost proxies, not the finished implementation. Warm regular
files, 65,536-byte reader scratch, no header, key in column 1, value in 2.
Generate 262,144 rows with Python `f"{(i//2)%64:08d}\t{1+2*(i%2)}.25\n"`
for zero-based i. For 131,072 unique rows use i as the key. Verify keys,
counts and summary digests against baseline and balanced pairs (mean 2.25,
population variance 1) or singleton results before timing.

Time only the scan with CLOCK_MONOTONIC_RAW. Three initial baselines then
12 alternating AB/BA pairs per comparison. Defer effects within the full
baseline time range. Median paired deltas in ns/row (range of deltas):

| Scan | Inside loop | Once per scan |
| --- | ---: | ---: |
| Ungrouped | +7.82 [7.33, 8.41] | −0.17 [−0.74, 0.40] |
| 64 groups | +3.52 [0.35, 4.83] | −0.26 [−1.24, 1.25] |
| Unique keys | +4.19 [0.94, 6.05] | +0.05 [−4.37, 8.29] |

Only the ungrouped inner-loop penalty cleared the noise rule (+14.3%,
244.8 to 214.1 MiB/s). All boundary deltas were within noise, not proof
of zero cost. Maximum process peak RSS was ≤1.66 MiB except unique keys
(32.11 MiB both variants); excludes parent and fixture generation. Code
layout can affect these timings. No Linux cost or x86-64 results.

**Recommendation:** reject unsupported rounding at public boundaries
([ADR 012](../decisions/012-floating-point-environment.md)). Recheck actual
implementation costs and exercise both libc families with regression tests.

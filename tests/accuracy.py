"""Compare merged sums and means with exact rational arithmetic (H02b, F05).

References are exact for the binary64 inputs, not for decimal source text.
Checks raise explicitly so that python -O cannot disable them.
"""
import subprocess
import sys
from fractions import Fraction

if not __debug__:
    sys.exit("accuracy.py: assertions are disabled; unset PYTHONOPTIMIZE and run without -O")


def check(condition, message):
    if not condition:
        raise SystemExit(f"accuracy: {message}")


def measure(name, values):
    """Return (split, sum, mean, sum error, mean error) for every split."""
    p = subprocess.run([sys.argv[1]], input="\n".join(x.hex() for x in values),
                       capture_output=True, text=True, timeout=60)
    check(p.returncode == 0 and not p.stderr, f"{name}: probe failed: {p}")
    exact = sum(map(Fraction, values))
    mean = exact / len(values)
    condition = sum(abs(Fraction(x)) for x in values) / abs(exact)
    print(f"{name}: n={len(values)} exact sum={exact} mean={mean} "
          f"condition sum(|x|)/|sum(x)|={float(condition):.3g}")

    rows = []
    for line in p.stdout.splitlines():
        split, count, *rest = line.split()
        low, high, got_sum, got_mean = map(float.fromhex, rest)
        check(int(count) == len(values) and low == min(values) and high == max(values),
              f"{name}: split {split}: wrong count or extrema: {line}")
        rows.append((int(split), got_sum, got_mean,
                     abs(Fraction(got_sum) - exact), abs(Fraction(got_mean) - mean)))
    check([row[0] for row in rows] == list(range(len(values) + 1)), f"{name}: missing splits")
    # An empty side adds no rounding: both ends are the same one-pass scan.
    check(rows[0][1:] == rows[-1][1:], f"{name}: merging an empty side changed the result")
    return exact, rows


# Audit F05. Opposite pairs cancel exactly, leaving 1. The condition number is
# far beyond what one compensation term can recover, so there is no accuracy
# promise to assert. Report errors instead of pinning today's results; a more
# accurate algorithm must be able to pass unchanged.
exact, rows = measure("ill-conditioned", [1e100, 1e50, 1.0, -1e50, -1e100])
check(exact == 1, "ill-conditioned: reference is not 1")
for split, got_sum, got_mean, sum_error, mean_error in rows:
    print(f"  split {split}: sum={got_sum!r} absolute error={float(sum_error):.3g}; "
          f"mean={got_mean!r} absolute error={float(mean_error):.3g}")

# A larger term arrives while the running sum holds a needed unit, so this
# depends on compensating the smaller operand. Again the large pair cancels
# exactly. One compensation term suffices here at every split, and 2 and 1/2
# are representable, so require the exact results despite the conditioning.
exact, rows = measure("larger term", [1.0, 1e100, 1.0, -1e100])
check(exact == 2, "larger term: reference is not 2")
for split, got_sum, got_mean, sum_error, mean_error in rows:
    check(sum_error == 0 and mean_error == 0,
          f"larger term: split {split}: sum={got_sum!r} mean={got_mean!r}")
print(f"  {len(rows)} splits, all exact")

# Same-sign control from the audit's variance probe, so the condition is 1.
# These bounds belong to this fixture only. Doubles near its sum of 1e18 are
# 128 apart. Rounding the result costs up to 64, and the compensation's own
# rounding is far below 1 here, so allow one spacing. Dividing by n and
# rounding a mean near 1e15 (spacing 0.125) then stays within 0.25.
SUM_BOUND, MEAN_BOUND = 128, Fraction(1, 4)
exact, rows = measure("well-conditioned", [1e15 + (i % 31) / 8 for i in range(1003)])
check(2**59 < exact < 2**60, "well-conditioned: bound does not match the sum's binade")
for split, got_sum, got_mean, sum_error, mean_error in rows:
    check(sum_error <= SUM_BOUND and mean_error <= MEAN_BOUND,
          f"well-conditioned: split {split}: sum={got_sum!r} error={float(sum_error)} "
          f"mean={got_mean!r} error={float(mean_error)}")
print(f"  {len(rows)} splits, {len({row[1] for row in rows})} distinct sums; "
      f"max absolute error sum={float(max(row[3] for row in rows)):.3g} "
      f"mean={float(max(row[4] for row in rows)):.3g}")
print("accuracy tests passed")

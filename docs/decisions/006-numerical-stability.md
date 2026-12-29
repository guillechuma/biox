# ADR 006 — Use stable, mergeable numerical summaries

**Status:** Accepted

**Decision.** Use finite binary64 observations, checked counters, compensated
summation and scaled pairwise variance updates. Keep sample versus population
normalization separate from accumulation. Merge disjoint accumulators.

**Why.** Naive addition can lose small terms to cancellation. Subtracting
the squared mean from the mean square loses precision when variance is tiny
relative to the data's offset. A two-pass approach requires retaining input
or reading it twice. Arbitrary precision has different performance and
dependency costs.

**Consequences.** The current implementation uses Neumaier summation and
Chan's variance combination with relative means. Scaling avoids some
intermediate overflow, not every range failure. Decimal observations are
rounded; integer comparisons must not first round integers to doubles.
Merge order can change low bits. Avoid fast-math and use a fixed merge
order for reproducibility. Distinguish missing observations, undefined
statistics, malformed input and arithmetic failure.

**Accuracy note (H02b).** "Low bits" above describes well-conditioned sums,
where the sum of magnitudes is comparable to the magnitude of the sum.
Under severe cancellation, merge order can change the entire result and a
single pass can be just as wrong ([audit F05](../audit/001-foundation.md)).
A fixed merge order gives repeatability, not accuracy. The decision is
unchanged; `tests/accuracy.py` records errors against exact references.

**Revisit when** reference comparisons reveal unacceptable error, exact
arithmetic is required, or parallel execution changes reproducibility
requirements. Test cancellation, large offsets, extreme magnitudes, missing
values and multiple partition boundaries against independent references.

# ADR 010 — Optimize serial execution before opt-in parallelism

**Status:** Accepted default. No parallel implementation or thread flag
is implied.

**Decision.** A normal invocation or library call uses a single-threaded
baseline. Do not create worker pools automatically based on host CPU count.
If measurements justify parallelism, make it an explicit caller choice with
a documented resource limit. Keep the serial path available as a reference.

**Why.** A workflow scheduler can run many processes concurrently. Automatic
workers multiply CPU demand and per-worker memory, potentially slowing the
whole workflow even when one job finishes faster. A serial baseline also
makes profiling and correctness comparisons simpler.

**Evidence required before adoption:**

- Profile a real bottleneck and compare against an optimized serial version.
  Include small and large files, pipes, CPU time, latency and peak RSS under
  both isolated and concurrent jobs. Include scheduling and merge overhead.
- Compare counts, errors, ordering and numerical results. Use disjoint
  partitions, a defined merge order and repeatability tests. Do not assume
  bitwise equality across merge trees or silently weaken numerical criteria.
- For grouped workloads, account for duplicated keys and worker-local state;
  preserve first-seen group order. Verify resource limits and cleanup on
  cancellation or failure. A faster kernel alone is insufficient.

**Revisit when** G09 shows sustained gains beyond noise for a defined
workload, G05 and G06 still hold and the memory cost is acceptable. Any
change to the default requires a separate compatibility decision. See
[ADR 006](006-numerical-stability.md) and [ADR 009](009-performance-priorities.md).

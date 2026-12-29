# ADR 009 — Prioritize predictable memory and sustained throughput

**Status:** Accepted priority order and operation classes. Budgets are not
yet calibrated.

**Decision.** Resolve performance trade-offs in this order:

1. Correctness and numerical integrity.
2. Predictable memory consumption.
3. Sustained throughput.
4. Efficient single-core execution.
5. Startup and first-result latency.
6. Multicore scalability.
7. Binary size.

This is not a weighted score. Correctness is a veto. Predictability is not
minimum allocation at all costs: a small fixed buffer may justify a measured
throughput gain. Retaining an entire stream to save marginal CPU time is a
different decision. State the cost, affected consumer and alternatives.

| Class | Examples | What to optimize and check |
| --- | --- | --- |
| A: streaming transformations | `head`, `select`, `filter` | First-result latency, byte fidelity and few copies. Bound state by buffers, maximum row, field descriptors, header and selection, not total rows. Test live pipes separately. |
| B: streaming reductions | `inspect`, ungrouped `stats` | Single-core throughput and stable results. Fixed aggregation state; allow reader and parser storage for the input being processed. |
| C: cardinality-dependent operations | `freq`, grouped `stats` | Throughput, bytes per distinct key and growth behavior. Account for all distinct key bytes, per-key state, row storage and any ranking workspace. |
| D: global operations | Future sort and joins needing materialization | Define memory and temporary storage budgets, spill behavior, failure handling and cleanup before implementation. |

Classify the algorithm rather than the command name. For example, adding
grouping to stats changes the memory model. Validation and inference scans
also retain width-dependent state; do not describe them as constant-space.

**Why.** Peak throughput alone rewards work that can exhaust memory or make
pipelines less responsive. Optimizing only for memory can also penalize
ordinary users. Compare equivalent work and report both costs.

**Revisit when** the [performance scorecard](../goals.md#performance-scorecard)
has repeatable workloads and measurements, or evidence changes the primary
use case. Calibrate thresholds separately from this decision.

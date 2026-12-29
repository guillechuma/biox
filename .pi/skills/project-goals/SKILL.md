---
name: project-goals
description: Define, review or measure biox success criteria for a subsystem or project. Use for targets, baselines, release gates, regressions and prioritizing trade-offs, not general feature planning.
---

# Make success observable

Read [goals](../../../docs/goals.md), then the relevant
[principles](../../../docs/principles.md) and existing test or benchmark.
The [roadmap](../../../docs/roadmap.md) lists work, not proof of success.

1. Identify the user outcome and subsystem. If unspecified, pick one open
   decision from the goals and ask which workload or consumer matters most.
2. Map it to an existing G ID or propose a new one. State the behavior,
   measurement and units, representative fixture, reference or baseline,
   command, pass/fail criterion and when to rerun. Include a countermetric
   that would catch gaming the goal (for example memory versus throughput).
3. Separate a required invariant from a proposed target and an observed
   result. Inspect the check: does it really test the claim? Never mark an
   entire goal met from a proxy, one machine or a stale run. If not measured,
   say so and give the smallest reproducible next step.
4. For performance, specify workload sizes and distributions, environment,
   repetitions and a noise rule. Without a baseline, request calibration;
   do not invent an acceptable budget or turn a requested speedup into a
   promise. Ask the maintainer to decide any material trade-off.
5. If asked to update goals, preserve IDs and mark unapproved targets as
   proposals. Keep run-specific data in research notes, not in this skill.
   Changing an existing gate or waiving a failure needs explicit approval.

Return a compact scorecard: goal, check, acceptance, evidence/gap, decision
needed. For a measurement request, run feasible authorized checks and state
what was skipped. Do not implement the feature being evaluated.

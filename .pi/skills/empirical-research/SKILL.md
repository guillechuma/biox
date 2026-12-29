---
name: empirical-research
description: Investigate a biox proposal or disputed claim with a falsifiable experiment. Use for performance, correctness, dependencies or design alternatives when measurements could change the decision.
---

# Test a decision

Read the relevant [principles](../../../docs/principles.md),
[goals](../../../docs/goals.md) and [research protocol](../../../docs/research/README.md).
Keep the investigation separate from adoption. Do not change tracked code,
install tools, spend on remote runs or use private data without authorization.

1. Before measuring, state the decision, competing explanations, current
   baseline (including doing nothing), affected P/G IDs and what evidence
   would favor each alternative. State the correctness check and stop rule.
2. Inspect real code paths and fixtures. Pick the cheapest discriminating
   experiment. Use a temporary directory, synthetic data and a bounded run.
   Run it when permitted. When restricted to planning or read-only tools,
   specify exact commands and expected observations; label them **not run**.
3. Verify equivalent work and output against an independent reference before
   timing. For speed claims alternate baseline/candidate, check variability
   and peak memory, and distinguish startup, I/O and computation. Test one
   counterexample. Do not infer a win from noise or non-equivalent outputs.
4. Report revision, local changes, environment, commands, observed values
   with units, limitations and what would falsify the interpretation. A
   missing baseline or failed check is a reason to defer, not to guess.
5. Recommend adopt, reject or defer with a next action. Don't implement the
   recommendation. Only save a numbered report when requested; respect
   audit-only and file-scope restrictions. Propose a regression check for
   any durable lesson.

For a short decision brief, use these four lines, even for a plan:

- **Evidence:** P/G IDs and observed facts, or explicitly unmeasured.
- **Experiment:** runnable baseline command, input variations, candidate
  and independent oracle. Match each path to its own command or fixture.
  Name a missing prototype rather than inventing flags.
- **Stop:** correctness veto, countermetric and explicit noise rule. For
  example, defer if the median time saving is within baseline run-to-run spread.
- **Decision:** recommendation and a result that would change it.

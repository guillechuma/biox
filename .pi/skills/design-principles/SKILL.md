---
name: design-principles
description: Weigh a consequential biox design choice, resolve conflicting principles, or refine a durable engineering rule. Use for API, ownership, compatibility and abstraction decisions, not routine edits.
---

# Decide a trade-off

Use [principles](../../../docs/principles.md) for judgment and
[goals](../../../docs/goals.md) for success criteria. Work from the checkout
root. Respect the user's scope; advice does not authorize implementation.

1. State the observable problem, consumer and decision. If no topic was
   given, identify one unresolved tension and ask the maintainer to choose
   the priority. Do not review the whole codebase by default.
2. Check the relevant public contract, caller, test and decision record.
   Distinguish current behavior from intent. Cite specific paths or symbols.
3. Pick the few relevant P/G IDs. Compare the smallest viable change with
   keeping the current behavior. Give the strongest argument against your
   preferred choice. If rules conflict, say which wins here and why.
4. Give a concrete counterexample or check that would reverse the choice.
   If a measurement would decide it, specify that experiment rather than
   guessing. If a preference would decide it, ask one focused question.
5. For a requested policy revision, propose a rule, exception, verification
   and revisit trigger. Prefer a failing test or invariant over another
   instruction. Do not promote a proposal, change a public contract or
   supersede an ADR without explicit approval.

Return a short decision, evidence, trade-off and next check. A recommendation
to keep the current design is valid. Only update the canonical document
when asked; this skill is not another copy of project policy.

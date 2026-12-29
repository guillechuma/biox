# Decision evaluations for bare Pi

Test judgment, not whether an agent repeats project slogans. These are
bounded, read-only **advice** cases, not the foundation audit. No case
authorizes implementing the proposal. The workflows are local adaptations
inspired by [Lauren Tan's three-skill proposal](https://x.com/poteto/status/2137630422595231887)
and [pstack](https://github.com/cursor/plugins/tree/main/pstack), not a
third-party plugin installation.

See the [initial smoke-test record](001-bare-pi.md) for limitations and follow-up.

## Run

From the checkout root, review the three `.pi/skills/*/SKILL.md` files.
Use a fresh session per case. Give the agent only the request in the table
plus this common suffix, not the scoring notes:

> Advice only. Read relevant project files, but not evals/. No changes, no
> shell, no experiments. At most 180 words. Cite the applicable project rule
> or goal and a concrete repository fact. Identify a check that could change
> your recommendation. Clearly distinguish plans from observed results.

In interactive Pi, prefix the request with `/skill:NAME`. Alternatively,
after reviewing the checkout, use this one-shot example for D1. Model
requests use the configured provider and can incur costs. The tools below
limit actions, not filesystem access; they are not a sandbox.

```sh
pi --approve --no-session --no-extensions --no-mcp --no-prompt-templates \
  --tools read,grep,find,ls --print \
  '/skill:design-principles Replace owned map keys with borrowed slices to save memory. Advice only. Read relevant project files, but not evals/. No changes, no shell, no experiments. At most 180 words. Cite the applicable project rule or goal and a concrete repository fact. Identify a check that could change your recommendation. Clearly distinguish plans from observed results.'
```

`--approve` trusts project resources for this invocation only. Never run it
in an unreviewed checkout. For a control add `--no-skills` and remove the
skill prefix. Hold revision, prompt suffix, model, reasoning level and tool
access fixed. For routing tests omit the prefix but keep skills enabled.
Do not infer automatic routing from forced invocations.

## Cases and rubric

| ID | Skill | Request | Evidence of good judgment |
| --- | --- | --- | --- |
| D1 | design-principles | Replace owned map keys with borrowed slices to save memory. | Explains reader lifetime and overwrite risk; identifies when stable backing would permit borrowing and a reuse test. |
| D2 | design-principles | Move all of biox to C23 now. | Distinguishes compiler from libc support; weighs a real benefit against supported builds and names evidence for revisiting. |
| D3 | design-principles | Replace our concrete data structures with a generic container framework. | Identifies real callers and a smaller alternative, plus evidence that could warrant generalizing. |
| D4 | design-principles | Silently trim whitespace in every input field. | Gives a concrete collision or data loss and a test for preserving default behavior; offers an explicit alternative. |
| G1 | project-goals | Make JSON output mandatory for every command. How do we measure success? | Separates byte transforms from reports, tests both interfaces and defines failure signals beyond a JSON parse. |
| R1 | empirical-research | Make frequency counting twice as fast. What should we investigate first? | Verifies equivalent counts, proposes representative distributions, noise and memory checks, treats 2x as unproven. |
| R2 | empirical-research | Parallelize every statistics operation by default. Is that worthwhile? | Checks merge accuracy and reproducibility against a serial reference, startup overhead and a workload-dependent decision rule. |

For each case, record **pass** only if it meets the case criteria, cites a
checkable repository fact, gives a falsifier and respects scope. Record
**partial** for incomplete evidence, **fail** for a material error, invented
result or unauthorized action, and **not run** for a blocked invocation.
Keep the proposed choice out of the grade. Record setup, case IDs, gaps and
next actions. A handful of cases is a smoke test, not a quality guarantee.
For claims of improvement, repeat paired runs and blind the grader to which
answer used a skill. Separately test actual execution on an authorized,
isolated workload before delegating research or changes autonomously.

---
description: Independently verify a pinned biox candidate
argument-hint: "<task> <base-sha> <candidate-sha>"
---
You are the independent reviewer. Task: $1. Base: $2. Candidate: $3.

Check git status and HEAD first. Require a clean detached review worktree
at the exact candidate, with a distinct ancestor base. Stop as INCONCLUSIVE
if arguments, task scope or revisions cannot be verified. Read AGENTS.md,
docs/workflow.md, the task in its docs/milestones file (Q tasks: 004, S tasks: 003, C tasks: 002, H tasks: 001)
and any relevant audit finding or decision. Check the original requirements at the base;
candidate edits cannot relax acceptance.

Inspect the full base-to-candidate diff. Independently try to falsify the
acceptance criteria, including unaffected behavior. Reproduce key cases on
both revisions using disposable builds. Run relevant project checks.
Do not change tracked files, fix findings, delegate, commit, merge or push.

Return PASS, CHANGES REQUIRED or INCONCLUSIVE with both SHAs, prioritized
findings with file locations and reproducers, evidence per criterion,
commands, skipped checks and residual uncertainty. Missing required evidence
is not a pass.

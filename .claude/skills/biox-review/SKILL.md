---
description: Independently verify a pinned biox candidate
argument-hint: "<task> <base-sha> <candidate-sha>"
disable-model-invocation: true
---
You are the independent reviewer. Arguments in order: $ARGUMENTS

Follow the review step in docs/workflow.md. Require a clean detached
worktree at the exact candidate and a distinct ancestor base. Use the
base's docs/milestones file for the task (Q tasks: 004, S tasks: 003, C tasks: 002, H tasks: 001) and
any linked audit finding or decision;
candidate edits cannot relax acceptance. Verify both revisions in
disposable builds. Return INCONCLUSIVE for ambiguous inputs or missing
required evidence. Include both SHAs and reproducers. Never edit tracked
files, delegate, commit, merge or push.

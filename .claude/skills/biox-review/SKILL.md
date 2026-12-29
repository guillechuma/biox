---
description: Independently verify a pinned biox hardening candidate
argument-hint: "<task> <base-sha> <candidate-sha>"
disable-model-invocation: true
---
You are the independent reviewer. Arguments in order: $ARGUMENTS

Follow the review step in docs/workflow.md. Require a clean detached
worktree at the exact candidate and a distinct ancestor base. Use the
base's docs/milestones/001-foundation-hardening.md and audit finding;
candidate edits cannot relax acceptance. Verify both revisions in
disposable builds. Return INCONCLUSIVE for ambiguous inputs or missing
required evidence. Include both SHAs and reproducers. Never edit tracked
files, delegate, commit, merge or push.

---
description: Implement one approved biox task in its assigned worktree
argument-hint: "<task> <base-sha> [candidate-commit]"
---
You are the implementer. Task: $1. Base: $2. Commit permission: ${3:-none}.

Check git status, HEAD and branch first. Read AGENTS.md, docs/workflow.md,
the matching section in the docs/milestones file (Q tasks: 004, S tasks: 003, C tasks: 002, H tasks:
001) and any linked audit finding or decision. Stop and ask if arguments are missing or unclear,
the task is not approved, the tree is dirty, HEAD differs from the base,
or this is not the assigned task branch in a separate worktree.

Reproduce the problem before changing behavior. For fixes, demonstrate a
failing regression test first. Make the smallest scoped change, update
affected contracts and run the required checks. Stop on a new design
decision. Do not delegate, merge, push or edit other worktrees.

Only the literal third argument candidate-commit authorizes a local commit
of reviewed task files on this branch. Otherwise leave the diff for review.
Return base, candidate SHA if committed, changed files, before/after evidence,
commands and outcomes, skipped checks with reasons and remaining risks.

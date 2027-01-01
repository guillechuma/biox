# Developing biox

Use the smallest process that can verify the change. Handle routine edits
and deterministic checks directly. For significant behavior, numerical,
ownership or public contract changes, separate implementation from review.
Pi, Claude Code and Rex are optional. The same handoff works between human
contributors or across different harnesses.

## Coordinator handoff

Start a fresh session in the main checkout at a task boundary. In either
harness, send `/coordinate H04a` (substitute the desired task). Only one
coordinator directs work at a time. A previous session can remain open as
a reference, not a second dispatcher.

1. **Read only.** Check `git status --short --branch`, `git worktree list`
   and recent `git log --oneline`. Identify the current HEAD, integrated
   work and any unfinished work. Don't assume another branch is merged or
   that a clean checkout means nobody is working.
2. Read the requested milestone section ([Q tasks](milestones/004-sequences.md),
   [S tasks](milestones/003-sorting.md),
   [C tasks](milestones/002-compressed-streams.md),
   [H tasks](milestones/001-foundation-hardening.md)), any linked audit finding
   and relevant current contracts. Use targeted excerpts,
   not old transcripts. Treat the audit as historical evidence. If the task
   is missing, ambiguous or already done, ask before choosing another.
3. Return a short brief: revision and evidence, scope and exclusions,
   acceptance checks, owners, and the next decision. **Stop for approval.**
   The bootstrap does not authorize edits, launches, cleanup or integration.

After approval, assign each check once unless independent repetition is
valuable. Typically the implementer owns regression tests and local builds,
the reviewer challenges assumptions with targeted probes, and the coordinator
owns cross-platform checks, relevant sanitizers/fuzzing and integration.
Use medium effort for routine work and escalate for difficult trade-offs.
Prefer concise handoffs over repeated terminal captures. If switching mid-task,
supply active workers, outstanding approvals and uncommitted context explicitly;
Git does not record them. Keep those notes outside version control.

## From decision to integration

1. **Scope.** The maintainer decides priorities, compatibility changes and
   trade-offs. The coordinator identifies one approved outcome, its non-goals,
   the base commit and the evidence required. A plan alone is not permission
   to implement every item. See the [roadmap](roadmap.md).
2. **Implement.** Give one writer a clean task branch in a separate worktree.
   Reproduce the issue, add a failing test for a fix, then make the smallest
   change. Follow [verification guidance](../AGENTS.md#verify-changes).
   Stop for decisions outside the brief. Report before/after evidence, diff,
   commands, limitations and the candidate commit if authorized.
3. **Review.** Start fresh at the exact candidate in a clean detached
   worktree. Give the reviewer the requirements and both revisions, not the
   implementer's conclusions. Inspect the diff, challenge the assumptions
   and verify independently. Report PASS, CHANGES REQUIRED or INCONCLUSIVE
   with evidence. Do not repair during review. A new candidate needs a new
   review of the affected behavior.
4. **Integrate.** The coordinator checks the actual diff, verdict and test
   results. Resolve findings or missing evidence first. If the integration
   base changed, verify the new combination before proceeding. Integrate
   only with maintainer approval, rerun relevant checks and record the
   resulting revision. Never infer permission to push. Check for local work
   and obtain approval before removing worktrees; never force cleanup.

Only the coordinator delegates. A researcher can investigate one open
question in scratch space using the [research protocol](research/README.md);
research does not authorize implementation. Prefer one writer and one
independent reviewer over parallel edits. Worktrees isolate files and build
products, not permissions or Git refs.

## Choosing a harness

[AGENTS.md](../AGENTS.md) is canonical. Claude Code imports it through
`CLAUDE.md`. The three decision skills are shared via relative directory
symlinks from `.claude/skills/` to `.pi/skills/`. If symlinks or skills are
unavailable, use the linked project documents directly. Keep each harness's
role commands thin: the workflow and milestone define the task, not the
command. Claude's role commands require explicit invocation.

| Role | Pi | Claude Code |
| --- | --- | --- |
| Coordinate | `/coordinate` | `/coordinate` |
| Implement | `/implement` | `/biox-implement` |
| Review | `/review` | `/biox-review` |

Both columns take the same arguments below. Start a fresh session in each
assigned worktree. Inspect the project's settings before granting trust;
leave trust and permission decisions to the operator. Do not copy credentials
or session files into the repository. Neither a command nor an isolated
worktree enforces permissions.

## Example: H01 with either harness

From the main checkout, with a clean, approved base:

```sh
base=$(git rev-parse HEAD)
git worktree add -b fix/H01-projection ../biox-H01 "$base"
```

Start the implementer there. Send the appropriate command as the first
chat message, substituting the full SHA (not a shell variable):

```text
/implement H01 <base-sha> candidate-commit
/biox-implement H01 <base-sha> candidate-commit
```

The optional `candidate-commit` permits a local task commit only. Without
it, inspect the diff and arrange a candidate commit before review. Verify
that the writer's tree is clean and the candidate contains the intended diff.
From the main checkout:

```sh
candidate=$(git rev-parse fix/H01-projection)
git diff --stat "$base" "$candidate"
git worktree add --detach ../biox-H01-review "$candidate"
```

Start a separate review session there and send one of:

```text
/review H01 <base-sha> <candidate-sha>
/biox-review H01 <base-sha> <candidate-sha>
```

## Optional Rex operation

For substantial tasks, open a background tab with a fresh session ID per
attempt. Set `model` to an available provider/model and `thinking` to a
supported level appropriate for the task. For example, from the main checkout:

```sh
rex window new H01-implementation -c "$(cd ../biox-H01 && pwd)" \
  --focus=false --json -- pi --model "$model" --thinking "$thinking" \
  --session-id "biox-H01-implement-$(uuidgen)"
```

For Claude Code, use the same Rex options and replace the command after
`--` with `claude --model "$model" --effort "$effort" --name H01-implementation`.
Pick a model and effort supported by that installation. Use `claude --resume`
for prior conversations, not for an independent reviewer. For bounded
read-only work, `claude -p --tools Read,Grep,Glob --strict-mcp-config
--output-format json "…"` provides a machine-readable handoff. Print mode
skips the trust dialog: use it only in a checkout you have inspected.

Keep the returned pane ID locally. Inspect the pane before sending the
brief with `rex send --submit -b "$pane" "..."`. Only one person or agent
should direct a worker at a time; pause coordination during human takeover.
Check progress with `rex capture -b "$pane" --trim --unwrap`. A running
interactive session can be idle; require a handoff, not just process status.

For bounded investigations use `pi -p` with explicit model and thinking
level. For inspection only, add `--no-extensions --no-mcp --tools read,grep,find,ls`.
Use `rex run --wait --keep-open` for finite jobs; check both output and exit
status. Run ordinary builds and tests directly, without a model.

Keep Pi's default session persistence for both modes. Use `--no-session`
only for disposable probes. Use `pi --resume` (Tab for other directories)
to locate past sessions. Keep transcripts, pane IDs, progress notes and
raw logs outside Git. Commit tests, contracts, consequential decisions,
reproducible assessments and milestone scope. Reference task and finding IDs
in change descriptions rather than editing historical audits.

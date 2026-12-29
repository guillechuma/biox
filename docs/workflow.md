# Developing biox

Use the smallest process that can verify the change. Handle routine edits
and deterministic checks directly. For significant behavior, numerical,
ownership or public contract changes, separate implementation from review.
Pi and Rex are optional; the same handoff works between human contributors.

## From decision to integration

1. **Scope.** The maintainer decides priorities, compatibility changes and
   trade-offs. The coordinator identifies one approved outcome, its non-goals,
   the base commit and the evidence required. A plan alone is not permission
   to implement every item. See the [hardening milestone](milestones/001-foundation-hardening.md).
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

## Example: H01 with bare Pi

From the main checkout, with a clean, approved base:

```sh
base=$(git rev-parse HEAD)
git worktree add -b fix/H01-projection ../biox-H01 "$base"
```

Start a fresh interactive Pi in that worktree. Review project resources
before granting trust. In an existing trusted session use `/reload` after
changing templates. Send this as the first chat message, substituting the
full SHA (not a shell variable):

```text
/implement H01 <base-sha> candidate-commit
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

Start a separate Pi session there and send:

```text
/review H01 <base-sha> <candidate-sha>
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

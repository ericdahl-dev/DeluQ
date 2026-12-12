# Issue tracker: Dex in push2-seq

Tasks for this repo live in Dex (`@zeeg/dex`), stored in `.dex/tasks.jsonl` on the `dex-trial`
branch of `~/Projects/push2-seq` (GitHub `ericdahl-dev/push2-seq`, PR #6). This repo has no
remote and no tracker of its own.

## Conventions

- Run `dex` from a push2-seq checkout of `dex-trial`. If the main checkout is on another branch,
  use a worktree rather than switching branches under someone else's work.
- After any change, commit `.dex/tasks.jsonl` on `dex-trial` and push that branch.
- Triage state is a tag at the top of the task description, e.g. `[ready-for-agent]` (see
  `triage-labels.md`).
- One item, one tracker: never mirror tasks into GitHub Issues, Linear or `.scratch/`.

## When a skill says "publish to the issue tracker"

`dex create "Title" --description "..."` (add a parent with the CLI's subtask option when the
task belongs under an existing one), then commit and push as above.

## When a skill says "fetch the relevant ticket"

`dex show <id> --full`. Use `dex list` or `dex list --query "..."` to find an id.

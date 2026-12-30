# Contributing

Branch from the branch you intend to open a pull request against. Name the
feature branch `<base-branch>.<issue-number>`: use `main.25` for issue #25
based on `main`, or `main.25.26` for issue #26 based on `main.25`.

Use a component, a title, a blank line, and a short description in each commit:

```text
[SCQ] Clarify the full-queue contract

Explain when a failed enqueue can be retried.

Refs #25
```

The Git conventions check validates the branch name against the pull request's
base branch and checks each commit introduced by the pull request. For `main`,
use **Rebase and merge** to preserve the checked messages and linear history.


## Verification before review

Keep unit tests in `tests/unit`, concurrent history and stress tests in
`tests/concurrency`, installed consumer tests in `tests/package`, and
finite GenMC models in `genmc/<component>`. Run Debug and Release tests,
the applicable sanitizer presets, and `python3 genmc/run-local.py` on Linux/WSL.
Document the failing assertion, execution trace, and tool version for any
counterexample. See [verification](docs/verification.md).

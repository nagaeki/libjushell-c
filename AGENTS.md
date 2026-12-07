## Agent skills

### Issue tracker

Issues and specs for this repo live in GitHub Issues at `nagaeki/libjushell-c` and are managed with the `gh` CLI. See `docs/agents/issue-tracker.md`.

### Triage labels

The five canonical triage roles use the default GitHub label names. See `docs/agents/triage-labels.md`.

### Domain docs

This is a single-context repo using `GLOSSARY.md` and `docs/adr/`. See `docs/agents/domain.md`.

## Git commits

Before committing, verify SSH commit signing is configured: `git config --get gpg.format` returns `ssh`, `git config --get user.signingkey` identifies an SSH key, and `git config --get commit.gpgsign` returns `true`.

Create every commit with `git commit -S`, then verify the resulting commit carries a signature before reporting success. If signing fails, stop and report the error with the changes left staged.

If commit signing is unavailable or fails, leave the intended changes staged and report why signing could not be completed. Provide the complete commit message as plain text and a terminal-ready `git commit -S` command containing that message so the user can create the signed commit.

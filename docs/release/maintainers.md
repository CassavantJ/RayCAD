# Maintainers and release roles

RayCAD has one human maintainer, the owner of the GitHub account [CassavantJ](https://github.com/CassavantJ), which
owns the repository https://github.com/CassavantJ/RayCAD. The roles below are the ones SignPath Foundation asks a
project to name (https://signpath.org/terms, "Assign code signing roles"). This page names people by role and account
only.

## Roles

| Role | Who | What the role may do |
|-|-|-|
| Committer (author) | CassavantJ | Push to `main` and create release tags. A committer's change needs no second review under SignPath's terms. |
| Reviewer | CassavantJ | Review and merge every change from anyone who is not a committer: pull requests from other accounts, and every change an AI agent writes. |
| Approver | CassavantJ | Start the release workflow, publish the GitHub release, and (once the project is accepted) approve each signing request in SignPath. |
| Release manager | CassavantJ | Cut the release (`release-process.md`); the same person as the approver. |

With one maintainer, the reviewer of a pull request and the approver of a release are the same person. Changes from
other contributors are always reviewed before they are merged; there is no one else who may merge them.

## AI agents

Some changes are written by AI coding agents working in the maintainer's checkout. For the purposes of this policy:

- an agent is neither a committer, a reviewer nor an approver;
- an agent's change reaches `main` only after the maintainer has reviewed it and pushed it from the maintainer's own
  account; agent-written commits say so in a `Co-Authored-By` trailer;
- an agent holds no GitHub token with write access, no SignPath account, no API token and no signing key, and never
  starts the release workflow or approves a signing request;
- build scripts and CI configuration written by an agent get the same review as other code, since they decide what is
  built and signed.

## Changing the roles

A new committer, reviewer or approver is added only by the current maintainer, after the new person has turned on
multi-factor authentication (`mfa-checklist.md`). The change is made in this file and in `code-signing-policy.md` in
the same commit, and in the GitHub and SignPath permissions at the same time. Someone who leaves a role loses the
matching GitHub and SignPath permissions the same day.

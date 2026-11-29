# Account security checklist

The maintainer works through this list before applying to SignPath Foundation, and again once a year and whenever a
role changes (`maintainers.md`). SignPath requires multi-factor authentication for every team member, both for
SignPath and for the source repository (https://signpath.org/terms, "Follow security best practices"). The rest of the
list keeps the release path in the hands of the approver.

Tick an item only when it is done and checked. Do not record codes, keys or passwords in this file.

## GitHub account

- [ ] Two-factor authentication is on for the GitHub account, with a hardware security key or passkey as the main
      method, or an authenticator app (TOTP). SMS is not used as a method.
- [ ] A second method is registered (a second security key, or an authenticator app on another device), so one lost
      device does not lock the account.
- [ ] GitHub's recovery codes are downloaded and stored offline (printed, or on removable media kept away from the
      computer), not in the repository, a cloud note or the computer's own drive.
- [ ] Personal access tokens: none with write access to the repository is left over; any token still needed is
      fine-grained, limited to this repository and has an expiry date.
- [ ] SSH and signing keys on the account are reviewed; keys for machines no longer in use are removed.
- [ ] Authorised OAuth and GitHub Apps on the account are reviewed; only those still needed remain (the SignPath
      GitHub App, once installed, is one).
- [ ] The account's e-mail address for security notices is current.

## SignPath account (after acceptance)

- [ ] Multi-factor authentication is on for the SignPath account.
- [ ] SignPath's recovery codes, if it offers them, are stored offline with the GitHub ones.
- [ ] Only the approver can approve signing requests in the project's signing policy.
- [ ] The SignPath API token used by CI belongs to a user with submitter rights only (it can submit a signing
      request, not approve one).

## Repository settings

- [ ] Branch protection (a ruleset) on `main`: no force pushes, no deletion.
- [ ] Pull requests to `main` from anyone but the maintainer need an approving review before merge.
- [ ] Required status checks on `main`: the Windows `build-test` jobs and `lint`.
- [ ] Tag protection (a tag ruleset) for `v*`: only the maintainer can create, move or delete release tags.
- [ ] Actions permissions: only actions pinned to a commit SHA are used (the workflows already pin them); the default
      `GITHUB_TOKEN` permission is read-only.
- [ ] Workflows from fork pull requests need approval before they run.
- [ ] Only the maintainer has write or admin access to the repository; collaborators and their roles are reviewed.

## Release workflow and secrets

- [ ] `.github/workflows/release.yml` runs only on a pushed `v*` tag or a manual dispatch; only accounts with write
      access (the maintainer) can do either.
- [ ] The release job runs in a GitHub environment (for example `release`) whose deployment rule allows only `v*`
      tags, with the maintainer as required reviewer.
- [ ] The SignPath API token is stored as a secret of that environment only, not as a repository-wide or account
      secret, so no other workflow and no pull request build can read it.
- [ ] No other secret is stored in the repository's Actions settings without a note in this file saying why.
- [ ] The jobs that build files for signing run on GitHub-hosted runners only (SignPath requires this for open-source
      projects).

## Computer

- [ ] The computer used to push and tag has disk encryption and a screen lock.
- [ ] Git credentials on it are held by the system credential manager, not in plain-text files.

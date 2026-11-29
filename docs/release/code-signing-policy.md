# Code signing policy

> **Status: pending.** RayCAD has not applied to SignPath Foundation yet, has not been accepted, and has no
> certificate. No RayCAD file is signed today. Until the project is accepted, releases are unsigned (see
> `release-process.md`). The attribution line below applies only from the first signed release.

This is RayCAD's code signing policy, written to the conditions SignPath Foundation sets for its free code signing of
open-source projects (https://signpath.org/terms). Those conditions are themselves marked as a draft by SignPath; this
page follows the version published there in November 2026.

## Attribution

Once SignPath Foundation accepts the project, signed releases carry this statement, as SignPath requires:

Free code signing provided by [SignPath.io](https://about.signpath.io), certificate by
[SignPath Foundation](https://signpath.org)

The certificate is issued to SignPath Foundation, not to the project or to a person. Windows will name
"SignPath Foundation" as the publisher of a signed RayCAD file.

## Team roles

SignPath asks a project to name three roles. RayCAD has one human maintainer, who holds all three. `maintainers.md`
describes the roles in full.

| Role | What it means here | Members |
|-|-|-|
| Committers (authors) | May change the source in the repository without another review | [CassavantJ](https://github.com/CassavantJ) |
| Reviewers | Review every change proposed by someone who is not a committer, such as a pull request | [CassavantJ](https://github.com/CassavantJ) |
| Approvers | Approve each signing request: decide whether a given release may be signed | [CassavantJ](https://github.com/CassavantJ) |

AI coding agents write some of the changes. They work under the maintainer's review, hold no GitHub or SignPath
credentials of their own, and never approve a change or a signing request.

## What is signed

Only files that the project's own CI builds from this repository (https://github.com/CassavantJ/RayCAD) are signed:

- the Windows executables RayCAD builds itself (`raycad.exe`, `raycad-cli.exe`);
- the Windows per-user installer and the files inside the portable zip that RayCAD builds itself;

all of them produced by `.github/workflows/release.yml` on GitHub-hosted runners, from a release tag.

Not signed with the project's certificate:

- files built by someone else (Qt, OpenCASCADE and the other libraries listed in `THIRD_PARTY.md`). SignPath allows
  unsigned upstream libraries inside a signed package, but not signing them with this project's certificate;
- anything built on a developer's own computer;
- builds of a branch, a pull request or a fork.

The build scripts and CI configuration (`CMakeLists.txt`, `cmake/`, `ports/`, `packaging/`, `.github/workflows/`) are
source code for this purpose and are reviewed like any other change.

Each release needs a manual approval in SignPath before it is signed. A signature says that the file is an automated
build from the source at the tagged commit. It does not say the software is free of faults; see `README.md`, "Status
and safety", and sections 15 and 16 of `LICENSE`.

## Privacy policy

RayCAD does not send any information to other computers on the network unless the user asks it to. In detail, for
the source as of this page:

- RayCAD has no telemetry, no crash reporting, no update check, no licence check and no advertising.
- The source contains no network code. Qt's network module is not linked by RayCAD's own libraries (`src/ui` and
  `src/render` link Qt Core, Gui, Qml and Quick only). The post-processor script host is built without QuickJS's
  standard library, so post scripts have no file or network access of their own.
- RayCAD reads and writes files where the user tells it to, which may be a network share the user chose. Opening a
  dropped or picked web address is refused: only files on the computer or on a network share open.

The libraries RayCAD ships (`THIRD_PARTY.md`) are used for geometry, display, storage and scripting only; none of
them is used to send data. Qt's own libraries may load Qt's network module as a dependency of Qt Quick; RayCAD does
not use it.

If a future feature ever sends data off the computer, it will be described here first, shown during installation and
can be turned off at installation, as SignPath's conditions require.

## Other conditions the project keeps

- Every component is under an open-source licence (`THIRD_PARTY.md`, checked in CI by `tools/lint_licences.py`).
  RayCAD is LGPL-2.1-or-later and is not dual-licensed commercially.
- RayCAD contains no malware, no bundled offers and no proprietary component.
- The installer does not change system settings; it installs for the current user only, and an uninstaller or
  uninstall instructions come with it.
- Every maintainer uses multi-factor authentication for GitHub and for SignPath (`mfa-checklist.md`).

## Pending before the first signed release

- [ ] An unsigned release published first (SignPath signs only software that is already released in that form).
- [ ] Application submitted by the maintainer (`signpath-application-DRAFT.md`) and accepted by SignPath Foundation.
- [x] Product name ("RayCAD") and one product version per build set in the version resources of every executable
      (SignPath requires these attributes to be set and enforced). `cmake/RayVersionResource.cmake` gives
      `raycad.exe` and `raycad-cli.exe` theirs from `project(RayCAD VERSION ...)`; `packaging/windows/stage.py` and
      `smoke.py` fail a package whose programs lack it or carry another version.
- [ ] A signing step in `.github/workflows/release.yml` (SignPath's GitHub action) and the SignPath project, signing
      policy and artifact configuration set up.
- [ ] The term "Code signing policy", linking this page, on the repository's home page (`README.md`) and on each
      release page.
- [ ] Everything in `mfa-checklist.md` done.

# DRAFT — not submitted. The maintainer submits this himself.

This is a draft of RayCAD's application to SignPath Foundation for free code signing of open-source software. Nothing
here has been sent. Fill in every `<TO FILL: ...>`, check every answer against the form as it is on the day, and
submit it yourself at https://signpath.org/apply.

## About the form

The form fields could not be read. https://signpath.org/apply embeds a HubSpot form that is drawn by JavaScript, and
its field list is not in the page source (https://github.com/SignPath/fdn-website, `docs/apply.md`). Before April 2026
the same page asked applicants to fill in a spreadsheet (`/assets/OSSRequestForm-v4.xlsx`) and e-mail it to SignPath;
that spreadsheet was not opened for this draft. The sections below are therefore the facts SignPath's conditions
(https://signpath.org/terms) imply it will ask about. Map them onto the real fields when you fill in the form.

## Before you submit

- [ ] An unsigned release is published on GitHub (the terms require the project to be released already in the form
      to be signed; `release-process.md`).
- [ ] `code-signing-policy.md` is linked as "Code signing policy" from `README.md` and from the release page.
- [ ] Every item of `mfa-checklist.md` under "GitHub account" and "Repository settings" is done.
- [x] The executables carry the product name "RayCAD" and the release's version in their version resources
      (`cmake/RayVersionResource.cmake`; the package checks enforce it).
- [ ] The licence questions under "Licences" below are answered.

## Project

| Field | Answer |
|-|-|
| Project name | RayCAD |
| Repository | https://github.com/CassavantJ/RayCAD (public) |
| Home page | https://github.com/CassavantJ/RayCAD `<TO FILL: a separate home page, if there is one by then>` |
| Download page | https://github.com/CassavantJ/RayCAD/releases |
| Code signing policy | https://github.com/CassavantJ/RayCAD/blob/main/docs/release/code-signing-policy.md |
| Licence | GNU Lesser General Public License, version 2.1 or later (`LGPL-2.1-or-later`), file `LICENSE`. No commercial dual licensing, no contributor licence agreement (contributions under the DCO, `CONTRIBUTING.md`). |
| First release | `<TO FILL: tag and date of the first public release>` |
| Contact | `<TO FILL: the contact address you want SignPath to use>` |
| Applicant | `<TO FILL: your name as you want to give it to SignPath>`, maintainer, GitHub account CassavantJ |

## Description

RayCAD is an open-source desktop CAD/CAM application for machine shops. It imports STEP and IGES files, edits them
directly and with parametric features, programs 2.5D milling operations, simulates the toolpaths and writes G-code
through post processors. It is written in C++20 on Qt 6.12 (Qt Quick) and OpenCASCADE 8.0.1. It is pre-release
software; the README says what is tested and what is not.

`<TO FILL: anything you want to add about who uses it or why signing matters to them>`

## Build and artifacts

| Field | Answer |
|-|-|
| Build system | CMake with Ninja and vcpkg (manifest mode, baseline pinned in `vcpkg-configuration.json`); MSVC on Windows |
| CI | GitHub Actions, GitHub-hosted runners (`windows-latest`) |
| Release workflow | `.github/workflows/release.yml`: runs on a pushed `v*` tag or a manual dispatch with a tag; builds from the tag |
| Platforms to sign | Windows x64 only for now. macOS and Linux builds are deferred (`docs/PORTING_DEBT.md`). |
| Artifacts to sign | The per-user installer; `raycad.exe` and `raycad-cli.exe`, inside the installer and the portable zip |
| Upstream files shipped unsigned | Qt 6.12.0 DLLs and plugins, OpenCASCADE DLLs, oneTBB, SQLite, Zstandard and the other libraries in `THIRD_PARTY.md` |
| SignPath integration | `<TO FILL: confirm: SignPath's GitHub action (signpath/github-action-submit-signing-request), submitting the artifact the release job uploads>` |
| Expected size per release | `<TO FILL: installer size in MB, from the first release>` |
| Release cadence | `<TO FILL: for example "a few releases a year, more often before 1.0">` |
| Signing requests per month | `<TO FILL: expected number>` |

## Team and security

| Field | Answer |
|-|-|
| Maintainers | One: GitHub account CassavantJ (`docs/release/maintainers.md`) |
| Committers and reviewers | CassavantJ |
| Approvers | CassavantJ |
| MFA | `<TO FILL: confirm 2FA is on for GitHub and the method (security key or TOTP)>` |
| Branch and tag protection | `<TO FILL: confirm the rulesets on main and v* tags are in place>` |
| AI-written changes | Some changes are written by AI coding agents and reviewed by the maintainer before they are pushed; agents hold no credentials and approve nothing (`maintainers.md`). |

## Privacy

RayCAD sends no data to other systems unless the user asks it to: no telemetry, no update check, no crash reporting,
no network code in the source. Full statement: `code-signing-policy.md`, "Privacy policy".

## Licences

The terms ask that all components use an OSI-approved licence. RayCAD's own code is LGPL-2.1-or-later. Some
components in `THIRD_PARTY.md` are under licences that did not show on the OSI list page when this draft was written
(https://opensource.org/licenses; not verified further). Ask SignPath whether these are acceptable, or note how they
are used:

| Component | Licence | Note |
|-|-|-|
| tl::expected | `CC0-1.0` | Header-only, public-domain dedication |
| BLAKE3 | `CC0-1.0 OR Apache-2.0` | Can be taken under Apache-2.0 instead; `THIRD_PARTY.md` says CC0-1.0 today |
| SQLite | public domain (`blessing`) | No licence at all |
| FreeType | `FTL OR GPL-2.0-or-later` | Used under FTL, as an OpenCASCADE dependency |
| libpng | `libpng-2.0` | FreeType dependency |
| bzip2 | `bzip2-1.0.6` | FreeType dependency |

`<TO FILL: your answer or SignPath's, once known>`

## Anything else

- RayCAD writes G-code that drives machine tools. It contains no feature that scans for or exploits security
  weaknesses.
- The installer installs for the current user, needs no administrator rights, and comes with an uninstaller.
  `<TO FILL: confirm once packaging (T-101) is finished>`

`<TO FILL: anything else the form asks>`

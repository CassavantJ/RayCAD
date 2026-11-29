# Release process

How a RayCAD release is cut, what it contains, and how a user checks a download. Only the approver
(`maintainers.md`) cuts a release.

Windows is the only platform released until the app is finished. macOS and Linux packages are deferred; what fails on
those platforms is recorded in `docs/PORTING_DEBT.md`.

## Cutting a release

1. Check that `main` is green: the Windows jobs of `build-test.yml`, `lint.yml`, and one manual run of `nightly.yml`
   on the commit to be released (`README.md`, "Which tests to run").
2. Set the version in `CMakeLists.txt` (`project(RayCAD VERSION X.Y.Z ...)`) in a commit on `main`, if it is not set
   already.
3. Create an annotated tag on that commit and push it:

   ```sh
   git tag -a vX.Y.Z -m "RayCAD X.Y.Z"
   git push origin vX.Y.Z
   ```

4. The push starts `.github/workflows/release.yml`. It runs only for a pushed tag matching `v*`, or when started by
   hand from the Actions tab with a tag as input (to rebuild an existing tag). It:
   - checks out the tag, not a branch;
   - builds the Windows Release configuration on a GitHub-hosted runner;
   - packages the portable zip and the per-user installer (`packaging/`);
   - smoke-tests both from their own folders (`packaging/windows/smoke.py`), and installs, tests and uninstalls the
     installer for the current user;
   - writes `SHA256SUMS.txt` with the SHA-256 hash of each file;
   - creates a **draft** GitHub release for the tag with those files attached: `RayCAD-X.Y.Z-win64.zip`,
     `RayCAD-X.Y.Z-win64-setup.exe`, `RayCAD-X.Y.Z-win64-manifest.json` (what the package holds) and
     `SHA256SUMS.txt`. The publishing job runs in the GitHub environment `release`; give that environment a
     required reviewer so each release waits for the approver (`mfa-checklist.md`).
5. Download the files from the draft, check them against `SHA256SUMS.txt` (below), install on a clean Windows VM and
   start the application.
6. Write the release notes. Include a "Code signing policy" link to `docs/release/code-signing-policy.md` and, while
   releases are unsigned, the SmartScreen note below.
7. Publish the release. Publishing is the approval: nothing is public before it.

A tag is never moved or reused. If a release is wrong, delete the draft, fix `main` and tag a new version.

### Once SignPath signing is in place (pending)

The project has not been accepted by SignPath Foundation yet (`code-signing-policy.md`). When it is, the release
workflow gains a signing step between packaging and the checksums: it submits the built files to SignPath, the
approver approves the signing request in SignPath by hand, and the workflow waits for the signed files. The checksums
are then those of the signed files.

## Checking a download

Download `SHA256SUMS.txt` from the same release page as the file. Each line holds a SHA-256 hash in hexadecimal and a
file name. Compute the hash of the downloaded file and compare it with the line for that file; they must be equal
(upper or lower case does not matter).

From a Command Prompt:

```bat
certutil -hashfile RayCAD-file.zip SHA256
```

From PowerShell:

```powershell
Get-FileHash -Algorithm SHA256 .\RayCAD-file.zip
```

To check every file listed, from PowerShell in the folder that holds the downloads and `SHA256SUMS.txt`:

```powershell
Get-Content .\SHA256SUMS.txt | ForEach-Object {
    $hash, $name = $_ -split '\s+', 2
    $name = $name.TrimStart('*')
    if (Test-Path -LiteralPath $name) {
        $actual = (Get-FileHash -Algorithm SHA256 -LiteralPath $name).Hash
        if ($actual -eq $hash) { "OK      $name" } else { "FAILED  $name" }
    }
}
```

A matching hash shows that the file is the one the release workflow attached to the release. It does not by itself
show who made the release: the hashes come from the same page as the files. A signed release adds that.

## Unsigned releases

Until SignPath Foundation accepts the project, releases are not code-signed. This is the documented fallback (risk 12
in `PLAN.md`). On a first run of an unsigned installer or executable, Windows SmartScreen shows a "Windows protected
your PC" window and says the app is not recognised, with only a "Don't run" button. To run it, choose "More info",
check that the file name is the one you downloaded, then choose "Run anyway". Do this only after the checksum matches.

A signed release can still show the same warning for a while: SmartScreen trusts a publisher after enough people have
installed its files. The publisher shown for a signed RayCAD file will be "SignPath Foundation".

## Reproducibility

Here "reproducible" means that a release is built by CI from the tagged commit alone, with the inputs pinned, so the
same tag can be rebuilt and is expected to behave the same. It does not mean the rebuilt files are identical byte for
byte.

Pinned:

- the source, by the tag;
- the vcpkg baseline commit (`vcpkg-configuration.json`) and the overlay ports and patches in `ports/`;
- Qt 6.12.0 (`QT_VERSION` in the workflows, fetched by `tools/fetch_qt.py`);
- the GitHub Actions used, by commit SHA;
- the vcpkg tool: the workflows bootstrap vcpkg from the pinned baseline commit, which names its tool version;
- the order and timestamp of the zip's entries (the commit time) and the installed files' times.

Not pinned:

- the runner image (`windows-latest`), and with it the exact MSVC, Windows SDK, CMake, Ninja and Inno Setup
  versions.

Byte-for-byte reproducibility of the MSVC build has not been checked. MSVC writes timestamps and paths into its output
unless told not to, and the compiler can change between runner images, so two builds of the same tag are expected to
differ in bytes. The checksums identify the files of one release; they are not a test that anyone can rebuild them
exactly.

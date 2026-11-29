# Packaging (T-101)

Windows only until the app is finished: a portable zip and a per-user installer. The Linux AppImage and the macOS
dmg are deferred (`docs/PORTING_DEBT.md`).

| File | What it does |
|-|-|
| `windows/stage.py` | Stages the package folder from a Release build: the two programs, the built-in library, Qt (windeployqt, pruned), every DLL the walk finds, the licence folder; checks it; writes the portable zip |
| `windows/winpe.py` | Reads the import and delay-import tables of a program or DLL, and tells a Windows DLL from one that only sits in System32 |
| `windows/smoke.py` | Tests a package folder or zip from a new folder with a stripped environment (below) |
| `windows/raycad.iss` | The Inno Setup 6 script of the per-user installer |
| `windows/NOTICE.txt`, `windows/SOURCE_OFFER.txt` | The notice at the package's top level and the written source offer (LGPL) |
| `windows/licenses/` | The GPL-3.0 and LGPL-3.0 texts Qt's licence needs (the Qt kit has none); see its README |

## What the package holds

- `raycad.exe`, `raycad-cli.exe` and `resources/library` (the built-in library).
- Qt 6.12.0 as its own DLLs, plugins and QML modules, deployed by Qt's `windeployqt` without translations, the
  software OpenGL renderer or the Direct3D 12 shader compiler (`dxcompiler.dll`, `dxil.dll`), then pruned: the Qt
  Quick Controls styles Fusion, Imagine, Material and Universal (with the QML dialogs' variants for them) and the QML
  debugging plugins (`qmltooling`). RayCAD's QML uses QtQuick.Templates and no Controls style; Controls comes in only
  as a dependency of QtQuick.Dialogs, whose file and folder dialogs are Windows' own. Basic, Windows, FluentWinUI3 and
  NativeStyle stay, because Qt would use one of them if it ever fell back to its QML dialogs. `stage.py`'s `PRUNE`
  list says the same. Measured locally on 2026-11-29: 12.4 MB of Controls styles and 1.3 MB of `qmltooling`
  pruned; `dxcompiler.dll` and `dxil.dll` (which windeployqt takes from the Windows SDK) not deployed at all, and
  `stage.py` fails if either is in the folder; folder 149 MB, zip 58 MB.
- Every OpenCASCADE toolkit of the kernel's list (`src/kernel/CMakeLists.txt`, 24) and the ones they need (TKCAF,
  TKCDF, TKService, TKV3d, TKVCAF), as DLLs. The programs delay-load the toolkits they call (19 each); the other five
  ship so the kernel's OCCT smoke can run against the package.
- oneTBB, SQLite, Zstandard and BLAKE3 DLLs, and the Visual C++ runtime DLLs (app-local; a clean Windows has none).
- `NOTICE.txt` and `licenses/`: RayCAD's licence, `THIRD_PARTY.md`, the vcpkg licence file of every port whose code
  ships or is compiled in, Qt's LGPL-3.0 and GPL-3.0 texts, the notices of the vendored code, and `SOURCE_OFFER.txt`.
  Qt's own third-party notices are not in the Qt kit; `NOTICE.txt` points at Qt's page for them.

Qt and OpenCASCADE stay separate DLLs beside the programs, which a user can replace (LGPL); nothing is merged or
statically linked.

## Building the portable zip locally

From a Command Prompt at the repository root, after a Release build (`cmake --build --preset windows-msvc-release`):

```bat
call tools\win-env.cmd
python packaging\windows\stage.py --qt %QT_ROOT_DIR% --out dist\RayCAD-0.1.0-win64 --zip dist\RayCAD-0.1.0-win64.zip
set RAY_TEST_SCREEN=DISPLAY3
python packaging\windows\smoke.py --zip dist\RayCAD-0.1.0-win64.zip --kernel-tests build\windows-msvc\bin\Release\ray_kernel_tests.exe
```

`QT_ROOT_DIR` is the Qt kit (`tools\raycad.cmd` reads it from the build's CMake cache). `stage.py` needs
`VCToolsRedistDir`, which `win-env.cmd` sets, for the Visual C++ runtime.

## The installer

Built by Inno Setup 6 (open source), which the GitHub Windows runner image has and this project's development PC
does not; so the installer is built and tested only in `.github/workflows/package.yml`. It installs for the current
user without administrator rights (`PrivilegesRequired=lowest`, the setup program's manifest asks for `asInvoker`)
into `%LOCALAPPDATA%\Programs\RayCAD`, writes only under `HKEY_CURRENT_USER`, adds a Start menu entry and an
uninstaller, and leaves documents, the user library and settings alone when uninstalled. The workflow installs it
silently into a new folder, runs the smoke test there, checks the uninstall entry is per user, and uninstalls.

## The smoke test

`smoke.py` runs everything from the package's folder with PATH reduced to the Windows folders and every `QT_*`,
`QML*`, `VCPKG_*`, `CSF_*` and `RAYCAD_*` variable removed, and a new, empty user data folder:

1. dependency walk of every program and DLL: each import is in the folder or part of Windows;
2. `raycad-cli --version`, and a STEP file imported, described and exported as STEP, IGES and STL;
3. the kernel's OCCT smoke (`ray_kernel_tests "[kernel][occt]"`) copied into the folder and run there: it calls into
   every OpenCASCADE toolkit through its delay-load import and checks none was loaded earlier;
4. `raycad.exe --smoke` (first frame rendered, exit 0), on the `RAY_TEST_SCREEN` screen when that is set, with every
   window of the process watched so none touches the primary screen.

## Not verified

- A clean Windows 10 22H2 or Windows 11 virtual machine: not tested (no VM here; setting one up changes the system,
  which is the user's call). The closest checks run instead: the portable zip from a new folder with the stripped
  environment above, and the dependency walk, which treats a DLL in System32 as part of Windows only when its
  version resource says so (plus Windows' own ICU), so the developer's installed runtimes cannot hide a missing DLL.
- The installer, until the first run of `package.yml`: it has not been built on this PC.

"""Stage the Windows package: the folder the portable zip and the per-user installer are made from.

    python packaging/windows/stage.py --build build/windows-msvc --qt <Qt kit> --vcpkg build/vcpkg_installed/x64-windows
                                      --out dist/RayCAD-0.1.0-win64 [--zip dist/RayCAD-0.1.0-win64.zip]

Run it from the repository root in an environment where windeployqt can run (tools\\win-env.cmd has set up MSVC, so
VCToolsRedistDir names the Visual C++ runtime to ship). It

  1. copies raycad.exe, raycad-cli.exe and the built-in library (resources/library) from the Release build;
  2. runs Qt's windeployqt for the Qt libraries, plugins and QML modules the app imports (from src/ui/qml), without
     translations, the software OpenGL renderer or the Direct3D 12 shader compiler (dxcompiler.dll, dxil.dll);
  3. prunes what the app does not use (PRUNE below): the Qt Quick Controls styles it never loads, QML debugging;
  4. walks the import and delay-import tables of every program and DLL in the folder (winpe.py) and copies each DLL
     that is not part of Windows from the vcpkg tree, the Qt kit or the Visual C++ runtime; one found nowhere fails;
  5. writes the licence folder (licenses/): RayCAD's licence, the licence file of every vcpkg port whose code ships,
     Qt's LGPL-3.0 and GPL-3.0 texts, the notices of the code compiled into RayCAD, and the written source offer;
  6. checks the folder: both programs carry their version resource (cmake/RayVersionResource.cmake) with the version
     of CMakeLists.txt, under 300 MB, every import resolved inside it or by Windows, Qt and OCCT as separate DLLs,
     and no trace of this computer's user name or profile path in any file;
  7. optionally writes the portable zip, with sorted entries and one fixed timestamp (SOURCE_DATE_EPOCH, else the
     commit time) so the same folder always gives the same zip.

Qt and OpenCASCADE stay shared libraries next to the programs, so a user can replace them (LGPL); nothing is patched
or merged. Python standard library only.
"""

import argparse
import fnmatch
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import time
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winpe  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
LIMIT_BYTES = 300 * 1000 * 1000
PROGRAMS = ["raycad.exe", "raycad-cli.exe"]

# What windeployqt deploys that RayCAD never loads, as glob patterns relative to the staged folder.
# - Qt Quick Controls styles: RayCAD's QML uses QtQuick.Templates (src/ui/qml), never a Controls style. Controls is
#   deployed only because QtQuick.Dialogs depends on it: FileDialog and FolderDialog, the only dialogs the app uses,
#   are Windows' own dialogs on Windows, and Qt falls back to its QML dialogs only if those cannot be created. That
#   fallback would use Basic or the platform's default style (Windows, or FluentWinUI3 on Windows 11, which builds on
#   NativeStyle), so those stay; Fusion, Imagine, Material and Universal go, with the QML dialogs' variants for them.
# - qmltooling: the QML debugger and profiler plugins; a release build ships no debugging service.
PRUNE = [
    "qml/QtQuick/Controls/Fusion",
    "qml/QtQuick/Controls/Imagine",
    "qml/QtQuick/Controls/Material",
    "qml/QtQuick/Controls/Universal",
    "qml/QtQuick/Dialogs/quickimpl/qml/+Fusion",
    "qml/QtQuick/Dialogs/quickimpl/qml/+Imagine",
    "qml/QtQuick/Dialogs/quickimpl/qml/+Material",
    "qml/QtQuick/Dialogs/quickimpl/qml/+Universal",
    "Qt6QuickControls2Fusion*.dll",
    "Qt6QuickControls2Imagine*.dll",
    "Qt6QuickControls2Material*.dll",
    "Qt6QuickControls2Universal*.dll",
    "qmltooling",
    "dxcompiler.dll",
    "dxil.dll",
]

# DLLs that must ship even where a copy is in System32: the Visual C++ runtime (installed by other programs, not by
# Windows; a clean Windows has none).
BUNDLE_ALWAYS = re.compile(r"^(vcruntime140(_1)?|msvcp140(_[0-9a-z]+)?|concrt140|vccorlib140|vcomp140)\.dll$", re.I)


def log(msg):
    print(f"stage: {msg}", flush=True)


class PackageError(Exception):
    pass


def fail(msg):
    raise PackageError(msg)


def project_version():
    with open(os.path.join(ROOT, "CMakeLists.txt"), encoding="utf-8") as f:
        m = re.search(r"project\(RayCAD VERSION ([0-9.]+)", f.read())
    if not m:
        fail("no project(RayCAD VERSION ...) in CMakeLists.txt")
    return m.group(1)


def git(*args):
    try:
        return subprocess.run(["git", "-C", ROOT, *args], capture_output=True, text=True, check=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return ""


def occt_toolkits():
    with open(os.path.join(ROOT, "src", "kernel", "CMakeLists.txt"), encoding="utf-8") as f:
        m = re.search(r"set\(RAY_OCCT_TOOLKITS(.*?)\)", f.read(), re.S)
    if not m:
        fail("no RAY_OCCT_TOOLKITS in src/kernel/CMakeLists.txt")
    return m.group(1).split()


def files_under(folder):
    out = []
    for dirpath, _, names in os.walk(folder):
        for n in names:
            out.append(os.path.relpath(os.path.join(dirpath, n), folder).replace("\\", "/"))
    return sorted(out)


def folder_bytes(folder):
    return sum(os.path.getsize(os.path.join(folder, p)) for p in files_under(folder))


def prune(out):
    removed = []
    for pattern in PRUNE:
        for rel in sorted(set(files_under(out)) | {d for d in dirs_under(out)}):
            if fnmatch.fnmatch(rel, pattern):
                path = os.path.join(out, rel)
                if os.path.isdir(path):
                    size = folder_bytes(path)
                    shutil.rmtree(path)
                elif os.path.isfile(path):
                    size = os.path.getsize(path)
                    os.remove(path)
                else:
                    continue
                removed.append((rel, size))
    return removed


def dirs_under(folder):
    out = []
    for dirpath, names, _ in os.walk(folder):
        for n in names:
            out.append(os.path.relpath(os.path.join(dirpath, n), folder).replace("\\", "/"))
    return out


def vcpkg_owners(vcpkg):
    """bin/<dll> (lower case) -> vcpkg port, from vcpkg's install lists."""
    info = os.path.join(os.path.dirname(vcpkg), "vcpkg", "info")
    triplet = os.path.basename(vcpkg)
    owners = {}
    if not os.path.isdir(info):
        return owners
    for name in os.listdir(info):
        if not name.endswith(".list"):
            continue
        port = name.split("_")[0]
        with open(os.path.join(info, name), encoding="utf-8") as f:
            for line in f:
                line = line.strip()
                if line.lower().startswith(f"{triplet}/bin/".lower()) and line.lower().endswith(".dll"):
                    owners[os.path.basename(line).lower()] = port
    return owners


def resolve_dependencies(out, search):
    """Copy every non-Windows DLL the folder's programs and DLLs import into the folder's top level. Returns
    {dll: source folder} for the DLLs copied and the set of Windows DLLs used."""
    present = {p.lower() for p in os.listdir(out)}
    copied = {}
    windows = set()
    queue = [p for p in files_under(out) if p.lower().endswith((".exe", ".dll"))]
    seen = set()
    while queue:
        rel = queue.pop()
        if rel.lower() in seen:
            continue
        seen.add(rel.lower())
        normal, delayed = winpe.imports(os.path.join(out, rel))
        for dll in normal + delayed:
            low = dll.lower()
            if low in present:
                continue
            if not BUNDLE_ALWAYS.match(low) and winpe.is_windows_dll(dll):
                windows.add(low)
                continue
            for d in search:
                src = os.path.join(d, dll)
                if os.path.isfile(src):
                    shutil.copy2(src, os.path.join(out, dll))
                    present.add(low)
                    copied[dll] = d
                    queue.append(dll)
                    break
            else:
                fail(f"{rel} imports {dll}: not part of Windows and not in {search}")
    return copied, windows


def check_walk(out):
    """Every import of every program and DLL in the folder is a DLL in the folder's top level or part of Windows.
    Returns the number of files checked."""
    top = {p.lower() for p in os.listdir(out)}
    checked = 0
    missing = []
    for rel in files_under(out):
        if not rel.lower().endswith((".exe", ".dll")):
            continue
        checked += 1
        normal, delayed = winpe.imports(os.path.join(out, rel))
        for dll in normal + delayed:
            if dll.lower() in top or (not BUNDLE_ALWAYS.match(dll) and winpe.is_windows_dll(dll)):
                continue
            missing.append(f"{rel} -> {dll}")
    if missing:
        fail("imports found neither in the folder nor in Windows:\n  " + "\n  ".join(missing))
    return checked


def write_licences(out, vcpkg, owners, shipped_dlls, version, commit):
    lic = os.path.join(out, "licenses")
    os.makedirs(lic, exist_ok=True)
    here = os.path.dirname(os.path.abspath(__file__))
    shutil.copy2(os.path.join(ROOT, "LICENSE"), os.path.join(lic, "RayCAD-LICENSE.txt"))
    shutil.copy2(os.path.join(ROOT, "THIRD_PARTY.md"), os.path.join(lic, "THIRD_PARTY.md"))
    for name in ("LGPL-3.0-only.txt", "GPL-3.0-only.txt"):
        shutil.copy2(os.path.join(here, "licenses", name), os.path.join(lic, "Qt-" + name))
    # Ports whose DLLs ship, and those compiled into the programs (static or header-only code in the binaries).
    ports = sorted({owners[d.lower()] for d in shipped_dlls if d.lower() in owners})
    compiled_in = ["blake3", "quickjs-ng", "clipper2", "eigen3", "tl-expected", "boost-graph"]
    for port in sorted(set(ports) | set(compiled_in)):
        src = os.path.join(vcpkg, "share", port, "copyright")
        if not os.path.isfile(src):
            fail(f"no licence file for port {port} ({src})")
        name = "boost" if port.startswith("boost") else port
        shutil.copy2(src, os.path.join(lic, f"{name}-copyright.txt"))
    shutil.copy2(os.path.join(ROOT, "third_party", "dmath", "COPYRIGHT"), os.path.join(lic, "musl-dmath-COPYRIGHT.txt"))
    planegcs = [f for f in os.listdir(os.path.join(ROOT, "third_party", "planegcs")) if f.upper().startswith(("LICENSE", "COPYING"))]
    for f in planegcs:
        shutil.copy2(os.path.join(ROOT, "third_party", "planegcs", f), os.path.join(lic, f"planegcs-{f}"))
    with open(os.path.join(here, "SOURCE_OFFER.txt"), encoding="utf-8") as f:
        offer = f.read().replace("@VERSION@", version).replace("@COMMIT@", commit or "(see the release tag)")
    with open(os.path.join(lic, "SOURCE_OFFER.txt"), "w", encoding="utf-8", newline="\r\n") as f:
        f.write(offer)
    with open(os.path.join(here, "NOTICE.txt"), encoding="utf-8") as f:
        notice = f.read().replace("@VERSION@", version)
    with open(os.path.join(out, "NOTICE.txt"), "w", encoding="utf-8", newline="\r\n") as f:
        f.write(notice)
    return ports


def expected_version_resource():
    """What cmake/RayVersionResource.cmake puts in every program's version resource, read from that file and from
    project(RayCAD VERSION ...), so neither is repeated here."""
    with open(os.path.join(ROOT, "cmake", "RayVersionResource.cmake"), encoding="utf-8") as f:
        text = f.read()
    values = dict(re.findall(r'set\((RAY_VERSION_\w+) "([^"]*)"\)', text))
    for k in ("RAY_VERSION_COMPANY", "RAY_VERSION_PRODUCT", "RAY_VERSION_COPYRIGHT"):
        if k not in values:
            fail(f"no {k} in cmake/RayVersionResource.cmake")
    return {"CompanyName": values["RAY_VERSION_COMPANY"], "ProductName": values["RAY_VERSION_PRODUCT"],
            "LegalCopyright": values["RAY_VERSION_COPYRIGHT"], "version": project_version()}


def check_version_resources(folder):
    """Each program has its version resource, with the project's version, company, product and licence line, its
    own file name and a description. Returns one line per program; fails on the first mismatch."""
    want = expected_version_resource()
    parts = (want["version"].split(".") + ["0", "0", "0"])[:3]
    fixed = ".".join(parts + ["0"])
    lines = []
    for exe in PROGRAMS:
        info = winpe.version_info(os.path.join(folder, exe))
        if not info:
            fail(f"{exe} has no version resource")
        problems = []
        for key in ("CompanyName", "ProductName", "LegalCopyright"):
            if info.get(key) != want[key]:
                problems.append(f"{key} {info.get(key)!r}, expected {want[key]!r}")
        for key in ("FileVersion", "ProductVersion"):
            if info.get(key) != want["version"]:
                problems.append(f"{key} {info.get(key)!r}, expected {want['version']!r}")
        for key in ("fixed", "product_fixed"):
            if info.get(key) != fixed:
                problems.append(f"binary {key} version {info.get(key)!r}, expected {fixed!r}")
        if info.get("OriginalFilename", "").lower() != exe:
            problems.append(f"OriginalFilename {info.get('OriginalFilename')!r}, expected {exe!r}")
        if not info.get("FileDescription"):
            problems.append("no FileDescription")
        if problems:
            fail(f"{exe}'s version resource: " + "; ".join(problems))
        lines.append(f"{exe}: {info['ProductName']} {info['ProductVersion']}, {info['FileDescription']}, "
                     f"{info['CompanyName']}")
    return lines


def check_privacy(out):
    """No file in the folder holds this computer's user name or profile path (build paths in debug info, settings
    written by a tool). Values come from the environment at run time; none is written into this script."""
    # The user name alone is no needle: a short name is found inside unrelated text (Qt's locale data holds most
    # four-letter names). The profile path, the user name as a path component and the computer name are.
    texts = set()
    profile = os.environ.get("USERPROFILE", "")
    if profile:
        texts.add(profile)
        texts.add(profile.replace("\\", "/"))
    user = os.environ.get("USERNAME", "")
    if user:
        texts.add(f"\\Users\\{user}\\")
        texts.add(f"/Users/{user}/")
    host = os.environ.get("COMPUTERNAME", "")
    if len(host) >= 6:
        texts.add(host)
    needles = set()
    for t in texts:
        needles.add(t.lower().encode("utf-8"))
        needles.add(t.lower().encode("utf-16-le"))
    hits = []
    for rel in files_under(out):
        with open(os.path.join(out, rel), "rb") as f:
            data = f.read().lower()
        for n in needles:
            if n in data:
                hits.append(rel)
                break
    return hits


def zip_folder(out, zip_path, epoch):
    stamp = time.gmtime(max(epoch, 315532800))[:6]  # zip cannot hold dates before 1980
    top = os.path.basename(out.rstrip("\\/"))
    tmp = zip_path + ".tmp"
    with zipfile.ZipFile(tmp, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for rel in files_under(out):
            info = zipfile.ZipInfo(f"{top}/{rel}", date_time=stamp)
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o644 << 16
            info.create_system = 0
            with open(os.path.join(out, rel), "rb") as f:
                z.writestr(info, f.read(), compresslevel=9)
    os.replace(tmp, zip_path)


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", default=os.path.join("build", "windows-msvc"), help="the CMake build folder")
    ap.add_argument("--config", default="Release")
    ap.add_argument("--qt", default=os.environ.get("QT_ROOT_DIR", ""), help="the Qt kit (QT_ROOT_DIR)")
    ap.add_argument("--vcpkg", default=os.path.join("build", "vcpkg_installed", "x64-windows"))
    ap.add_argument("--redist", default="", help="the Visual C++ runtime folder (default: from VCToolsRedistDir)")
    ap.add_argument("--out", required=True, help="the folder to stage into (emptied first)")
    ap.add_argument("--zip", default="", help="also write the portable zip here")
    ap.add_argument("--manifest", default="", help="write a JSON summary here")
    args = ap.parse_args()

    if sys.platform != "win32":
        fail("Windows only")
    bin_dir = os.path.abspath(os.path.join(args.build, "bin", args.config))
    qt = os.path.abspath(args.qt)
    vcpkg = os.path.abspath(args.vcpkg)
    if not os.path.isfile(os.path.join(qt, "bin", "windeployqt.exe")):
        fail(f"no windeployqt in {qt}\\bin: pass --qt or set QT_ROOT_DIR")
    redist = args.redist
    if not redist:
        base = os.environ.get("VCToolsRedistDir", "")
        if base and os.path.isdir(os.path.join(base, "x64")):
            crt = [d for d in os.listdir(os.path.join(base, "x64")) if re.fullmatch(r"Microsoft\.VC\d+\.CRT", d)]
            if crt:
                redist = os.path.join(base, "x64", sorted(crt)[-1])
    if not redist or not os.path.isfile(os.path.join(redist, "vcruntime140.dll")):
        fail("no Visual C++ runtime folder: run tools\\win-env.cmd first (VCToolsRedistDir) or pass --redist")

    version = project_version()
    commit = git("rev-parse", "HEAD")
    out = os.path.abspath(args.out)
    if os.path.exists(out):
        shutil.rmtree(out)
    os.makedirs(out)

    for p in PROGRAMS:
        src = os.path.join(bin_dir, p)
        if not os.path.isfile(src):
            fail(f"{src} is missing: build the {args.config} configuration first")
        shutil.copy2(src, out)
    shutil.copytree(os.path.join(bin_dir, "resources", "library"), os.path.join(out, "resources", "library"))

    deploy = [
        os.path.join(qt, "bin", "windeployqt.exe"), "--release", "--no-compiler-runtime", "--no-translations",
        "--no-system-dxc-compiler", "--no-opengl-sw", "--qmldir", os.path.join(ROOT, "src", "ui", "qml"),
        os.path.join(out, "raycad.exe"),
    ]
    log("windeployqt")
    r = subprocess.run(deploy, capture_output=True, text=True)
    if r.returncode != 0:
        fail("windeployqt failed:\n" + r.stdout + r.stderr)
    removed = prune(out)
    for rel, size in removed:
        log(f"pruned {rel} ({size / 1e6:.1f} MB)")

    search = [os.path.join(vcpkg, "bin"), os.path.join(qt, "bin"), redist]
    # Every toolkit of the kernel's list (src/kernel/CMakeLists.txt), also those the two programs happen not to import
    # (the linker keeps a /DELAYLOAD only for a DLL the program calls; raycad.exe calls 19 of the 24): the package
    # smoke test runs the kernel's OCCT smoke, which calls into all of them, against this folder.
    for tk in occt_toolkits():
        src = os.path.join(vcpkg, "bin", tk + ".dll")
        if not os.path.isfile(src):
            fail(f"{src} is missing")
        shutil.copy2(src, out)
    copied, windows = resolve_dependencies(out, search)
    for dll, d in sorted(copied.items()):
        log(f"copied {dll} from {d}")

    owners = vcpkg_owners(vcpkg)
    shipped = [p for p in os.listdir(out) if p.lower().endswith(".dll")]
    ports = write_licences(out, vcpkg, owners, shipped, version, commit)

    # Checks.
    for line in check_version_resources(out):
        log(f"version resource: {line}")
    checked = check_walk(out)
    for exe in PROGRAMS:
        normal, delayed = winpe.imports(os.path.join(out, exe))
        if any(n.lower().startswith("tk") for n in normal):
            fail(f"{exe} imports an OpenCASCADE toolkit at start-up: it must be delay-loaded")
    toolkits = occt_toolkits()
    missing_tk = [t for t in toolkits if not os.path.isfile(os.path.join(out, t + ".dll"))]
    if missing_tk:
        fail("OpenCASCADE toolkits missing from the folder: " + ", ".join(missing_tk))
    for qt_core in ("Qt6Core.dll", "Qt6Gui.dll", "Qt6Qml.dll", "Qt6Quick.dll"):
        if not os.path.isfile(os.path.join(out, qt_core)):
            fail(f"{qt_core} is not in the folder as a separate DLL")
    for gone in ("dxcompiler.dll", "dxil.dll"):
        if os.path.exists(os.path.join(out, gone)):
            fail(f"{gone} is still in the folder")
    size = folder_bytes(out)
    if size >= LIMIT_BYTES:
        fail(f"the folder is {size / 1e6:.1f} MB, over the 300 MB limit")
    hits = check_privacy(out)
    if hits:
        fail("files hold this computer's user name or profile path: " + ", ".join(hits))
    log(f"{len(files_under(out))} files, {size / 1e6:.1f} MB; {checked} programs and DLLs walked, every import "
        f"resolved; {len(windows)} Windows DLLs used")

    summary = {
        "version": version,
        "commit": commit,
        "folder_bytes": size,
        "files": len(files_under(out)),
        "pruned": [{"path": r, "bytes": s} for r, s in removed],
        "copied": sorted(copied),
        "windows_dlls": sorted(windows),
        "vcpkg_ports_shipped": ports,
        "occt_toolkits": toolkits,
    }
    if args.zip:
        epoch = int(os.environ.get("SOURCE_DATE_EPOCH", "0") or 0) or int(git("log", "-1", "--format=%ct") or 0)
        zip_path = os.path.abspath(args.zip)
        os.makedirs(os.path.dirname(zip_path), exist_ok=True)
        zip_folder(out, zip_path, epoch)
        zsize = os.path.getsize(zip_path)
        if zsize >= LIMIT_BYTES:
            fail(f"the zip is {zsize / 1e6:.1f} MB, over the 300 MB limit")
        summary["zip"] = {"path": os.path.basename(zip_path), "bytes": zsize, "sha256": sha256(zip_path)}
        log(f"wrote {zip_path} ({zsize / 1e6:.1f} MB)")
    if args.manifest:
        with open(args.manifest, "w", encoding="utf-8") as f:
            json.dump(summary, f, indent=2)
            f.write("\n")


if __name__ == "__main__":
    try:
        main()
    except PackageError as e:
        print(f"stage: error: {e}", file=sys.stderr, flush=True)
        sys.exit(1)

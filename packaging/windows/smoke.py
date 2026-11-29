"""Smoke test of a Windows package: the portable zip, or a folder the installer wrote.

    python packaging/windows/smoke.py --zip dist/RayCAD-0.1.0-win64.zip --kernel-tests <ray_kernel_tests.exe>
    python packaging/windows/smoke.py --dir "%LOCALAPPDATA%\\Programs\\RayCAD" --kernel-tests <...>

Everything runs from the package's own folder (a zip is unpacked into a new, empty folder first) with a stripped
environment: PATH holds only the Windows folders, every QT_*, QML*_*, VCPKG_* and CSF_* variable is removed, and
RAYCAD_USER_DATA_DIR points at a new, empty folder, so nothing of a developer's set-up (Qt, vcpkg, Visual Studio,
the build tree, saved settings) can stand in for something the package lacks. The steps:

  1. dependency walk: every import and delay-import of every program and DLL in the folder is a DLL in the folder or
     part of Windows (winpe.py), and no OpenCASCADE or Qt DLL is anywhere on the stripped PATH; both programs carry
     the version resource cmake/RayVersionResource.cmake gives them, with the version of CMakeLists.txt;
  2. raycad-cli --version, then a STEP file imported, described, and exported again as STEP, IGES and STL;
  3. the kernel's OCCT smoke test (ray_kernel_tests, "[kernel][occt]") copied into the folder and run there: it calls
     into every OpenCASCADE toolkit of src/kernel/CMakeLists.txt through its delay-load imports and checks that each
     is loaded on first use, not before; every toolkit raycad.exe and raycad-cli.exe delay-load is in that list;
     the test program is removed again afterwards;
  4. raycad.exe --smoke: the desktop app starts, renders its first frame and exits 0. With RAY_TEST_SCREEN set
     (README, "Which tests to run") its window is placed on that screen through a settings file in the fresh user
     data folder, and every window of the process is watched: one that touches the primary screen fails the test
     and the process is stopped.

Exit status 0 when every step passed. Python standard library only; Windows only.
"""

import argparse
import ctypes
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import stage  # noqa: E402
import winpe  # noqa: E402

SAMPLE_STEP = os.path.join(ROOT, "tests", "corpus", "files", "raycad-synthetic", "plate_thru_holes_1.stp")


def log(msg):
    print(f"smoke: {msg}", flush=True)


class Failed(Exception):
    pass


def clean_env(user_data):
    env = {}
    drop = re.compile(r"^(QT_|QML_|QML2_|VCPKG_|CSF_|RAYCAD_)", re.I)
    for k, v in os.environ.items():
        if not drop.match(k) and k.upper() != "PATH":
            env[k] = v
    root = os.environ.get("SystemRoot", r"C:\Windows")
    env["PATH"] = os.pathsep.join([os.path.join(root, "System32"), root, os.path.join(root, "System32", "Wbem")])
    env["RAYCAD_USER_DATA_DIR"] = user_data
    return env


def run(cmd, env, cwd, timeout=600):
    r = subprocess.run(cmd, env=env, cwd=cwd, capture_output=True, text=True, timeout=timeout)
    if r.returncode != 0:
        raise Failed(f"{' '.join(cmd)} exited {r.returncode}\n{r.stdout}\n{r.stderr}")
    return r.stdout


def step_walk(folder, env):
    checked = stage.check_walk(folder)
    for d in env["PATH"].split(os.pathsep):
        if os.path.isdir(d):
            for name in os.listdir(d):
                low = name.lower()
                if low.endswith(".dll") and (low.startswith("qt6") or re.fullmatch(r"tk[a-z0-9]+\.dll", low)):
                    raise Failed(f"{os.path.join(d, name)} is on the stripped PATH: it could stand in for the package's")
    log(f"dependency walk: {checked} programs and DLLs, every import in the folder or in Windows")
    for line in stage.check_version_resources(folder):
        log(f"version resource: {line}")


def step_cli(folder, env, work):
    cli = os.path.join(folder, "raycad-cli.exe")
    out = run([cli, "--version"], env, work).strip()
    version = stage.project_version()
    if version not in out:
        raise Failed(f"raycad-cli --version printed {out!r}, expected {version}")
    doc = os.path.join(work, "part.raycad")
    run([cli, "import", SAMPLE_STEP, "-o", doc], env, work)
    info = run([cli, "info", doc], env, work)
    if not info.startswith("state "):
        raise Failed(f"raycad-cli info printed {info[:200]!r}")
    for ext in ("step", "iges", "stl"):
        target = os.path.join(work, "part." + ext)
        run([cli, "export", doc, target], env, work)
        if not os.path.isfile(target) or os.path.getsize(target) < 100:
            raise Failed(f"raycad-cli export wrote no {ext} file")
    log(f"raycad-cli: {out}; imported, described and exported a STEP file as STEP, IGES and STL")


def step_occt(folder, env, work, kernel_tests):
    toolkits = stage.occt_toolkits()
    for exe in ("raycad.exe", "raycad-cli.exe"):
        _, delayed = winpe.imports(os.path.join(folder, exe))
        occt = sorted(d[:-4] for d in delayed if d.lower().startswith("tk"))
        stray = [t for t in occt if t not in toolkits]
        if stray:
            raise Failed(f"{exe} delay-loads OpenCASCADE toolkits the kernel smoke does not call: {stray}")
        log(f"{exe} delay-loads {len(occt)} OpenCASCADE toolkits, all in the kernel's list of {len(toolkits)}")
    target = os.path.join(folder, "ray_kernel_tests-smoke.exe")
    shutil.copy2(kernel_tests, target)
    try:
        normal, delayed = winpe.imports(target)
        top = {p.lower() for p in os.listdir(folder)}
        missing = [d for d in normal + delayed if d.lower() not in top and not winpe.is_windows_dll(d)]
        if missing:
            raise Failed(f"the kernel test program needs DLLs the package does not have: {missing}")
        out = run([target, "[kernel][occt]"], env, work)
        if "All tests passed" not in out:
            raise Failed(f"kernel OCCT smoke:\n{out}")
        log("kernel OCCT smoke: every toolkit called through its delay-load import, from the package folder")
    finally:
        os.remove(target)


# Windows screens and windows, for RAY_TEST_SCREEN (ctypes; this process is made per-monitor DPI aware so every
# rectangle is in physical pixels).
class RECT(ctypes.Structure):
    _fields_ = [("left", ctypes.c_long), ("top", ctypes.c_long), ("right", ctypes.c_long), ("bottom", ctypes.c_long)]


class MONITORINFOEXW(ctypes.Structure):
    _fields_ = [("cbSize", ctypes.c_ulong), ("rcMonitor", RECT), ("rcWork", RECT), ("dwFlags", ctypes.c_ulong),
                ("szDevice", ctypes.c_wchar * 32)]


def monitors():
    user32 = ctypes.windll.user32
    shcore = ctypes.windll.shcore
    found = []
    proto = ctypes.WINFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.c_void_p, ctypes.POINTER(RECT), ctypes.c_void_p)

    def cb(hmon, hdc, rect, data):
        info = MONITORINFOEXW()
        info.cbSize = ctypes.sizeof(MONITORINFOEXW)
        user32.GetMonitorInfoW(ctypes.c_void_p(hmon), ctypes.byref(info))
        dx, dy = ctypes.c_uint(), ctypes.c_uint()
        shcore.GetDpiForMonitor(ctypes.c_void_p(hmon), 0, ctypes.byref(dx), ctypes.byref(dy))
        m, w = info.rcMonitor, info.rcWork
        found.append({"name": info.szDevice, "primary": bool(info.dwFlags & 1), "scale": dx.value / 96.0,
                      "rect": (m.left, m.top, m.right, m.bottom), "work": (w.left, w.top, w.right, w.bottom)})
        return 1

    user32.EnumDisplayMonitors(None, None, proto(cb), None)
    return found


def process_windows(pid):
    user32 = ctypes.windll.user32
    rects = []
    proto = ctypes.WINFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.c_void_p)

    def cb(hwnd, _):
        owner = ctypes.c_ulong()
        user32.GetWindowThreadProcessId(ctypes.c_void_p(hwnd), ctypes.byref(owner))
        if owner.value == pid and user32.IsWindowVisible(ctypes.c_void_p(hwnd)):
            r = RECT()
            user32.GetWindowRect(ctypes.c_void_p(hwnd), ctypes.byref(r))
            rects.append((r.left, r.top, r.right, r.bottom))
        return 1

    user32.EnumWindows(proto(cb), None)
    return rects


def overlaps(a, b):
    return a[0] < b[2] and b[0] < a[2] and a[1] < b[3] and b[1] < a[3]


def step_gui(folder, env, work, user_data):
    screen = os.environ.get("RAY_TEST_SCREEN", "").strip()
    primary = None
    if screen:
        ctypes.windll.user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))  # per-monitor v2
        mons = monitors()
        want = screen.upper().lstrip("\\.")
        target = [m for m in mons if m["name"].upper().lstrip("\\.") == want]
        primary = [m for m in mons if m["primary"]]
        if not target or target[0]["primary"]:
            raise Failed(f"RAY_TEST_SCREEN={screen} names no secondary screen; screens: {[m['name'] for m in mons]}")
        t = target[0]
        # Qt's coordinates on Windows keep a screen's native top-left and scale its size (qtdiag shows it).
        s = t["scale"]
        wx, wy = t["work"][0], t["work"][1]
        ww, wh = (t["work"][2] - t["work"][0]) / s, (t["work"][3] - t["work"][1]) / s
        w, h = min(1280, int(ww)), min(800, int(wh))
        x, y = int(wx + (ww - w) / 2), int(wy + (wh - h) / 2)
        with open(os.path.join(user_data, "settings.json"), "w", encoding="utf-8") as f:
            f.write('{"format":"raycad.settings","version":1,"window":'
                    f'{{"x":{x},"y":{y},"width":{w},"height":{h}}}}}')
        primary = primary[0]["rect"]
    proc = subprocess.Popen([os.path.join(folder, "raycad.exe"), "--smoke"], env=env, cwd=work,
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    bad = []

    def watch():
        while proc.poll() is None:
            if primary:
                for r in process_windows(proc.pid):
                    if overlaps(r, primary):
                        bad.append(r)
                        proc.kill()  # the process this script started, by its handle
                        return
            time.sleep(0.02)

    watcher = threading.Thread(target=watch, daemon=True)
    watcher.start()
    try:
        out, err = proc.communicate(timeout=180)
    except subprocess.TimeoutExpired:
        proc.kill()
        out, err = proc.communicate()
        raise Failed(f"raycad.exe --smoke did not exit within 180 s\n{out}\n{err}")
    watcher.join()
    if bad:
        raise Failed(f"a raycad.exe window touched the primary screen: {bad[0]}")
    if proc.returncode != 0 or "smoke ok" not in out:
        raise Failed(f"raycad.exe --smoke exited {proc.returncode}\n{out}\n{err}")
    # A QML module or plugin the package lacks shows as a warning even when the window comes up.
    missing = [line for line in err.splitlines()
               if re.search(r"is not installed|module .* not found|Cannot load library|could not be loaded|"
                            r"Failed to (load|create)|qrc:.*: (Type|Error)", line)]
    if missing:
        raise Failed("raycad.exe --smoke reported missing modules or plugins:\n" + "\n".join(missing))
    if err.strip():
        log("raycad.exe --smoke wrote to stderr (no missing module or plugin among it):\n  " +
            "\n  ".join(err.strip().splitlines()[-10:]))
    log(f"raycad.exe --smoke: {out.strip()}" + (f" (on {screen})" if screen else ""))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    src = ap.add_mutually_exclusive_group(required=True)
    src.add_argument("--zip", help="a portable zip: unpacked into a new folder and tested there")
    src.add_argument("--dir", help="an installed or unpacked package folder")
    ap.add_argument("--kernel-tests", required=True, help="ray_kernel_tests.exe of the same Release build")
    ap.add_argument("--no-gui", action="store_true", help="skip raycad.exe --smoke")
    args = ap.parse_args()
    if sys.platform != "win32":
        print("smoke: Windows only", file=sys.stderr)
        return 1

    scratch = tempfile.mkdtemp(prefix="raycad-smoke-")
    try:
        if args.zip:
            with zipfile.ZipFile(args.zip) as z:
                z.extractall(os.path.join(scratch, "unpacked"))
            tops = os.listdir(os.path.join(scratch, "unpacked"))
            if len(tops) != 1:
                raise Failed(f"the zip should hold one top folder, holds {tops}")
            folder = os.path.join(scratch, "unpacked", tops[0])
        else:
            folder = os.path.abspath(args.dir)
        user_data = os.path.join(scratch, "user-data")
        work = os.path.join(scratch, "work")
        os.makedirs(user_data)
        os.makedirs(work)
        env = clean_env(user_data)
        log(f"testing {folder}")
        step_walk(folder, env)
        step_cli(folder, env, work)
        step_occt(folder, env, work, os.path.abspath(args.kernel_tests))
        if not args.no_gui:
            step_gui(folder, env, work, user_data)
        log("all steps passed")
        return 0
    except (Failed, stage.PackageError) as e:
        print(f"smoke: FAILED: {e}", file=sys.stderr, flush=True)
        return 1
    finally:
        shutil.rmtree(scratch, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())

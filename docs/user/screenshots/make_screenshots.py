"""Make the screenshots of the user documentation (docs/user/images/), so they can be refreshed after the UI changes.

    set RAY_TEST_SCREEN=DISPLAY3
    python docs/user/screenshots/make_screenshots.py

Needs a Release build of the windows-msvc preset (raycad.exe and ray_ui_cam_flow_tests.exe) and RAY_TEST_SCREEN
naming a screen other than the primary one (README, "Which tests to run"): every window goes there, never on the
primary screen. Without it, or with it naming the primary screen, nothing runs.

The pictures come from two places, so each one shows what the app really does:
  - the start screen: raycad.exe --screenshot, with a new, empty user data folder (no recent files, no settings of
    yours) and its window placed on the test screen through that folder's settings.json;
  - every step from importing the plate to the posted program: the end-to-end test of the CAM workflow
    (tests/ui/cam/flow_test.cpp, "M2 in one window"), which clicks through import, setup, drill operation, tool
    library, post and G-code viewer in the real window and saves a picture of each step (RAY_M2_FLOW_SHOTS). The test
    must pass; a failed step makes no picture.

The test writes its posted program to a temporary folder whose path the G-code viewer shows. TEMP is pointed at the
build folder for the run, so no picture can show a user profile path. Python standard library only; Windows only.
"""

import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
sys.path.insert(0, os.path.join(ROOT, "packaging", "windows"))
import smoke  # noqa: E402  (the screen and window helpers of the package smoke test)

BUILD = os.path.join(ROOT, "build", "windows-msvc")
BIN = os.path.join(BUILD, "bin", "Release")
IMAGES = os.path.join(os.path.dirname(HERE), "images")
WORK = os.path.join(ROOT, "build", "doc-shots")

# The flow test's pictures (m2_flow_<n>_<step>.png) used by the documents, and the names they get there.
FLOW_SHOTS = {
    "imported": "01-imported.png",
    "cam_empty": "02-cam-workspace.png",
    "setup_panel": "03-setup-panel.png",
    "setup_added": "04-setup-added.png",
    "operation_panel": "05-operation-panel.png",
    "tool_library": "06-tool-library.png",
    "holes_picked": "07-holes-picked.png",
    "drill_ready": "08-feeds-and-speeds.png",
    "tree_up_to_date": "09-up-to-date.png",
    "post_dialog": "10-post-dialog.png",
    "viewer_line": "11-gcode-viewer.png",
    "post_blocked": "12-post-blocked.png",
}
# Catch2 reads commas in a filter as "or": the test is named by its start and a wildcard.
FLOW_TEST = "M2 in one window*"


def fail(msg):
    print(f"make_screenshots: {msg}", file=sys.stderr)
    sys.exit(1)


def qt_dir():
    with open(os.path.join(BUILD, "CMakeCache.txt"), encoding="utf-8") as f:
        m = re.search(r"^CMAKE_PREFIX_PATH:[A-Z]*=(.*)$", f.read(), re.M)
    if not m or not os.path.isdir(os.path.join(m.group(1), "bin")):
        fail("the Qt kit is not in the build's CMake cache (CMAKE_PREFIX_PATH)")
    return m.group(1)


def test_screen():
    """The RAY_TEST_SCREEN monitor, or stop: never the primary screen."""
    name = os.environ.get("RAY_TEST_SCREEN", "").strip()
    if not name:
        fail("set RAY_TEST_SCREEN to a secondary screen (README, 'Which tests to run'); nothing was run")
    import ctypes
    ctypes.windll.user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
    mons = smoke.monitors()
    want = name.upper().lstrip("\\.")
    hit = [m for m in mons if m["name"].upper().lstrip("\\.") == want]
    if not hit or hit[0]["primary"]:
        fail(f"RAY_TEST_SCREEN={name} names no secondary screen; screens: {[m['name'] for m in mons]}")
    primary = [m for m in mons if m["primary"]][0]
    return hit[0], primary


def env_for_run(qt, temp):
    env = dict(os.environ)
    env["PATH"] = os.pathsep.join([os.path.join(ROOT, "build", "vcpkg_installed", "x64-windows", "bin"),
                                   os.path.join(qt, "bin"), env.get("PATH", "")])
    env["TEMP"] = temp
    env["TMP"] = temp
    return env


def start_screen(env, screen, primary, out):
    """raycad.exe --screenshot on the start screen, its window on the test screen, every window watched."""
    data = tempfile.mkdtemp(dir=env["TEMP"])
    s = screen["scale"]
    wx, wy = screen["work"][0], screen["work"][1]
    ww, wh = (screen["work"][2] - wx) / s, (screen["work"][3] - wy) / s
    w, h = int(min(1440, ww)), int(min(900, wh))
    x, y = int(wx + (ww - w) / 2), int(wy + (wh - h) / 2)
    with open(os.path.join(data, "settings.json"), "w", encoding="utf-8") as f:
        f.write('{"format":"raycad.settings","version":1,"window":'
                f'{{"x":{x},"y":{y},"width":{w},"height":{h}}}}}')
    run_env = dict(env)
    run_env["RAYCAD_USER_DATA_DIR"] = data
    proc = subprocess.Popen([os.path.join(BIN, "raycad.exe"), "--theme", "light", "--screenshot", out],
                            env=run_env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    bad = []

    def watch():
        while proc.poll() is None:
            for r in smoke.process_windows(proc.pid):
                if smoke.overlaps(r, primary["rect"]):
                    bad.append(r)
                    proc.kill()  # the process this script started, by its handle
                    return
            time.sleep(0.02)

    t = threading.Thread(target=watch, daemon=True)
    t.start()
    try:
        stdout, stderr = proc.communicate(timeout=120)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.communicate()
        fail("raycad.exe --screenshot did not exit within 120 s")
    t.join()
    if bad:
        fail(f"a raycad.exe window touched the primary screen at {bad[0]}; no picture kept")
    if proc.returncode != 0 or not os.path.isfile(out):
        fail(f"raycad.exe --screenshot exited {proc.returncode}\n{stdout}\n{stderr}")


def main():
    if sys.platform != "win32":
        fail("Windows only")
    for exe in ("raycad.exe", "ray_ui_cam_flow_tests.exe"):
        if not os.path.isfile(os.path.join(BIN, exe)):
            fail(f"{exe} is not built: build the windows-msvc-release preset first")
    screen, primary = test_screen()
    qt = qt_dir()
    if os.path.isdir(WORK):
        shutil.rmtree(WORK)
    temp = os.path.join(WORK, "tmp")
    raw = os.path.join(WORK, "raw")
    os.makedirs(temp)
    os.makedirs(raw)
    env = env_for_run(qt, temp)
    os.makedirs(IMAGES, exist_ok=True)

    start_screen(env, screen, primary, os.path.join(IMAGES, "00-start.png"))
    print("make_screenshots: 00-start.png")

    flow_env = dict(env)
    flow_env["RAY_M2_FLOW_SHOTS"] = raw
    r = subprocess.run([os.path.join(BIN, "ray_ui_cam_flow_tests.exe"), FLOW_TEST], env=flow_env,
                       capture_output=True, text=True, timeout=900)
    if r.returncode != 0 or "All tests passed" not in r.stdout:
        fail("the CAM flow test failed, so its pictures are not used:\n" + r.stdout[-4000:] + r.stderr[-2000:])
    made = {}
    for name in os.listdir(raw):
        m = re.fullmatch(r"m2_flow_\d+_(\w+)\.png", name)
        if m:
            made[m.group(1)] = os.path.join(raw, name)
    missing = [step for step in FLOW_SHOTS if step not in made]
    if missing:
        fail(f"the flow test made no picture of: {missing}")
    for step, target in FLOW_SHOTS.items():
        shutil.copyfile(made[step], os.path.join(IMAGES, target))
        print(f"make_screenshots: {target}")
    shutil.rmtree(WORK, ignore_errors=True)


if __name__ == "__main__":
    main()
